/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/shell/shell.h>
#include <zephyr/device.h>
#include <zephyr/net/phy.h>
#include <zephyr/drivers/can.h>
#include <comm/router.h>
#include <comm/links.h>
#include <comm/usb_link.h>
#include <comm/rs485_link.h>

LOG_MODULE_REGISTER(comm_shell, LOG_LEVEL_INF);

static int cmd_version(const struct shell *shell, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	shell_print(shell, "bianliu_comm %s; protocol=1; phase=M5", COMM_APP_VERSION);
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
	shell_print(shell, "phase=M5 uptime_ms=%lld adapters=eth,can1,can2,can3,usb,rs485 ingress=%u/%u",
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
		shell_print(shell, "  queued=%llu tx=%llu tx_bytes=%llu tx_drop=%llu "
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
		return err;
	}
	LOG_INF("Port %s administrative enable=%u (use config save to persist)",
		comm_port_name(port), enabled);
	shell_print(shell, "%s enabled=%u; readiness is controlled by its adapter",
		    comm_port_name(port), enabled);
	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(route_commands,
	SHELL_CMD_ARG(status, NULL, "Show all port states", cmd_status, 1, 0),
	SHELL_CMD_ARG(stats, NULL, "Show all port counters", cmd_stats, 1, 0),
	SHELL_CMD_ARG(enable, NULL, "<port> <on|off>: change enable, config save persists", cmd_enable, 3, 0),
	SHELL_SUBCMD_SET_END
);

static int cmd_links(const struct shell *shell, size_t argc, char **argv)
{
	const enum comm_port ports[] = {
		COMM_PORT_ETH, COMM_PORT_CAN1, COMM_PORT_CAN2, COMM_PORT_CAN3, COMM_PORT_USB,
		COMM_PORT_RS485
	};

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	shell_print(shell, "IPv4=%s UDP=%u peer=%s:%u CAN1/2/3 RX=0x4xx TX=0x5xx",
		    CONFIG_COMM_IPV4_ADDR, CONFIG_COMM_UDP_PORT, CONFIG_COMM_UDP_PEER_ADDR,
		    CONFIG_COMM_UDP_PEER_PORT);
	for (size_t i = 0U; i < ARRAY_SIZE(ports); i++) {
		struct comm_link_snapshot s;
		int err = comm_link_snapshot(ports[i], &s);

		if (err != 0) {
			return err;
		}
		shell_print(shell, "%s rx_frames=%u tx_frames=%u dropped=%u rx_timeout=%u "
			    "crc_error=%u driver_error=%u tx_timeout=%u filtered=%u restarts=%u",
			    comm_port_name(ports[i]), s.counters[0], s.counters[1], s.counters[2],
			    s.counters[3], s.counters[4], s.counters[5], s.counters[6],
			    s.counters[7], s.counters[8]);
	}
	return 0;
}

static int cmd_phy(const struct shell *shell, size_t argc, char **argv)
{
	const struct device *phy = DEVICE_DT_GET(DT_ALIAS(eth_phy));
	struct phy_link_state state;
	uint32_t high = 0U;
	uint32_t low = 0U;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	if (!device_is_ready(phy)) {
		shell_error(shell, "PHY initialization failed; inspect reset, MDIO and address 1");
		return -ENODEV;
	}
	int err = phy_read(phy, 2U, &high);

	if (err == 0) {
		err = phy_read(phy, 3U, &low);
	}
	if (err == 0) {
		err = phy_get_link_state(phy, &state);
	}
	if (err != 0) {
		return err;
	}
	shell_print(shell, "PHY addr=1 id=%08x link=%u speed=%u duplex=%s",
		    ((high & 0xffffU) << 16) | (low & 0xffffU), state.is_up,
		    state.is_up ? (PHY_LINK_IS_SPEED_100M(state.speed) ? 100U : 10U) : 0U,
		    PHY_LINK_IS_FULL_DUPLEX(state.speed) ? "full" : "half");
	return 0;
}

static int cmd_can(const struct shell *shell, size_t argc, char **argv)
{
	const struct device *const devices[] = {
		DEVICE_DT_GET(DT_ALIAS(comm_can1)), DEVICE_DT_GET(DT_ALIAS(comm_can2)),
		DEVICE_DT_GET(DT_ALIAS(comm_can)),
	};

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	for (size_t i = 0U; i < ARRAY_SIZE(devices); i++) {
		const struct device *dev = devices[i];
		struct can_bus_err_cnt errors = {0};
		enum can_state state = CAN_STATE_STOPPED;
		uint32_t clock = 0U;

		if (!device_is_ready(dev)) {
			shell_error(shell, "CAN%u device initialization failed", (unsigned int)i + 1U);
			continue;
		}
		int err = can_get_state(dev, &state, &errors);

		if (err == 0) {
			err = can_get_core_clock(dev, &clock);
		}
		if (err != 0) {
			shell_error(shell, "CAN%u diagnostic failed (%d)", (unsigned int)i + 1U, err);
			continue;
		}
		shell_print(shell, "CAN%u state=%u tx_error=%u rx_error=%u clock_hz=%u "
			    "max_std_filters=%d max_ext_filters=%d",
			    (unsigned int)i + 1U, (unsigned int)state, errors.tx_err_cnt,
			    errors.rx_err_cnt, clock, can_get_max_filters(dev, false),
			    can_get_max_filters(dev, true));
	}
	return 0;
}

static int cmd_rs485(const struct shell *shell, size_t argc, char **argv)
{
	struct comm_rs485_status status;

	ARG_UNUSED(argc); ARG_UNUSED(argv);
	comm_rs485_get_status(&status);
	shell_print(shell, "RS485 USART1 19200/8N1 board=%u peer=%u DE=PD8 setup_us=%u",
		    CONFIG_COMM_RS485_BOARD_ADDR, CONFIG_COMM_RS485_PEER_ADDR,
		    CONFIG_COMM_RS485_DE_SETUP_US);
	shell_print(shell, "started=%u ready=%u tx_active=%u quarantined=%u "
		    "ADU_timeout_ms=200 message_timeout_ms=2000",
		    status.started, status.ready, status.tx_active, status.quarantined);
	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(link_commands,
	SHELL_CMD_ARG(status, NULL, "Show transport configuration and counters", cmd_links, 1, 0),
	SHELL_CMD_ARG(phy, NULL, "Read PHY ID and native link state", cmd_phy, 1, 0),
	SHELL_CMD_ARG(can, NULL, "Read native CAN1/2/3 state and error counters", cmd_can, 1, 0),
	SHELL_CMD_ARG(rs485, NULL, "Show RS485 state and timing configuration", cmd_rs485, 1, 0),
	SHELL_SUBCMD_SET_END
);
SHELL_CMD_ARG_REGISTER(links, &link_commands, "Transport diagnostics", cmd_links, 1, 0);
SHELL_CMD_ARG_REGISTER(status, NULL, "Show M5 status", cmd_status, 1, 0);
SHELL_CMD_ARG_REGISTER(version, NULL, "Show firmware and protocol version", cmd_version, 1, 0);
SHELL_CMD_REGISTER(route, &route_commands, "Communication router", NULL);

static int cmd_usb_status(const struct shell *shell, size_t argc, char **argv)
{
	struct comm_usb_status s;

	ARG_UNUSED(argc); ARG_UNUSED(argv);
	comm_usb_get_status(&s);
	shell_print(shell, "USB power=%u configured=%u dtr=%u overcurrent=%u quarantined=%u",
		    s.powered, s.configured, s.dtr, s.overcurrent, s.quarantined);
	shell_print(shell, "Device/Host wiring pending verification; TX means driver acceptance");
	return 0;
}

static int cmd_usb_power(const struct shell *shell, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	if (strcmp(argv[1], "on") != 0 && strcmp(argv[1], "off") != 0) {
		return -EINVAL;
	}
	int err = comm_usb_power_set(strcmp(argv[1], "on") == 0);

	if (err != 0) {
		shell_error(shell, "USB power refused (%d); inspect usb status; quarantine requires reset", err);
	}
	return err;
}

SHELL_STATIC_SUBCMD_SET_CREATE(usb_commands,
	SHELL_CMD_ARG(status, NULL, "Show USB session and fault latch", cmd_usb_status, 1, 0),
	SHELL_CMD_ARG(power, NULL, "<on|off>: enable only after electrical verification", cmd_usb_power, 2, 0),
	SHELL_SUBCMD_SET_END
);
SHELL_CMD_REGISTER(usb, &usb_commands, "M2 USB diagnostics", NULL);
