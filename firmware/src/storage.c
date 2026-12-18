/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <zephyr/device.h>
#include <zephyr/drivers/flash.h>
#ifndef CONFIG_ZTEST
#include <zephyr/drivers/spi.h>
#endif
#include <zephyr/fs/fs.h>
#include <zephyr/fs/littlefs.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/logging/log_backend.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/settings/settings.h>
#include <zephyr/storage/flash_map.h>
#ifdef CONFIG_ZTEST
#include <zephyr/kvss/nvs.h>
#endif
#include <comm/router.h>
#include <comm/storage.h>

LOG_MODULE_REGISTER(comm_storage, LOG_LEVEL_INF);

#define DEFAULT_MASK ((uint8_t)BIT_MASK(COMM_PORT_COUNT))
#define CONFIG_VERSION 1U

static const struct device *const nor = DEVICE_DT_GET(DT_ALIAS(comm_flash));
FS_LITTLEFS_DECLARE_DEFAULT_CONFIG(log_fs);
FS_LITTLEFS_DECLARE_DEFAULT_CONFIG(replay_fs);
static struct fs_mount_t mounts[COMM_STORAGE_VOLUME_COUNT] = {
	{.type = FS_LITTLEFS, .fs_data = &log_fs, .mnt_point = "/lfs/log",
	 .storage_dev = (void *)PARTITION_ID(log_partition),
	 .flags = FS_MOUNT_FLAG_NO_FORMAT},
	{.type = FS_LITTLEFS, .fs_data = &replay_fs, .mnt_point = "/lfs/replay",
	 .storage_dev = (void *)PARTITION_ID(replay_partition),
	 .flags = FS_MOUNT_FLAG_NO_FORMAT},
};
static struct comm_storage_status state = {.saved_mask = DEFAULT_MASK};
K_MUTEX_DEFINE(storage_lock);
static bool boot_restore_attempted;
static uint8_t candidate = DEFAULT_MASK;
static int load_error;

#ifndef CONFIG_ZTEST
static const struct spi_dt_spec nor_spi = SPI_DT_SPEC_GET(DT_ALIAS(comm_flash),
					SPI_WORD_SET(8) | SPI_TRANSFER_MSB);
static bool nor_init_attempted;
static int nor_init_error;

static int read_probe(uint8_t command, uint8_t *response, size_t size)
{
	uint8_t tx[4] = {command};
	uint8_t rx[4];
	struct spi_buf tx_buf = {.buf = tx, .len = size + 1U};
	struct spi_buf rx_buf = {.buf = rx, .len = size + 1U};
	const struct spi_buf_set tx_set = {.buffers = &tx_buf, .count = 1};
	const struct spi_buf_set rx_set = {.buffers = &rx_buf, .count = 1};
	int err = spi_transceive_dt(&nor_spi, &tx_set, &rx_set);

	if (err == 0) {
		memcpy(response, &rx[1], size);
	}
	return err;
}

static int prepare_flash(void)
{
	uint8_t id[3], status;
	const uint8_t expected[] = {0xef, 0x40, 0x19};

	if (device_is_ready(nor)) {
		return 0;
	}
	if (nor_init_attempted) {
		return nor_init_error;
	}
	if (!spi_is_ready_dt(&nor_spi)) {
		return -ENODEV;
	}
	/* Native NOR initialization waits for WIP before checking JEDEC. With an
	 * absent chip (MISO=0xff), that wait has no timeout. Deferred init plus
	 * read-only probes keeps this common missing-device case out of that loop.
	 * A chip already busy is left alone and can be retried by maintenance CLI.
	 */
	int err = read_probe(0x9f, id, sizeof(id));

	if (err != 0 || memcmp(id, expected, sizeof(id)) != 0) {
		return err != 0 ? err : -ENODEV;
	}
	err = read_probe(0x05, &status, sizeof(status));
	if (err != 0 || (status & BIT(0)) != 0U) {
		return err != 0 ? err : -EBUSY;
	}
	nor_init_attempted = true;
	nor_init_error = device_init(nor);
	if (nor_init_error == 0 && !device_is_ready(nor)) {
		nor_init_error = -ENODEV;
	}
	return nor_init_error;
}
#endif

static bool valid_volume(enum comm_storage_volume volume)
{
	return volume >= COMM_STORAGE_LOG && volume < COMM_STORAGE_VOLUME_COUNT;
}

const char *comm_storage_mountpoint(enum comm_storage_volume volume)
{
	return valid_volume(volume) ? mounts[volume].mnt_point : NULL;
}

/* settings_load_subtree() does not propagate backend/h_set failures. Latch
 * validation/read errors here and return them from commit as well as our API.
 * An absent/unreadable record leaves defaults; it is never re-saved implicitly.
 */
static int config_set(const char *name, size_t len, settings_read_cb read_cb, void *arg)
{
	uint8_t blob[4];

	if (strcmp(name, "route") != 0) {
		return -ENOENT;
	}
	if (len != sizeof(blob)) {
		load_error = -EINVAL;
		return load_error;
	}
	ssize_t count = read_cb(arg, blob, sizeof(blob));

	if (count != sizeof(blob)) {
		load_error = count < 0 ? (int)count : -EIO;
		return load_error;
	}
	if (blob[0] != CONFIG_VERSION || (blob[1] & ~DEFAULT_MASK) != 0U ||
	    blob[2] != 0U || blob[3] != 0U) {
		load_error = -EINVAL;
		return load_error;
	}
	candidate = blob[1];
	return 0;
}

static int config_commit(void)
{
	int err = comm_router_set_enabled_mask(load_error == 0 ? candidate : DEFAULT_MASK);

	return load_error != 0 ? load_error : err;
}

SETTINGS_STATIC_HANDLER_DEFINE(comm_config, "comm", NULL, config_set, config_commit, NULL);

static int load_config(void)
{
	candidate = DEFAULT_MASK;
	load_error = 0;
	int err = settings_load_subtree("comm");

	state.config_error = err;
	state.saved_mask = err == 0 ? candidate : DEFAULT_MASK;
	return err;
}

static int verify_flash(void)
{
	uint64_t size;
	const uint8_t ids[] = {PARTITION_ID(storage_partition),
		PARTITION_ID(log_partition), PARTITION_ID(replay_partition)};
	off_t last_end = 0;

#ifndef CONFIG_ZTEST
	int prepare_error = prepare_flash();

	if (prepare_error != 0) {
		return prepare_error;
	}
#endif

	if (!device_is_ready(nor)) {
		return -ENODEV;
	}
	int err = flash_get_size(nor, &size);

	if (err != 0) {
		return err;
	}
	if (size != CONFIG_COMM_STORAGE_EXPECTED_FLASH_SIZE) {
		return -ENOSPC;
	}
#ifndef CONFIG_ZTEST
	uint8_t id[3];
	const uint8_t expected[] = {0xef, 0x40, 0x19};

	err = flash_read_jedec_id(nor, id);
	if (err != 0 || memcmp(id, expected, sizeof(id)) != 0) {
		return err != 0 ? err : -ENODEV;
	}
#endif
	for (size_t i = 0U; i < ARRAY_SIZE(ids); i++) {
		const struct flash_area *area;
		struct flash_pages_info first, last;

		err = flash_area_open(ids[i], &area);
		if (err != 0) {
			return err;
		}
		if (area->fa_dev != nor || area->fa_off < last_end ||
		    area->fa_size == 0U || (uint64_t)area->fa_off + area->fa_size > size ||
		    area->fa_off % 4096U != 0U || area->fa_size % 4096U != 0U) {
			err = -EINVAL;
		} else {
			err = flash_get_page_info_by_offs(nor, area->fa_off, &first);
			if (err == 0) {
				err = flash_get_page_info_by_offs(nor,
					area->fa_off + area->fa_size - 1U, &last);
			}
			if (err == 0 && (first.size != 4096U || last.size != 4096U)) {
				err = -EINVAL;
			}
		}
		last_end = area->fa_off + area->fa_size;
		flash_area_close(area);
		if (err != 0) {
			return err;
		}
	}
	return 0;
}

static int mount_volume(enum comm_storage_volume volume)
{
	int err = fs_mount(&mounts[volume]);

	state.mount_error[volume] = err;
	state.mounted[volume] = err == 0;
	return err;
}

int comm_storage_init(void)
{
	k_mutex_lock(&storage_lock, K_FOREVER);
	bool first_init = !boot_restore_attempted;

	/* A retry after communication starts must not apply a late boot restore. */
	boot_restore_attempted = true;
	int err = verify_flash();

	state.flash_ready = err == 0;
	state.init_error = err;
	if (err != 0) {
		if (first_init) {
			(void)comm_router_set_enabled_mask(DEFAULT_MASK);
		}
		goto out;
	}
	if (!state.settings_ready) {
		err = settings_subsys_init();
		state.settings_ready = err == 0;
		state.init_error = err;
	}
	if (state.settings_ready && first_init) {
		int rc = load_config();

		if (err == 0) {
			err = rc;
		}
	}
	/* Independent volumes: one failure does not skip the other. */
	for (enum comm_storage_volume volume = COMM_STORAGE_LOG;
	     volume < COMM_STORAGE_VOLUME_COUNT; volume++) {
		if (!state.mounted[volume]) {
			int rc = mount_volume(volume);

			if (err == 0) {
				err = rc;
			}
		}
	}
	state.init_error = err;
out:
	k_mutex_unlock(&storage_lock);
	return err;
}

int comm_storage_get_status(struct comm_storage_status *status)
{
	if (status == NULL) {
		return -EINVAL;
	}
	k_mutex_lock(&storage_lock, K_FOREVER);
	*status = state;
	k_mutex_unlock(&storage_lock);
	return 0;
}

int comm_storage_config_save(void)
{
	struct comm_router_snapshot snapshot;
	uint8_t blob[4] = {CONFIG_VERSION, 0, 0, 0};

	k_mutex_lock(&storage_lock, K_FOREVER);
	int err = state.settings_ready && state.flash_ready ?
		comm_router_get_snapshot(&snapshot) : -ENODEV;

	if (err == 0) {
		for (enum comm_port port = COMM_PORT_ETH; port < COMM_PORT_COUNT; port++) {
			if (snapshot.ports[port].enabled) {
				blob[1] |= BIT(port);
			}
		}
		err = settings_save_one("comm/route", blob, sizeof(blob));
		if (err == 0) {
			state.saved_mask = blob[1];
		}
	}
	state.config_error = err;
	k_mutex_unlock(&storage_lock);
	return err;
}

int comm_storage_config_load(void)
{
	k_mutex_lock(&storage_lock, K_FOREVER);
	int err = state.settings_ready && state.flash_ready ? load_config() : -ENODEV;

	if (err == -ENODEV) {
		(void)comm_router_set_enabled_mask(DEFAULT_MASK);
	}
	state.config_error = err;
	k_mutex_unlock(&storage_lock);
	return err;
}

int comm_storage_config_defaults(void)
{
	/* RAM only: deliberately does not overwrite NVS or touch USB power. */
	return comm_router_set_enabled_mask(DEFAULT_MASK);
}

static int unmount_volume(enum comm_storage_volume volume)
{
	if (volume == COMM_STORAGE_LOG && state.log_started) {
		return -EBUSY;
	}
	if (!state.mounted[volume]) {
		return 0;
	}
	int err = fs_unmount(&mounts[volume]);

	if (err == 0) {
		state.mounted[volume] = false;
	}
	return err;
}

int comm_storage_format(enum comm_storage_volume volume)
{
	if (!valid_volume(volume)) {
		return -EINVAL;
	}
	k_mutex_lock(&storage_lock, K_FOREVER);
	int err = state.flash_ready ? unmount_volume(volume) : -ENODEV;

	if (err != 0) {
		/* A rejected maintenance request does not change mount health. */
		goto out;
	}
	err = fs_mkfs(FS_LITTLEFS, (uintptr_t)mounts[volume].storage_dev,
		      mounts[volume].fs_data, 0);
	if (err == 0) {
		err = mount_volume(volume);
	}
	state.mount_error[volume] = err;
out:
	k_mutex_unlock(&storage_lock);
	return err;
}

int comm_storage_selftest(enum comm_storage_volume volume)
{
	char path[40];
	uint8_t data[64], actual[64];
	struct fs_dirent entry;
	struct fs_file_t file;
	bool created = false;

	if (!valid_volume(volume)) {
		return -EINVAL;
	}
	(void)snprintf(path, sizeof(path), "%s/m5-check.tmp", mounts[volume].mnt_point);
	for (size_t i = 0U; i < sizeof(data); i++) {
		data[i] = (uint8_t)(i ^ 0xa5U);
	}
	k_mutex_lock(&storage_lock, K_FOREVER);
	int err = state.flash_ready && state.mounted[volume] ? fs_stat(path, &entry) : -ENODEV;

	if (err == 0) {
		err = -EEXIST;
	} else if (err == -ENOENT) {
		fs_file_t_init(&file);
		err = fs_open(&file, path, FS_O_CREATE | FS_O_RDWR);
		if (err == 0) {
			created = true;
			ssize_t count = fs_write(&file, data, sizeof(data));

			err = count == sizeof(data) ? fs_sync(&file) :
				(count < 0 ? (int)count : -EIO);
			if (err == 0) {
				err = fs_seek(&file, 0, FS_SEEK_SET);
			}
			if (err == 0) {
				count = fs_read(&file, actual, sizeof(actual));
				if (count != sizeof(actual) || memcmp(data, actual, sizeof(data))) {
					err = count < 0 ? (int)count : -EIO;
				}
			}
			int rc = fs_close(&file);

			if (err == 0) {
				err = rc;
			}
		}
	}
	if (created) {
		int rc = fs_unlink(path);

		if (err == 0) {
			err = rc;
		}
	}
	k_mutex_unlock(&storage_lock);
	return err;
}

int comm_storage_log_start(void)
{
	k_mutex_lock(&storage_lock, K_FOREVER);
	int err = state.flash_ready && state.mounted[COMM_STORAGE_LOG] ? 0 : -ENODEV;

#ifdef CONFIG_LOG_BACKEND_FS
	if (err == 0 && !state.log_started) {
		const struct log_backend *backend = log_backend_get_by_name("log_backend_fs");

		if (backend == NULL) {
			err = -ENODEV;
		} else {
			/* Latch before activation: this backend owns a private open file. */
			state.log_started = true;
			log_backend_init(backend);
			log_backend_enable(backend, NULL, LOG_LEVEL_INF);
		}
	}
#else
	err = -ENOTSUP;
#endif
	k_mutex_unlock(&storage_lock);
	if (err == 0) {
		LOG_INF("Native FS logging enabled; log volume locked until reset");
	}
	return err;
}

#ifdef CONFIG_ZTEST
int comm_storage_test_remount(enum comm_storage_volume volume)
{
	if (!valid_volume(volume)) {
		return -EINVAL;
	}
	k_mutex_lock(&storage_lock, K_FOREVER);
	int err = unmount_volume(volume);

	if (err == 0) {
		err = mount_volume(volume);
	}
	k_mutex_unlock(&storage_lock);
	return err;
}

int comm_storage_test_reload_settings(void)
{
	void *backend = NULL;

	k_mutex_lock(&storage_lock, K_FOREVER);
	int err = settings_storage_get(&backend);

	if (err == 0 && backend != NULL) {
		err = nvs_mount(backend);
		if (err == 0) {
			err = load_config();
		}
	} else if (err == 0) {
		err = -ENODEV;
	}
	k_mutex_unlock(&storage_lock);
	return err;
}
#endif
