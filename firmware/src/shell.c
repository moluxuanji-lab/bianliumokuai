/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/shell/shell.h>
#include <router.h>

LOG_MODULE_REGISTER(comm_shell);

static int cmd_version(const struct shell *shell, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	shell_print(shell, "bianliu_comm %s; protocol=1", COMM_APP_VERSION);
	return 0;
}

static int cmd_status(const struct shell *shell, size_t argc, char **argv)
{
	struct comm_router_snapshot snapshot;
	int err = comm_router_get_snapshot(&snapshot);

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	if (err != 0) {
		shell_error(shell, "Router unavailable (%d)", err);
		return err;
	}
	shell_print(shell, "uptime_ms=%lld physical_links=disabled ingress=%u/%u",
		    (long long)k_uptime_get(), snapshot.ingress_pending, COMM_QUEUE_DEPTH);
	for (enum comm_port i = COMM_PORT_ETH; i < COMM_PORT_COUNT; i++) {
		shell_print(shell, "%s enabled=%u ready=%u tx_queue=%u/%u", comm_port_name(i),
			    snapshot.ports[i].enabled, snapshot.ports[i].ready,
			    snapshot.ports[i].queued, COMM_QUEUE_DEPTH);
	}
	return 0;
}

static int cmd_stats(const struct shell *shell, size_t argc, char **argv)
{
	struct comm_router_snapshot snapshot;
	int err = comm_router_get_snapshot(&snapshot);

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	if (err != 0) {
		shell_error(shell, "Router unavailable (%d)", err);
		return err;
	}
	for (enum comm_port i = COMM_PORT_ETH; i < COMM_PORT_COUNT; i++) {
		const struct comm_port_stats *s = &snapshot.ports[i].stats;

		shell_print(shell, "%s rx=%llu rx_bytes=%llu dispatched=%llu rx_drop=%llu "
				    "invalid=%llu unsupported=%llu ingress_full=%llu",
			    comm_port_name(i), (unsigned long long)s->rx_messages,
			    (unsigned long long)s->rx_bytes, (unsigned long long)s->rx_dispatched,
			    (unsigned long long)s->rx_dropped,
			    (unsigned long long)s->validation_errors,
			    (unsigned long long)s->unsupported, (unsigned long long)s->ingress_full);
		shell_print(shell, "  tx_enqueued=%llu tx=%llu tx_bytes=%llu tx_drop=%llu "
				    "tx_full=%llu tx_error=%llu tx_purged=%llu",
			    (unsigned long long)s->tx_enqueued, (unsigned long long)s->tx_messages,
			    (unsigned long long)s->tx_bytes, (unsigned long long)s->tx_dropped,
			    (unsigned long long)s->tx_full, (unsigned long long)s->tx_errors,
			    (unsigned long long)s->tx_purged);
	}
	return 0;
}

static int cmd_enable(const struct shell *shell, size_t argc, char **argv)
{
	enum comm_port port;
	bool enabled;
	int err;

	ARG_UNUSED(argc);
	if (comm_port_parse(argv[1], &port) != 0 ||
	    (strcmp(argv[2], "on") != 0 && strcmp(argv[2], "off") != 0)) {
		shell_error(shell, "Usage: route enable <eth|can1|can2|rs485|usb|can3> <on|off>");
		return -EINVAL;
	}
	enabled = strcmp(argv[2], "on") == 0;
	err = comm_router_set_enabled(port, enabled);
	if (err != 0) {
		shell_error(shell, "Router unavailable (%d)", err);
		return err;
	}
	LOG_INF("Port %s administrative enable=%u (RAM only)", comm_port_name(port), enabled);
	shell_print(shell, "%s enabled=%u; readiness is controlled by its adapter",
		    comm_port_name(port), enabled);
	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(route_commands,
	SHELL_CMD_ARG(status, NULL, "Show all port states", cmd_status, 1, 0),
	SHELL_CMD_ARG(stats, NULL, "Show all port counters", cmd_stats, 1, 0),
	SHELL_CMD_ARG(enable, NULL, "<port> <on|off>: change RAM-only enable", cmd_enable, 3, 0),
	SHELL_SUBCMD_SET_END
);

SHELL_CMD_ARG_REGISTER(status, NULL, "Show system status", cmd_status, 1, 0);
SHELL_CMD_ARG_REGISTER(version, NULL, "Show firmware and protocol version", cmd_version, 1, 0);
SHELL_CMD_REGISTER(route, &route_commands, "Communication router", NULL);
