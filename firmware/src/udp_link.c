/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/socket.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/fdtable.h>
#include <links.h>

LOG_MODULE_REGISTER(comm_udp);

K_MUTEX_DEFINE(socket_mutex);
static K_THREAD_STACK_DEFINE(udp_rx_stack, 6144);
static K_THREAD_STACK_DEFINE(udp_tx_stack, 4096);
static struct k_thread rx_thread;
static struct k_thread tx_thread;
static struct net_if *iface;
static struct net_sockaddr_in local;
static struct net_sockaddr_in peer;
static int udp_fd = -1;
static bool initialized;

static void close_socket(void)
{
	k_mutex_lock(&socket_mutex, K_FOREVER);
	(void)comm_router_set_ready(COMM_PORT_ETH, false);
	if (udp_fd >= 0) {
		if (zsock_close(udp_fd) != 0) {
			comm_link_count(COMM_PORT_ETH, COMM_LINK_DRIVER_ERRORS);
		}
		udp_fd = -1;
	}
	k_mutex_unlock(&socket_mutex);
}

static int open_socket(void)
{
	int fd = zsock_socket(NET_AF_INET, NET_SOCK_DGRAM, NET_IPPROTO_UDP);

	if (fd < 0) {
		return -errno;
	}
	if (zsock_fcntl(fd, ZVFS_F_SETFL, ZVFS_O_NONBLOCK) < 0 ||
	    zsock_bind(fd, (struct net_sockaddr *)&local, sizeof(local)) < 0) {
		int err = -errno;

		(void)zsock_close(fd);
		return err;
	}
	k_mutex_lock(&socket_mutex, K_FOREVER);
	udp_fd = fd;
	(void)comm_router_set_ready(COMM_PORT_ETH, true);
	k_mutex_unlock(&socket_mutex);
	comm_link_count(COMM_PORT_ETH, COMM_LINK_RESTARTS);
	return 0;
}

static void rx_entry(void *a, void *b, void *c)
{
	uint8_t wire[COMM_MAX_WIRE_SIZE + 1U];
	uint32_t generation = 0U;
	uint64_t retry_after = 0U;

	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);
	while (true) {
		uint32_t current = 0U;
		bool enabled = comm_link_port_state(COMM_PORT_ETH, &current);

		if (current != generation || !enabled || !net_if_is_up(iface)) {
			close_socket();
			(void)comm_link_port_state(COMM_PORT_ETH, &generation);
		}
		if (!enabled || !net_if_is_up(iface)) {
			k_sleep(K_MSEC(20));
			continue;
		}
		if (udp_fd < 0) {
			if ((uint64_t)k_uptime_get() < retry_after) {
				k_sleep(K_MSEC(20));
				continue;
			}
			if (open_socket() != 0) {
				comm_link_count(COMM_PORT_ETH, COMM_LINK_DRIVER_ERRORS);
				retry_after = (uint64_t)k_uptime_get() + 250U;
				continue;
			}
		}
		struct zsock_pollfd pollfd = {.fd = udp_fd, .events = ZSOCK_POLLIN};
		int polled = zsock_poll(&pollfd, 1, 20);

		if (polled < 0 || (pollfd.revents & (ZSOCK_POLLERR | ZSOCK_POLLNVAL)) != 0) {
			comm_link_count(COMM_PORT_ETH, COMM_LINK_DRIVER_ERRORS);
			close_socket();
			retry_after = (uint64_t)k_uptime_get() + 250U;
			continue;
		}
		if ((pollfd.revents & ZSOCK_POLLIN) == 0) {
			continue;
		}
		struct net_sockaddr_in from;
		net_socklen_t from_length = sizeof(from);
		ssize_t length = zsock_recvfrom(udp_fd, wire, sizeof(wire), ZSOCK_MSG_DONTWAIT,
					      (struct net_sockaddr *)&from, &from_length);

		if (length < 0) {
			if (errno != EAGAIN && errno != EWOULDBLOCK) {
				comm_link_count(COMM_PORT_ETH, COMM_LINK_DRIVER_ERRORS);
			}
			continue;
		}
		if (from_length != sizeof(from) || from.sin_family != NET_AF_INET ||
		    from.sin_addr.s_addr != peer.sin_addr.s_addr || from.sin_port != peer.sin_port) {
			comm_link_count(COMM_PORT_ETH, COMM_LINK_FILTERED);
			continue;
		}
		uint32_t after;

		if (!comm_link_port_state(COMM_PORT_ETH, &after) || after != generation) {
			continue;
		}
		comm_link_count(COMM_PORT_ETH, COMM_LINK_RX_FRAMES);
		int err = comm_router_submit_wire_at_generation(COMM_PORT_ETH, wire,
							(size_t)length, generation);

		if (err != 0) {
			comm_link_count(COMM_PORT_ETH, COMM_LINK_RX_DROPPED);
			if (err == -EBADMSG) {
				comm_link_count(COMM_PORT_ETH, COMM_LINK_CRC_ERRORS);
			}
		}
	}
}

static void tx_entry(void *a, void *b, void *c)
{
	struct comm_message message;
	uint8_t wire[COMM_MAX_WIRE_SIZE];

	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);
	while (true) {
		uint32_t generation;

		if (comm_router_take_tx_tagged(COMM_PORT_ETH, &message, &generation) != 0) {
			k_sleep(K_MSEC(5));
			continue;
		}
		size_t length;
		int err = comm_message_encode(&message, wire, sizeof(wire), &length);
		uint32_t current;

		k_mutex_lock(&socket_mutex, K_FOREVER);
		if (err == 0 && (udp_fd < 0 || !comm_link_port_state(COMM_PORT_ETH, &current) ||
				 current != generation)) {
			err = -ENETDOWN;
		}
		if (err == 0) {
			ssize_t sent = zsock_sendto(udp_fd, wire, length, ZSOCK_MSG_DONTWAIT,
						  (struct net_sockaddr *)&peer, sizeof(peer));

			if (sent < 0) {
				err = -errno;
			} else if ((size_t)sent != length) {
				err = -EIO;
			}
		}
		k_mutex_unlock(&socket_mutex);
		(void)comm_router_report_tx(COMM_PORT_ETH, message.length, err);
		comm_link_count(COMM_PORT_ETH, err == 0 ? COMM_LINK_TX_FRAMES :
				COMM_LINK_DRIVER_ERRORS);
	}
}

int comm_udp_link_start(void)
{
	struct net_in_addr netmask;
	struct net_in_addr gateway;

	if (initialized) {
		return -EALREADY;
	}
	iface = net_if_get_default();
	if (iface == NULL) {
		return -ENODEV;
	}
	local.sin_family = NET_AF_INET;
	local.sin_port = sys_cpu_to_be16(CONFIG_COMM_UDP_PORT);
	peer.sin_family = NET_AF_INET;
	peer.sin_port = sys_cpu_to_be16(CONFIG_COMM_UDP_PEER_PORT);
	if (zsock_inet_pton(NET_AF_INET, CONFIG_COMM_IPV4_ADDR, &local.sin_addr) != 1 ||
	    zsock_inet_pton(NET_AF_INET, CONFIG_COMM_UDP_PEER_ADDR, &peer.sin_addr) != 1 ||
	    zsock_inet_pton(NET_AF_INET, CONFIG_COMM_IPV4_NETMASK, &netmask) != 1 ||
	    zsock_inet_pton(NET_AF_INET, CONFIG_COMM_IPV4_GATEWAY, &gateway) != 1) {
		return -EINVAL;
	}
	if (net_if_ipv4_addr_add(iface, &local.sin_addr, NET_ADDR_MANUAL, 0) == NULL) {
		return -ENOMEM;
	}
	if (!net_if_ipv4_set_netmask_by_addr(iface, &local.sin_addr, &netmask)) {
		return -EINVAL;
	}
	net_if_ipv4_set_gw(iface, &gateway);
	int err = net_if_up(iface);

	if (err != 0 && err != -EALREADY) {
		return err;
	}
	initialized = true;
	k_tid_t tid = k_thread_create(&rx_thread, udp_rx_stack, K_THREAD_STACK_SIZEOF(udp_rx_stack),
				     rx_entry, NULL, NULL, NULL, 5, 0, K_NO_WAIT);

	/* Thread name is diagnostic only; failure does not affect adapter operation. */
	(void)k_thread_name_set(tid, "udp_rx");
	tid = k_thread_create(&tx_thread, udp_tx_stack, K_THREAD_STACK_SIZEOF(udp_tx_stack),
			      tx_entry, NULL, NULL, NULL, 6, 0, K_NO_WAIT);
	(void)k_thread_name_set(tid, "udp_tx");
	LOG_INF("UDP %s:%u, fixed peer %s:%u", CONFIG_COMM_IPV4_ADDR,
		(unsigned int)CONFIG_COMM_UDP_PORT, CONFIG_COMM_UDP_PEER_ADDR,
		(unsigned int)CONFIG_COMM_UDP_PEER_PORT);
	return 0;
}
