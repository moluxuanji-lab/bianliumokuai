/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/shell/shell.h>
#include <router.h>
#if defined(CONFIG_COMM_ETH_CAN3)
#include <links.h>
#if defined(CONFIG_ETH_DRIVER) && DT_NODE_HAS_STATUS_OKAY(DT_ALIAS(eth_phy))
#include <zephyr/device.h>
#include <zephyr/net/phy.h>
#define COMM_SHELL_HAS_PHY 1
#endif
#endif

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
	shell_print(shell, "uptime_ms=%lld physical_links=%s ingress=%u/%u",
		    (long long)k_uptime_get(),
		    IS_ENABLED(CONFIG_COMM_ETH_CAN3) ? "eth,can3" : "disabled",
		    snapshot.ingress_pending, COMM_QUEUE_DEPTH);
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

#if defined(CONFIG_COMM_ETH_CAN3)
static int cmd_links(const struct shell *shell, size_t argc, char **argv)
{
	const enum comm_port ports[] = {COMM_PORT_ETH, COMM_PORT_CAN3};

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	shell_print(shell, "IPv4=%s UDP=%u peer=%s:%u CAN3 RX=0x4xx TX=0x5xx",
		    CONFIG_COMM_IPV4_ADDR, (unsigned int)CONFIG_COMM_UDP_PORT,
		    CONFIG_COMM_UDP_PEER_ADDR, (unsigned int)CONFIG_COMM_UDP_PEER_PORT);
	for (size_t i = 0U; i < ARRAY_SIZE(ports); i++) {
		struct comm_link_snapshot s;
		int err = comm_link_snapshot(ports[i], &s);

		if (err != 0) {
			shell_error(shell, "Link stats unavailable for %s (%d)",
				    comm_port_name(ports[i]), err);
			return err;
		}
		shell_print(shell, "%s rx_frames=%u tx_frames=%u dropped=%u rx_timeout=%u "
			    "crc_error=%u driver_error=%u tx_timeout=%u filtered=%u restarts=%u",
			    comm_port_name(ports[i]),
			    (unsigned int)s.counters[COMM_LINK_RX_FRAMES],
			    (unsigned int)s.counters[COMM_LINK_TX_FRAMES],
			    (unsigned int)s.counters[COMM_LINK_RX_DROPPED],
			    (unsigned int)s.counters[COMM_LINK_RX_TIMEOUTS],
			    (unsigned int)s.counters[COMM_LINK_CRC_ERRORS],
			    (unsigned int)s.counters[COMM_LINK_DRIVER_ERRORS],
			    (unsigned int)s.counters[COMM_LINK_TX_TIMEOUTS],
			    (unsigned int)s.counters[COMM_LINK_FILTERED],
			    (unsigned int)s.counters[COMM_LINK_RESTARTS]);
	}
	return 0;
}

#if defined(COMM_SHELL_HAS_PHY)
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
		shell_error(shell, "PHY read failed (%d)", err);
		return err;
	}
	shell_print(shell, "PHY addr=1 id=%08x link=%u speed=%u duplex=%s",
		    (unsigned int)(((high & 0xffffU) << 16) | (low & 0xffffU)),
		    (unsigned int)state.is_up,
		    state.is_up ? (PHY_LINK_IS_SPEED_100M(state.speed) ? 100U : 10U) : 0U,
		    PHY_LINK_IS_FULL_DUPLEX(state.speed) ? "full" : "half");
	return 0;
}
#endif

SHELL_STATIC_SUBCMD_SET_CREATE(link_commands,
	SHELL_CMD_ARG(status, NULL, "Show transport configuration and counters", cmd_links, 1, 0),
#if defined(COMM_SHELL_HAS_PHY)
	SHELL_CMD_ARG(phy, NULL, "Read PHY ID and native link state", cmd_phy, 1, 0),
#endif
	SHELL_SUBCMD_SET_END
);
SHELL_CMD_ARG_REGISTER(links, &link_commands, "Ethernet and CAN3 diagnostics", cmd_links, 1, 0);
#endif

SHELL_CMD_ARG_REGISTER(status, NULL, "Show system status", cmd_status, 1, 0);
SHELL_CMD_ARG_REGISTER(version, NULL, "Show firmware and protocol version", cmd_version, 1, 0);
SHELL_CMD_REGISTER(route, &route_commands, "Communication router", NULL);
