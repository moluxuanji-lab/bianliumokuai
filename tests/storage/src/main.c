/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <zephyr/device.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/drivers/flash/flash_simulator.h>
#include <zephyr/fs/fs.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/ztest.h>
#include <comm/router.h>
#include <comm/storage.h>

LOG_MODULE_REGISTER(storage_test, LOG_LEVEL_INF);

static const struct device *const flash = DEVICE_DT_GET(DT_ALIAS(comm_flash));
static const uint8_t canary[] = {0xa5, 0x73, 0x19, 0xc6, 0x55, 0x00, 0xff, 0x2b};
static const off_t canary_offsets[] = {0, 0x7fff8};
static struct comm_storage_status blank_status;
static bool blank_filesystems_preserved;

static uint8_t route_mask(void)
{
	static struct comm_router_snapshot snapshot;
	uint8_t mask = 0U;

	zassert_ok(comm_router_get_snapshot(&snapshot));
	for (unsigned int i = 0U; i < COMM_PORT_COUNT; i++) {
		if (snapshot.ports[i].enabled) {
			mask |= BIT(i);
		}
	}
	return mask;
}

static void set_mask(uint8_t mask)
{
	for (unsigned int i = 0U; i < COMM_PORT_COUNT; i++) {
		zassert_ok(comm_router_set_enabled((enum comm_port)i, (mask & BIT(i)) != 0U));
	}
}

static bool erased_partition(uint8_t id)
{
	const struct flash_area *area;
	uint8_t buffer[128];
	bool erased = true;

	zassert_ok(flash_area_open(id, &area));
	for (off_t offset = 0; offset < area->fa_size && erased; offset += sizeof(buffer)) {
		size_t count = MIN(sizeof(buffer), area->fa_size - offset);

		zassert_ok(flash_area_read(area, offset, buffer, count));
		for (size_t i = 0U; i < count; i++) {
			if (buffer[i] != 0xffU) {
				erased = false;
				break;
			}
		}
	}
	flash_area_close(area);
	return erased;
}

static void assert_canaries(void)
{
	uint8_t actual[sizeof(canary)];

	for (size_t i = 0U; i < ARRAY_SIZE(canary_offsets); i++) {
		zassert_ok(flash_read(flash, canary_offsets[i], actual, sizeof(actual)));
		zassert_mem_equal(actual, canary, sizeof(canary), "reserved test area changed");
	}
}

static void *setup(void)
{
	zassert_true(device_is_ready(flash));
	for (size_t i = 0U; i < ARRAY_SIZE(canary_offsets); i++) {
		zassert_ok(flash_write(flash, canary_offsets[i], canary, sizeof(canary)));
	}
	zassert_ok(comm_router_init());
	/* Blank LittleFS mount errors are captured before any explicit mkfs. */
	(void)comm_storage_init();
	zassert_ok(comm_storage_get_status(&blank_status));
	blank_filesystems_preserved =
		erased_partition(DT_FIXED_PARTITION_ID(DT_NODELABEL(log_partition))) &&
		erased_partition(DT_FIXED_PARTITION_ID(DT_NODELABEL(replay_partition)));
	/* Keep this volume mounted for all cases, including the native log backend case. */
	zassert_ok(comm_storage_format(COMM_STORAGE_LOG));
	return NULL;
}

static void before(void *fixture)
{
	ARG_UNUSED(fixture);
	flash_simulator_set_callbacks(flash, NULL);
	zassert_ok(settings_delete("comm/route"));
	zassert_ok(comm_storage_config_load());
	zassert_equal(route_mask(), 0x3fU);
}

static void after(void *fixture)
{
	ARG_UNUSED(fixture);
	flash_simulator_set_callbacks(flash, NULL);
	assert_canaries();
}

static int fail_write(const struct device *dev, off_t offset, uint8_t data)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(offset);
	ARG_UNUSED(data);
	return -EIO;
}

static int fail_erase(const struct device *dev, off_t offset)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(offset);
	return -EIO;
}

static const struct flash_simulator_cb write_fault = {.write_byte = fail_write};
static const struct flash_simulator_cb erase_fault = {.erase_unit = fail_erase};

static void assert_router_works(void)
{
	static struct comm_message received;
	static const struct comm_message message = {
		.id = 0x1234U,
		.length = 4U,
		.payload = {0x00U, 0x55U, 0xaaU, 0xffU},
	};
	int err = -EAGAIN;

	zassert_ok(comm_router_set_ready(COMM_PORT_ETH, true));
	zassert_ok(comm_router_set_ready(COMM_PORT_CAN3, true));
	/* Invalidate and drain any traffic from preceding cases. */
	zassert_ok(comm_router_set_enabled(COMM_PORT_CAN3, false));
	zassert_ok(comm_router_set_enabled(COMM_PORT_CAN3, true));
	zassert_ok(comm_router_submit(COMM_PORT_ETH, &message));
	for (unsigned int i = 0U; i < 100U && err == -EAGAIN; i++) {
		err = comm_router_take_tx(COMM_PORT_CAN3, &received);
		if (err == -EAGAIN) {
			k_sleep(K_MSEC(1));
		}
	}
	zassert_ok(err);
	zassert_equal(received.id, message.id);
	zassert_equal(received.length, message.length);
	zassert_mem_equal(received.payload, message.payload, message.length);
}

static void write_file(const char *path, const uint8_t *data, size_t length)
{
	struct fs_file_t file;

	fs_file_t_init(&file);
	zassert_ok(fs_open(&file, path, FS_O_CREATE | FS_O_WRITE | FS_O_TRUNC));
	zassert_equal(fs_write(&file, data, length), length);
	zassert_ok(fs_sync(&file));
	zassert_ok(fs_close(&file));
}

static void assert_file(const char *path, const uint8_t *expected, size_t length)
{
	struct fs_file_t file;
	uint8_t actual[64];

	zassert_true(length <= sizeof(actual));
	fs_file_t_init(&file);
	zassert_ok(fs_open(&file, path, FS_O_READ));
	zassert_equal(fs_read(&file, actual, sizeof(actual)), length);
	zassert_mem_equal(actual, expected, length);
	zassert_ok(fs_close(&file));
}

static void assert_invalid_config(const void *value, size_t length)
{
	zassert_ok(settings_save_one("comm/route", value, length));
	set_mask(0U);
	zassert_equal(comm_storage_config_load(), -EINVAL);
	zassert_equal(route_mask(), 0x3fU);
	struct comm_storage_status status;

	zassert_ok(comm_storage_get_status(&status));
	zassert_equal(status.config_error, -EINVAL);
}

ZTEST(storage, test_blank_mount_preserves_both_partitions)
{
	zassert_true(blank_status.flash_ready);
	zassert_true(blank_status.settings_ready);
	zassert_false(blank_status.mounted[COMM_STORAGE_LOG]);
	zassert_false(blank_status.mounted[COMM_STORAGE_REPLAY]);
	zassert_true(blank_status.mount_error[COMM_STORAGE_LOG] < 0);
	zassert_true(blank_status.mount_error[COMM_STORAGE_REPLAY] < 0);
	zassert_true(blank_filesystems_preserved, "blank LittleFS was modified by startup mount");
}

ZTEST(storage, test_missing_configuration_uses_defaults)
{
	set_mask(0U);
	zassert_ok(comm_storage_config_load());
	zassert_equal(route_mask(), 0x3fU);
}

ZTEST(storage, test_save_load_all_port_mask_combinations)
{
	/* Cover every combination, including all disabled and each single port. */
	for (uint8_t mask = 0U; mask <= 0x3fU; mask++) {
		set_mask(mask);
		zassert_ok(comm_storage_config_save());
		set_mask(mask ^ 0x3fU);
		zassert_ok(comm_storage_config_load());
		zassert_equal(route_mask(), mask);
	}
}

ZTEST(storage, test_nvs_rescan_retains_saved_configuration)
{
	set_mask(0x15U);
	zassert_ok(comm_storage_config_save());
	set_mask(0x2aU);
	zassert_ok(comm_storage_test_reload_settings());
	zassert_equal(route_mask(), 0x15U);
}

ZTEST(storage, test_defaults_change_ram_until_explicit_save)
{
	set_mask(0x12U);
	zassert_ok(comm_storage_config_save());
	zassert_ok(comm_storage_config_defaults());
	zassert_equal(route_mask(), 0x3fU);
	zassert_ok(comm_storage_config_load());
	zassert_equal(route_mask(), 0x12U);
}

ZTEST(storage, test_reject_wrong_configuration_version)
{
	const uint8_t value[] = {2U, 0x15U, 0U, 0U};

	assert_invalid_config(value, sizeof(value));
}

ZTEST(storage, test_reject_short_and_long_configuration)
{
	const uint8_t value[] = {1U, 0x15U, 0U, 0U, 0U};

	assert_invalid_config(value, 3U);
	assert_invalid_config(value, sizeof(value));
}

ZTEST(storage, test_reject_out_of_range_port_bits)
{
	const uint8_t value[] = {1U, 0x40U, 0U, 0U};

	assert_invalid_config(value, sizeof(value));
}

ZTEST(storage, test_reject_nonzero_reserved_configuration_bytes)
{
	const uint8_t first[] = {1U, 0x15U, 1U, 0U};
	const uint8_t second[] = {1U, 0x15U, 0U, 1U};

	assert_invalid_config(first, sizeof(first));
	assert_invalid_config(second, sizeof(second));
}

ZTEST(storage, test_valid_configuration_recovers_after_bad_record)
{
	const uint8_t value[] = {9U, 0x15U, 0U, 0U};
	struct comm_storage_status status;

	assert_invalid_config(value, sizeof(value));
	set_mask(0x21U);
	zassert_ok(comm_storage_config_save());
	set_mask(0U);
	zassert_ok(comm_storage_config_load());
	zassert_equal(route_mask(), 0x21U);
	zassert_ok(comm_storage_get_status(&status));
	zassert_ok(status.config_error);
}

ZTEST(storage, test_failed_save_keeps_previous_nvs_value)
{
	set_mask(0x15U);
	zassert_ok(comm_storage_config_save());
	set_mask(0x2aU);
	flash_simulator_set_callbacks(flash, &write_fault);
	zassert_true(comm_storage_config_save() < 0);
	flash_simulator_set_callbacks(flash, NULL);
	zassert_ok(comm_storage_test_reload_settings());
	zassert_equal(route_mask(), 0x15U);
}

ZTEST(storage, test_explicit_format_mounts_replay)
{
	struct comm_storage_status status;

	zassert_ok(comm_storage_format(COMM_STORAGE_REPLAY));
	zassert_ok(comm_storage_get_status(&status));
	zassert_true(status.mounted[COMM_STORAGE_REPLAY]);
	zassert_ok(status.mount_error[COMM_STORAGE_REPLAY]);
	zassert_ok(comm_storage_selftest(COMM_STORAGE_REPLAY));
}

ZTEST(storage, test_littlefs_remount_retains_file)
{
	static const uint8_t data[] = {0U, 1U, 2U, 0xffU, 0xaaU, 0x55U};
	const char *path = "/lfs/replay/retained.bin";

	zassert_ok(comm_storage_format(COMM_STORAGE_REPLAY));
	write_file(path, data, sizeof(data));
	zassert_ok(comm_storage_test_remount(COMM_STORAGE_REPLAY));
	assert_file(path, data, sizeof(data));
	zassert_ok(fs_unlink(path));
}

ZTEST(storage, test_replay_format_preserves_log_and_configuration)
{
	const char *path = "/lfs/log/isolation.bin";

	write_file(path, canary, sizeof(canary));
	set_mask(0x06U);
	zassert_ok(comm_storage_config_save());
	zassert_ok(comm_storage_format(COMM_STORAGE_REPLAY));
	assert_file(path, canary, sizeof(canary));
	zassert_ok(comm_storage_selftest(COMM_STORAGE_LOG));
	set_mask(0x3fU);
	zassert_ok(comm_storage_config_load());
	zassert_equal(route_mask(), 0x06U);
	zassert_ok(fs_unlink(path));
}

ZTEST(storage, test_filesystem_write_failure_recovers)
{
	zassert_ok(comm_storage_format(COMM_STORAGE_REPLAY));
	flash_simulator_set_callbacks(flash, &write_fault);
	zassert_true(comm_storage_selftest(COMM_STORAGE_REPLAY) < 0);
	flash_simulator_set_callbacks(flash, NULL);
	zassert_ok(comm_storage_format(COMM_STORAGE_REPLAY));
	zassert_ok(comm_storage_selftest(COMM_STORAGE_REPLAY));
}

ZTEST(storage, test_selftest_preserves_existing_file)
{
	const char *path = "/lfs/replay/m5-check.tmp";

	zassert_ok(comm_storage_format(COMM_STORAGE_REPLAY));
	write_file(path, canary, sizeof(canary));
	zassert_equal(comm_storage_selftest(COMM_STORAGE_REPLAY), -EEXIST);
	assert_file(path, canary, sizeof(canary));
	zassert_ok(fs_unlink(path));
	zassert_ok(comm_storage_selftest(COMM_STORAGE_REPLAY));
}

ZTEST(storage, test_erase_failure_isolates_other_volume_and_router)
{
	struct comm_storage_status status;

	zassert_ok(comm_storage_format(COMM_STORAGE_REPLAY));
	flash_simulator_set_callbacks(flash, &erase_fault);
	zassert_true(comm_storage_format(COMM_STORAGE_REPLAY) < 0);
	flash_simulator_set_callbacks(flash, NULL);
	zassert_ok(comm_storage_get_status(&status));
	zassert_false(status.mounted[COMM_STORAGE_REPLAY]);
	zassert_true(status.mount_error[COMM_STORAGE_REPLAY] < 0);
	zassert_equal(comm_storage_selftest(COMM_STORAGE_REPLAY), -ENODEV);
	zassert_ok(comm_storage_selftest(COMM_STORAGE_LOG));
	assert_router_works();
	zassert_ok(comm_storage_format(COMM_STORAGE_REPLAY));
	zassert_ok(comm_storage_selftest(COMM_STORAGE_REPLAY));
}

ZTEST(storage, test_initialization_is_idempotent)
{
	const char *path = "/lfs/replay/init.bin";

	zassert_ok(comm_storage_format(COMM_STORAGE_REPLAY));
	write_file(path, canary, sizeof(canary));
	zassert_ok(comm_storage_init());
	assert_file(path, canary, sizeof(canary));
	zassert_ok(fs_unlink(path));
}

ZTEST(storage, test_invalid_api_arguments)
{
	zassert_equal(comm_storage_get_status(NULL), -EINVAL);
	zassert_equal(comm_router_set_enabled_mask(0x40U), -EINVAL);
	zassert_equal(route_mask(), 0x3fU);
	zassert_equal(comm_storage_format(COMM_STORAGE_VOLUME_COUNT), -EINVAL);
	zassert_equal(comm_storage_format((enum comm_storage_volume)-1), -EINVAL);
	zassert_equal(comm_storage_selftest(COMM_STORAGE_VOLUME_COUNT), -EINVAL);
	zassert_equal(comm_storage_test_remount(COMM_STORAGE_VOLUME_COUNT), -EINVAL);
	zassert_is_null(comm_storage_mountpoint(COMM_STORAGE_VOLUME_COUNT));
	zassert_equal(strcmp(comm_storage_mountpoint(COMM_STORAGE_LOG), "/lfs/log"), 0);
	zassert_equal(strcmp(comm_storage_mountpoint(COMM_STORAGE_REPLAY), "/lfs/replay"), 0);
}

ZTEST(storage, test_z_native_fs_logging_latches_volume_until_reboot)
{
	static char contents[4097];
	struct comm_storage_status status;
	struct fs_dir_t directory;
	struct fs_dirent entry;
	bool found = false;

	zassert_ok(comm_storage_log_start());
	zassert_ok(comm_storage_log_start());
	LOG_INF("M5_NATIVE_FS_BACKEND_CHECK");
	/* The native deferred logger syncs after its processing thread drains messages. */
	for (unsigned int attempt = 0U; attempt < 100U && !found; attempt++) {
		k_sleep(K_MSEC(10));
		fs_dir_t_init(&directory);
		zassert_ok(fs_opendir(&directory, "/lfs/log"));
		while (true) {
			zassert_ok(fs_readdir(&directory, &entry));
			if (entry.name[0] == '\0') {
				break;
			}
			if (entry.type == FS_DIR_ENTRY_FILE &&
			    strncmp(entry.name, "log.", 4U) == 0 && entry.size > 0U) {
				struct fs_file_t file;
				char path[sizeof(entry.name) + sizeof("/lfs/log/")];

				(void)snprintf(path, sizeof(path), "/lfs/log/%s", entry.name);
				fs_file_t_init(&file);
				zassert_ok(fs_open(&file, path, FS_O_READ));
				ssize_t count = fs_read(&file, contents, sizeof(contents) - 1U);

				zassert_true(count >= 0);
				contents[count] = '\0';
				found = strstr(contents, "M5_NATIVE_FS_BACKEND_CHECK") != NULL;
				zassert_ok(fs_close(&file));
			}
		}
		zassert_ok(fs_closedir(&directory));
	}
	zassert_true(found, "native log backend did not persist the test marker");
	zassert_ok(comm_storage_get_status(&status));
	zassert_true(status.log_started);
	zassert_true(status.mounted[COMM_STORAGE_LOG]);
	int previous_error = status.mount_error[COMM_STORAGE_LOG];

	zassert_equal(comm_storage_format(COMM_STORAGE_LOG), -EBUSY);
	zassert_equal(comm_storage_test_remount(COMM_STORAGE_LOG), -EBUSY);
	zassert_ok(comm_storage_get_status(&status));
	zassert_true(status.mounted[COMM_STORAGE_LOG]);
	zassert_equal(status.mount_error[COMM_STORAGE_LOG], previous_error);
}

ZTEST(storage, test_router_runs_with_blank_filesystem_state)
{
	zassert_false(blank_status.mounted[COMM_STORAGE_REPLAY]);
	assert_router_works();
}

ZTEST_SUITE(storage, NULL, setup, before, after, NULL);
