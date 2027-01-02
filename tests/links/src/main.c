/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <errno.h>
#include <string.h>
#include <zephyr/drivers/can.h>
#include <zephyr/kernel.h>
#include <zephyr/net/socket.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/ztest.h>
#include <can_transport.h>
#include <links.h>
#include <links_test.h>

static const struct device *const dev = DEVICE_DT_GET(DT_ALIAS(comm_can));
K_MSGQ_DEFINE(captured, sizeof(struct can_frame), 144, 4);
static int peer_fd;
static struct net_sockaddr_in board;
static uint8_t token = 30U;

static void capture(const struct device *device, struct can_frame *frame, void *user)
{
	ARG_UNUSED(device);
	ARG_UNUSED(user);
	(void)k_msgq_put(&captured, frame, K_NO_WAIT);
}

static struct comm_message make_message(uint16_t length)
{
	struct comm_message message = {.id = 0x2345, .flags = 1, .length = length};

	for (size_t i = 0; i < length; i++) {
		message.payload[i] = (uint8_t)(i * 13U + 7U);
	}
	return message;
}

static void equal_message(const struct comm_message *left, const struct comm_message *right)
{
	zassert_equal(left->id, right->id);
	zassert_equal(left->length, right->length);
	zassert_equal(left->flags, right->flags);
	zassert_mem_equal(left->payload, right->payload, left->length);
}

static void wait_ready(enum comm_port port, bool expected)
{
	int64_t deadline = k_uptime_get() + 3000;
	struct comm_router_snapshot snapshot;

	do {
		zassert_ok(comm_router_get_snapshot(&snapshot));
		if (snapshot.ports[port].ready == expected) {
			return;
		}
		k_sleep(K_MSEC(1));
	} while (k_uptime_get() < deadline);
	zassert_true(false, "Port %d readiness did not reach %d", (int)port, (int)expected);
}

static void *setup(void)
{
	const struct can_filter filter = {.id = COMM_CAN_TX_BASE, .mask = COMM_CAN_ID_MASK};
	struct net_sockaddr_in address = {
		.sin_family = NET_AF_INET,
		.sin_port = sys_cpu_to_be16(4243),
	};

	zassert_true(device_is_ready(dev));
	zassert_ok(comm_router_init());
	zassert_true(can_add_rx_filter(dev, capture, NULL, &filter) >= 0);
	peer_fd = zsock_socket(NET_AF_INET, NET_SOCK_DGRAM, NET_IPPROTO_UDP);
	zassert_true(peer_fd >= 0);
	zassert_equal(zsock_inet_pton(NET_AF_INET, "127.0.0.1", &address.sin_addr), 1);
	zassert_ok(zsock_bind(peer_fd, (struct net_sockaddr *)&address, sizeof(address)));
	board = address;
	board.sin_port = sys_cpu_to_be16(4242);
	zassert_ok(comm_udp_link_start());
	zassert_ok(comm_can_link_start());
	wait_ready(COMM_PORT_ETH, true);
	wait_ready(COMM_PORT_CAN3, true);
	return NULL;
}

static void before(void *fixture)
{
	uint8_t bytes[COMM_MAX_WIRE_SIZE + 1U];

	ARG_UNUSED(fixture);
	k_msgq_purge(&captured);
	while (zsock_recv(peer_fd, bytes, sizeof(bytes), ZSOCK_MSG_DONTWAIT) >= 0) {
	}
}

static void send_udp(int socket, const struct comm_message *message)
{
	uint8_t wire[COMM_MAX_WIRE_SIZE];
	size_t length;

	zassert_ok(comm_message_encode(message, wire, sizeof(wire), &length));
	zassert_equal(zsock_sendto(socket, wire, length, 0, (struct net_sockaddr *)&board,
				   sizeof(board)), (ssize_t)length);
}

static void receive_can(struct comm_message *message)
{
	struct comm_can_rx rx = {0};
	struct can_frame frame;
	int err = 0;

	while (err == 0) {
		if (k_msgq_get(&captured, &frame, K_SECONDS(2)) != 0) {
			zassert_true(false, "No CAN output");
			return;
		}
		if ((frame.id & COMM_CAN_ID_MASK) != COMM_CAN_TX_BASE) {
			zassert_true(false, "Unexpected CAN ID 0x%x", (unsigned int)frame.id);
			return;
		}
		err = comm_can_rx_feed(&rx, (uint8_t)(frame.id & 0xffU), frame.data, frame.dlc,
				       (uint64_t)k_uptime_get(), message);
		if (err < 0) {
			zassert_true(false, "Invalid CAN output: %d", err);
			return;
		}
	}
	zassert_equal(err, 1);
}

static int inject(uint8_t sequence, const uint8_t data[8], void *corrupt)
{
	struct can_frame frame = {.id = COMM_CAN_RX_BASE + sequence, .dlc = 8};

	memcpy(frame.data, data, 8U);
	if (corrupt != NULL && sequence == 2U) {
		frame.data[0] ^= 1U;
	}
	int err = can_send(dev, &frame, K_MSEC(100), NULL, NULL);

	/* Give the real RX adapter time to consume its callback queue. */
	k_sleep(K_MSEC(1));
	return err;
}

static void receive_udp(struct comm_message *message)
{
	uint8_t wire[COMM_MAX_WIRE_SIZE + 1U];
	struct zsock_pollfd pollfd = {.fd = peer_fd, .events = ZSOCK_POLLIN};

	if (zsock_poll(&pollfd, 1, 2000) != 1) {
		zassert_true(false, "No UDP output");
		return;
	}
	ssize_t length = zsock_recv(peer_fd, wire, sizeof(wire), 0);

	if (length < 0) {
		zassert_true(false, "UDP receive failed: %d", errno);
		return;
	}
	zassert_ok(comm_message_decode(wire, (size_t)length, message));
}

ZTEST(links, test_bidirectional_boundaries)
{
	static const uint16_t lengths[] = {0, 1, 1024};
	struct comm_message received;

	for (size_t i = 0; i < ARRAY_SIZE(lengths); i++) {
		struct comm_message message = make_message(lengths[i]);

		send_udp(peer_fd, &message);
		receive_can(&received);
		equal_message(&message, &received);
		zassert_ok(comm_can_fragment(&message, token++, inject, NULL));
		receive_udp(&received);
		equal_message(&message, &received);
	}
}

ZTEST(links, test_can_crc_error_then_recovery)
{
	struct comm_message message = make_message(17);
	struct comm_message received;
	struct comm_link_snapshot old;
	struct comm_link_snapshot current;
	struct zsock_pollfd pollfd = {.fd = peer_fd, .events = ZSOCK_POLLIN};

	zassert_ok(comm_link_snapshot(COMM_PORT_CAN3, &old));
	zassert_ok(comm_can_fragment(&message, token++, inject, &message));
	zassert_equal(zsock_poll(&pollfd, 1, 100), 0);
	zassert_ok(comm_link_snapshot(COMM_PORT_CAN3, &current));
	zassert_equal(current.counters[COMM_LINK_CRC_ERRORS],
		      old.counters[COMM_LINK_CRC_ERRORS] + 1U);
	zassert_ok(comm_can_fragment(&message, token++, inject, NULL));
	receive_udp(&received);
	equal_message(&message, &received);
}

ZTEST(links, test_disable_can_and_restore)
{
	struct comm_message message = make_message(1);
	struct comm_message received;
	struct can_frame frame;

	zassert_ok(comm_router_set_enabled(COMM_PORT_CAN3, false));
	wait_ready(COMM_PORT_CAN3, false);
	k_sleep(K_MSEC(30));
	send_udp(peer_fd, &message);
	k_sleep(K_MSEC(50));
	zassert_not_equal(k_msgq_get(&captured, &frame, K_NO_WAIT), 0);
	zassert_ok(comm_router_set_enabled(COMM_PORT_CAN3, true));
	wait_ready(COMM_PORT_CAN3, true);
	send_udp(peer_fd, &message);
	receive_can(&received);
	equal_message(&message, &received);
}

ZTEST(links, test_nonpeer_and_oversized_udp_are_rejected)
{
	struct comm_message message = make_message(1);
	struct comm_message received;
	struct can_frame frame;
	uint8_t oversized[COMM_MAX_WIRE_SIZE + 50U] = {0};
	int foreign = zsock_socket(NET_AF_INET, NET_SOCK_DGRAM, NET_IPPROTO_UDP);

	zassert_true(foreign >= 0);
	send_udp(foreign, &message);
	zassert_ok(zsock_close(foreign));
	zassert_equal(zsock_sendto(peer_fd, oversized, sizeof(oversized), 0,
				   (struct net_sockaddr *)&board, sizeof(board)),
		      (ssize_t)sizeof(oversized));
	k_sleep(K_MSEC(100));
	zassert_not_equal(k_msgq_get(&captured, &frame, K_NO_WAIT), 0);
	send_udp(peer_fd, &message);
	receive_can(&received);
	equal_message(&message, &received);
}

ZTEST(links, test_reserved_id_over_udp_is_not_forwarded)
{
	struct comm_message reserved = {.id = 0x0001U, .flags = 0U, .length = 9U};
	struct comm_router_snapshot old;
	struct comm_router_snapshot current;
	struct can_frame frame;
	int64_t deadline = k_uptime_get() + 500;

	zassert_ok(comm_router_get_snapshot(&old));
	for (size_t i = 0U; i < reserved.length; i++) {
		reserved.payload[i] = (uint8_t)(i + 1U);
	}
	send_udp(peer_fd, &reserved);
	do {
		zassert_ok(comm_router_get_snapshot(&current));
		if (current.ports[COMM_PORT_ETH].stats.unsupported >
		    old.ports[COMM_PORT_ETH].stats.unsupported) {
			break;
		}
		k_sleep(K_MSEC(1));
	} while (k_uptime_get() < deadline);
	zassert_equal(current.ports[COMM_PORT_ETH].stats.unsupported,
		      old.ports[COMM_PORT_ETH].stats.unsupported + 1U);
	k_sleep(K_MSEC(50));
	zassert_not_equal(k_msgq_get(&captured, &frame, K_NO_WAIT), 0);
}

ZTEST(links, test_stale_source_generation_cannot_submit)
{
	struct comm_router_snapshot snapshot;
	struct comm_message message = make_message(1);
	uint8_t wire[COMM_MAX_WIRE_SIZE];
	size_t written;

	zassert_ok(comm_router_get_snapshot(&snapshot));
	uint32_t generation = snapshot.ports[COMM_PORT_ETH].generation;

	zassert_ok(comm_router_set_enabled(COMM_PORT_ETH, false));
	zassert_ok(comm_router_set_enabled(COMM_PORT_ETH, true));
	zassert_equal(comm_router_submit_at_generation(COMM_PORT_ETH, &message, generation),
		      -ENETDOWN);
	zassert_ok(comm_message_encode(&message, wire, sizeof(wire), &written));
	zassert_equal(comm_router_submit_wire_at_generation(COMM_PORT_ETH, wire, written, generation),
		      -ENETDOWN);
	/* Let the adapter observe the generation, close, and rebind its real socket. */
	k_sleep(K_MSEC(100));
	wait_ready(COMM_PORT_ETH, true);
	send_udp(peer_fd, &message);
	struct comm_message received;

	receive_can(&received);
	equal_message(&message, &received);
}

ZTEST(links, test_tx_completion_timeout_isolated_and_recovery)
{
	struct comm_message message = make_message(1);
	struct comm_message received;
	struct comm_link_snapshot old;
	struct comm_link_snapshot current;

	zassert_ok(comm_link_snapshot(COMM_PORT_CAN3, &old));
	zassert_ok(comm_router_set_ready(COMM_PORT_USB, true));
	comm_can_link_test_drop_completion();
	send_udp(peer_fd, &message);
	int64_t deadline = k_uptime_get() + 80;
	int err;

	do {
		err = comm_router_take_tx(COMM_PORT_USB, &received);
		if (err == 0) {
			break;
		}
		k_sleep(K_MSEC(1));
	} while (k_uptime_get() < deadline);
	zassert_ok(err, "Other destination blocked behind CAN completion");
	equal_message(&message, &received);
	zassert_ok(comm_router_set_ready(COMM_PORT_USB, false));
	deadline = k_uptime_get() + 1000;
	do {
		zassert_ok(comm_link_snapshot(COMM_PORT_CAN3, &current));
		if (current.counters[COMM_LINK_TX_TIMEOUTS] > old.counters[COMM_LINK_TX_TIMEOUTS]) {
			break;
		}
		k_sleep(K_MSEC(1));
	} while (k_uptime_get() < deadline);
	zassert_equal(current.counters[COMM_LINK_TX_TIMEOUTS],
		      old.counters[COMM_LINK_TX_TIMEOUTS] + 1U);
	wait_ready(COMM_PORT_CAN3, true);
	k_msgq_purge(&captured);
	send_udp(peer_fd, &message);
	receive_can(&received);
	equal_message(&message, &received);
}

ZTEST_SUITE(links, NULL, setup, before, NULL, NULL);
