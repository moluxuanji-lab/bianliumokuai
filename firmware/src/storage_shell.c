/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <comm/router.h>
#include <comm/storage.h>

enum storage_operation {
	STORAGE_STATUS,
	STORAGE_RETRY,
	STORAGE_FORMAT,
	STORAGE_TEST,
	STORAGE_LOG_START,
	STORAGE_CONFIG_SAVE,
	STORAGE_CONFIG_LOAD,
	STORAGE_CONFIG_DEFAULTS,
};

struct storage_request {
	enum storage_operation operation;
	enum comm_storage_volume volume;
};

struct storage_response {
	int result;
	struct comm_storage_status status;
};

K_MSGQ_DEFINE(storage_requests, sizeof(struct storage_request), 1, 4);
K_MUTEX_DEFINE(storage_request_lock);
K_SEM_DEFINE(storage_request_done, 0, 1);
static struct storage_response completed_response;

/* Requests contain values only. The calling shell owns the request lock until
 * completion, so another shell cannot replace the shared response or consume
 * its completion semaphore.
 */
static int storage_execute(enum storage_operation operation, enum comm_storage_volume volume,
			   struct storage_response *response)
{
	const struct storage_request request = {.operation = operation, .volume = volume};
	int err;

	k_mutex_lock(&storage_request_lock, K_FOREVER);
	err = k_msgq_put(&storage_requests, &request, K_NO_WAIT);
	if (err == 0) {
		err = k_sem_take(&storage_request_done, K_FOREVER);
		if (err == 0) {
			*response = completed_response;
			err = response->result;
		}
	}
	k_mutex_unlock(&storage_request_lock);
	return err;
}

static void storage_worker(void *p1, void *p2, void *p3)
{
	struct storage_request request;

	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);
	while (true) {
		int err;

		k_msgq_get(&storage_requests, &request, K_FOREVER);
		switch (request.operation) {
		case STORAGE_STATUS:
			err = 0;
			break;
		case STORAGE_RETRY:
			err = comm_storage_init();
			break;
		case STORAGE_FORMAT:
			err = comm_storage_format(request.volume);
			break;
		case STORAGE_TEST:
			err = comm_storage_selftest(request.volume);
			break;
		case STORAGE_LOG_START:
			err = comm_storage_log_start();
			break;
		case STORAGE_CONFIG_SAVE:
			err = comm_storage_config_save();
			break;
		case STORAGE_CONFIG_LOAD:
			err = comm_storage_config_load();
			break;
		case STORAGE_CONFIG_DEFAULTS:
			err = comm_storage_config_defaults();
			break;
		default:
			err = -EINVAL;
			break;
		}
		completed_response.result = err;
		err = comm_storage_get_status(&completed_response.status);
		if (completed_response.result == 0) {
			completed_response.result = err;
		}
		k_sem_give(&storage_request_done);
	}
}

K_THREAD_DEFINE(storage_command_thread, 4096, storage_worker, NULL, NULL, NULL, 10, 0, 0);

static int volume_parse(const char *name, enum comm_storage_volume *volume)
{
	if (strcmp(name, "log") == 0) {
		*volume = COMM_STORAGE_LOG;
		return 0;
	}
	if (strcmp(name, "replay") == 0) {
		*volume = COMM_STORAGE_REPLAY;
		return 0;
	}
	return -EINVAL;
}

static int cmd_storage_status(const struct shell *shell, size_t argc, char **argv)
{
	struct storage_response response;
	int err = storage_execute(STORAGE_STATUS, COMM_STORAGE_LOG, &response);

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	if (err != 0) {
		shell_error(shell, "Storage status failed (%d)", err);
		return err;
	}
	shell_print(shell, "flash_ready=%u settings_ready=%u init_error=%d config_error=%d",
		    response.status.flash_ready, response.status.settings_ready,
		    response.status.init_error, response.status.config_error);
	for (enum comm_storage_volume i = COMM_STORAGE_LOG; i < COMM_STORAGE_VOLUME_COUNT; i++) {
		shell_print(shell, "%s mounted=%u mount_error=%d", comm_storage_mountpoint(i),
			    response.status.mounted[i], response.status.mount_error[i]);
	}
	shell_print(shell, "log_started=%u", response.status.log_started);
	return 0;
}

static int cmd_storage_retry(const struct shell *shell, size_t argc, char **argv)
{
	struct storage_response response;
	int err = storage_execute(STORAGE_RETRY, COMM_STORAGE_LOG, &response);

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	if (err != 0) {
		shell_error(shell, "Storage initialization reported (%d), inspect storage status", err);
		return err;
	}
	shell_print(shell, "Storage initialization complete");
	return 0;
}

static int cmd_storage_format(const struct shell *shell, size_t argc, char **argv)
{
	struct storage_response response;
	enum comm_storage_volume volume;
	int err;

	ARG_UNUSED(argc);
	if (volume_parse(argv[1], &volume) != 0 || strcmp(argv[2], "ERASE") != 0) {
		shell_error(shell, "Usage storage format <log|replay> ERASE");
		return -EINVAL;
	}
	err = storage_execute(STORAGE_FORMAT, volume, &response);
	if (err != 0) {
		shell_error(shell, "Format failed (%d)", err);
		if (err == -EBUSY && volume == COMM_STORAGE_LOG) {
			shell_print(shell, "Reset the MCU before formatting an active log volume");
		}
		return err;
	}
	shell_print(shell, "%s formatted and mounted", comm_storage_mountpoint(volume));
	return 0;
}

static int cmd_storage_test(const struct shell *shell, size_t argc, char **argv)
{
	struct storage_response response;
	enum comm_storage_volume volume;
	int err;

	ARG_UNUSED(argc);
	if (volume_parse(argv[1], &volume) != 0) {
		shell_error(shell, "Usage storage test <log|replay>");
		return -EINVAL;
	}
	err = storage_execute(STORAGE_TEST, volume, &response);
	if (err != 0) {
		shell_error(shell, "Storage read/write check failed (%d)", err);
		return err;
	}
	shell_print(shell, "%s read/write/sync check passed", comm_storage_mountpoint(volume));
	return 0;
}

static int cmd_storage_log(const struct shell *shell, size_t argc, char **argv)
{
	struct storage_response response;
	int err;

	ARG_UNUSED(argc);
	if (strcmp(argv[1], "on") != 0) {
		shell_error(shell, "Usage storage log on");
		return -EINVAL;
	}
	err = storage_execute(STORAGE_LOG_START, COMM_STORAGE_LOG, &response);
	if (err != 0) {
		shell_error(shell, "File logging could not start (%d)", err);
		return err;
	}
	shell_print(shell, "File logging enabled, log formatting requires MCU reset");
	return 0;
}

static int cmd_config_show(const struct shell *shell, size_t argc, char **argv)
{
	struct storage_response response;
	struct comm_router_snapshot snapshot;
	uint8_t current_mask = 0U;
	int err = storage_execute(STORAGE_STATUS, COMM_STORAGE_LOG, &response);

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	if (err == 0) {
		err = comm_router_get_snapshot(&snapshot);
	}
	if (err != 0) {
		shell_error(shell, "Configuration status failed (%d)", err);
		return err;
	}
	for (enum comm_port port = COMM_PORT_ETH; port < COMM_PORT_COUNT; port++) {
		if (snapshot.ports[port].enabled) {
			current_mask |= BIT(port);
		}
	}
	shell_print(shell, "current_mask=0x%02x saved_mask=0x%02x settings_ready=%u config_error=%d",
		    current_mask, response.status.saved_mask, response.status.settings_ready,
		    response.status.config_error);
	shell_print(shell, "Mask bit order eth,can1,can2,rs485,usb,can3");
	shell_print(shell, "Use config save to persist the current port enable state");
	return 0;
}

static int config_operation(const struct shell *shell, enum storage_operation operation,
			    const char *completion)
{
	struct storage_response response;
	int err = storage_execute(operation, COMM_STORAGE_LOG, &response);

	if (err != 0) {
		shell_error(shell, "Configuration operation failed (%d), inspect config show", err);
		return err;
	}
	shell_print(shell, "%s", completion);
	return 0;
}

static int cmd_config_save(const struct shell *shell, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	return config_operation(shell, STORAGE_CONFIG_SAVE, "Port enable state saved to NVS");
}

static int cmd_config_load(const struct shell *shell, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	return config_operation(shell, STORAGE_CONFIG_LOAD, "Saved port enable state applied");
}

static int cmd_config_defaults(const struct shell *shell, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	return config_operation(shell, STORAGE_CONFIG_DEFAULTS,
				"Default port enable state applied, use config save to persist");
}

SHELL_STATIC_SUBCMD_SET_CREATE(storage_commands,
	SHELL_CMD_ARG(status, NULL, "Show NOR, settings and filesystem state", cmd_storage_status, 1, 0),
	SHELL_CMD_ARG(retry, NULL, "Retry storage initialization", cmd_storage_retry, 1, 0),
	SHELL_CMD_ARG(format, NULL, "<log|replay> ERASE", cmd_storage_format, 3, 0),
	SHELL_CMD_ARG(test, NULL, "<log|replay> read/write/sync check", cmd_storage_test, 2, 0),
	SHELL_CMD_ARG(log, NULL, "on enables file logging until MCU reset", cmd_storage_log, 2, 0),
	SHELL_SUBCMD_SET_END
);
SHELL_CMD_REGISTER(storage, &storage_commands, "M5 external NOR storage", NULL);

SHELL_STATIC_SUBCMD_SET_CREATE(config_commands,
	SHELL_CMD_ARG(show, NULL, "Show current and saved port masks", cmd_config_show, 1, 0),
	SHELL_CMD_ARG(save, NULL, "Save current port enable state to NVS", cmd_config_save, 1, 0),
	SHELL_CMD_ARG(load, NULL, "Apply saved port enable state", cmd_config_load, 1, 0),
	SHELL_CMD_ARG(defaults, NULL, "Apply port enable defaults to RAM", cmd_config_defaults, 1, 0),
	SHELL_SUBCMD_SET_END
);
SHELL_CMD_REGISTER(config, &config_commands, "M5 persisted port configuration", NULL);
