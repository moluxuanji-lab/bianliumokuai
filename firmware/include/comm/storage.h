/* SPDX-License-Identifier: Apache-2.0 */
#ifndef BIANLIU_COMM_STORAGE_H_
#define BIANLIU_COMM_STORAGE_H_

#include <stdbool.h>
#include <stdint.h>

enum comm_storage_volume {
	COMM_STORAGE_LOG,
	COMM_STORAGE_REPLAY,
	COMM_STORAGE_VOLUME_COUNT
};

struct comm_storage_status {
	bool flash_ready;
	bool settings_ready;
	bool mounted[COMM_STORAGE_VOLUME_COUNT];
	bool log_started;
	int init_error;
	int config_error;
	int mount_error[COMM_STORAGE_VOLUME_COUNT];
	uint8_t saved_mask;
};

/* Thread-only, serialized internally. Call after router init, before adapters start.
 * Mount failures never format LittleFS. NVS can write recovery/GC metadata normally.
 * Failure is nonfatal to communication. Retry does not reload a live configuration.
 */
int comm_storage_init(void);
int comm_storage_get_status(struct comm_storage_status *status);
int comm_storage_config_save(void);
int comm_storage_config_load(void);
int comm_storage_config_defaults(void);
/* Explicitly destructive maintenance operation; no callers in the routing path. */
int comm_storage_format(enum comm_storage_volume volume);
int comm_storage_selftest(enum comm_storage_volume volume);
/* Native FS log backend has no public close API. Starting locks log formatting
 * and unmounting for the remainder of this boot, even after a backend I/O failure.
 */
int comm_storage_log_start(void);
const char *comm_storage_mountpoint(enum comm_storage_volume volume);

#ifdef CONFIG_ZTEST
int comm_storage_test_remount(enum comm_storage_volume volume);
int comm_storage_test_reload_settings(void);
#endif

#endif
