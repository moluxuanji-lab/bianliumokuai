/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <string.h>
#include <zephyr/drivers/can.h>
#include <zephyr/kernel.h>
#include <zephyr/ztest.h>
#include <comm/can_transport.h>
#include <comm/links.h>

static const struct device *const devices[] = {
	DEVICE_DT_GET(DT_ALIAS(comm_can1)), DEVICE_DT_GET(DT_ALIAS(comm_can2)),
	DEVICE_DT_GET(DT_ALIAS(comm_can)),
};
static const enum comm_port ports[] = {COMM_PORT_CAN1, COMM_PORT_CAN2, COMM_PORT_CAN3};
K_MSGQ_DEFINE(captured1, sizeof(struct can_frame), 144, 4);
K_MSGQ_DEFINE(captured2, sizeof(struct can_frame), 144, 4);
K_MSGQ_DEFINE(captured3, sizeof(struct can_frame), 144, 4);
static struct k_msgq *const captured[] = {&captured1, &captured2, &captured3};
static struct can_frame packets[2][COMM_CAN_MAX_FRAMES];
static size_t packet_counts[2];
static uint8_t token;
int comm_can_port_test_drop_completion(enum comm_port port);
int comm_can_port_test_hold_rx(enum comm_port port, bool hold);

static struct comm_message make_message(uint16_t length, uint8_t salt)
{
	struct comm_message m = {.id = 0x2345U, .flags = 1U, .length = length};

	for (size_t i = 0U; i < length; i++) {
		m.payload[i] = (uint8_t)(i * 13U + salt);
	}
	return m;
}

static void equal(const struct comm_message *a, const struct comm_message *b)
{
	zassert_equal(a->id, b->id);
	zassert_equal(a->length, b->length);
	zassert_equal(a->flags, b->flags);
	zassert_mem_equal(a->payload, b->payload, a->length);
}

static void wait_ready(enum comm_port port, bool ready)
{
	struct comm_router_snapshot snapshot;
	int64_t deadline = k_uptime_get() + 2000;

	do {
		zassert_ok(comm_router_get_snapshot(&snapshot));
		if (snapshot.ports[port].ready == ready) {
			return;
		}
		k_msleep(1);
	} while (k_uptime_get() < deadline);
	zassert_unreachable("port %d readiness != %d", port, ready);
}

static void capture(const struct device *dev, struct can_frame *frame, void *user)
{
	ARG_UNUSED(dev);
	zassert_ok(k_msgq_put(user, frame, K_NO_WAIT), "capture overflow");
}

static void *setup(void)
{
	const struct can_filter filter = {.id = COMM_CAN_TX_BASE, .mask = COMM_CAN_ID_MASK};

	zassert_ok(comm_router_init());
	for (size_t i = 0U; i < ARRAY_SIZE(devices); i++) {
		zassert_true(device_is_ready(devices[i]));
		zassert_true(can_add_rx_filter(devices[i], capture, captured[i], &filter) >= 0);
		zassert_ok(comm_can_port_start(ports[i]));
		wait_ready(ports[i], true);
	}
	return NULL;
}

static void before(void *fixture)
{
	struct comm_message discarded;
	const enum comm_port mocks[] = {COMM_PORT_USB, COMM_PORT_ETH, COMM_PORT_RS485};

	ARG_UNUSED(fixture);
	for (size_t i = 0U; i < ARRAY_SIZE(ports); i++) {
		zassert_ok(comm_can_port_test_hold_rx(ports[i], false));
		zassert_ok(comm_router_set_enabled(ports[i], true));
		wait_ready(ports[i], true);
	}
	k_msleep(30);
	for (size_t i = 0U; i < ARRAY_SIZE(captured); i++) {
		k_msgq_purge(captured[i]);
	}
	/* Only this test image creates ready ports without hardware adapters. */
	for (size_t i = 0U; i < ARRAY_SIZE(mocks); i++) {
		zassert_ok(comm_router_set_ready(mocks[i], true));
		while (comm_router_take_tx(mocks[i], &discarded) == 0) { }
	}
}

struct injection { size_t bus; bool corrupt; };
static int inject_frame(uint8_t sequence, const uint8_t data[8], void *user)
{
	const struct injection *injection = user;
	struct can_frame frame = {.id = COMM_CAN_RX_BASE + sequence, .dlc = 8};

	memcpy(frame.data, data, 8U);
	if (injection->corrupt && sequence == 2U) {
		frame.data[0] ^= 1U;
	}
	int err = can_send(devices[injection->bus], &frame, K_MSEC(100), NULL, NULL);

	k_msleep(1);
	return err;
}

static void inject_message(size_t bus, const struct comm_message *message, bool corrupt)
{
	struct injection injection = {.bus = bus, .corrupt = corrupt};

	zassert_ok(comm_can_fragment(message, token++, inject_frame, &injection));
}

static void receive_can(size_t bus, struct comm_message *message)
{
	struct comm_can_rx rx = {0};
	struct can_frame frame;

	for (size_t i = 0U; i < COMM_CAN_MAX_FRAMES; i++) {
		zassert_ok(k_msgq_get(captured[bus], &frame, K_SECONDS(2)), "no CAN%u output", bus + 1);
		zassert_equal(frame.id & COMM_CAN_ID_MASK, COMM_CAN_TX_BASE);
		zassert_equal(frame.flags, 0U);
		int err = comm_can_rx_feed(&rx, frame.id & 0xffU, frame.data, frame.dlc,
					   (uint64_t)k_uptime_get(), message);

		zassert_true(err >= 0, "invalid CAN%u output (%d)", bus + 1, err);
		if (err == 1) {
			return;
		}
	}
	zassert_unreachable("incomplete CAN output");
}

static void receive_mock(enum comm_port port, struct comm_message *message)
{
	int64_t deadline = k_uptime_get() + 2000;
	int err;

	do {
		err = comm_router_take_tx(port, message);
		if (err == 0) {
			return;
		}
		k_msleep(1);
	} while (k_uptime_get() < deadline);
	zassert_ok(err, "no mock port output");
}

static int collect_packet(uint8_t sequence, const uint8_t data[8], void *user)
{
	size_t slot = *(size_t *)user;
	struct can_frame *frame = &packets[slot][packet_counts[slot]++];

	frame->id = COMM_CAN_RX_BASE + sequence;
	frame->dlc = 8U;
	frame->flags = 0U;
	memcpy(frame->data, data, 8U);
	return 0;
}

static void prepare_packets(size_t slot, const struct comm_message *message, uint8_t tag)
{
	packet_counts[slot] = 0U;
	zassert_ok(comm_can_fragment(message, tag, collect_packet, &slot));
}

ZTEST(can_multi, test_can_start_api)
{
	zassert_equal(comm_can_port_start(COMM_PORT_ETH), -EINVAL);
	for (size_t i = 0U; i < ARRAY_SIZE(ports); i++) {
		zassert_equal(comm_can_port_start(ports[i]), -EALREADY);
	}
}

ZTEST(can_multi, test_can1_can2_boundaries_and_same_side_isolation)
{
	const uint16_t lengths[] = {0U, 1U, 1024U};
	struct comm_message received;

	for (size_t bus = 0U; bus < 2U; bus++) {
		for (size_t n = 0U; n < ARRAY_SIZE(lengths); n++) {
			struct comm_message message = make_message(lengths[n], 17U + bus);

			inject_message(bus, &message, false);
			receive_can(2U, &received); equal(&message, &received);
			receive_mock(COMM_PORT_USB, &received); equal(&message, &received);
			zassert_equal(k_msgq_num_used_get(captured[0]), 0U);
			zassert_equal(k_msgq_num_used_get(captured[1]), 0U);
			zassert_equal(comm_router_take_tx(COMM_PORT_ETH, &received), -EAGAIN);
			zassert_equal(comm_router_take_tx(COMM_PORT_RS485, &received), -EAGAIN);
		}
	}
}

ZTEST(can_multi, test_can3_fanout_boundaries)
{
	const uint16_t lengths[] = {0U, 1U, 1024U};
	struct comm_message received;

	for (size_t n = 0U; n < ARRAY_SIZE(lengths); n++) {
		struct comm_message message = make_message(lengths[n], 37U);

		inject_message(2U, &message, false);
		for (size_t bus = 0U; bus < 2U; bus++) {
			receive_can(bus, &received); equal(&message, &received);
		}
		receive_mock(COMM_PORT_ETH, &received); equal(&message, &received);
		receive_mock(COMM_PORT_RS485, &received); equal(&message, &received);
		zassert_equal(comm_router_take_tx(COMM_PORT_USB, &received), -EAGAIN);
		zassert_equal(k_msgq_num_used_get(captured[2]), 0U);
	}
}

ZTEST(can_multi, test_can_interleaved_same_id_token_independent_reassembly)
{
	struct comm_message a = make_message(17U, 13U), b = make_message(17U, 79U);
	struct comm_message first, second;

	prepare_packets(0U, &a, 0x55U); prepare_packets(1U, &b, 0x55U);
	for (size_t n = 0U; n < packet_counts[0]; n++) {
		for (size_t bus = 0U; bus < 2U; bus++) {
			zassert_ok(can_send(devices[bus], &packets[bus][n], K_MSEC(100), NULL, NULL));
		}
		k_msleep(1);
	}
	receive_can(2U, &first); receive_can(2U, &second);
	if (first.payload[0] == a.payload[0]) { equal(&a, &first); equal(&b, &second); }
	else { equal(&b, &first); equal(&a, &second); }
}

ZTEST(can_multi, test_can_tx_timeout_does_not_block_other_rx_or_tx)
{
	struct comm_message message = make_message(1U, 29U), received;
	struct comm_link_snapshot old[3], now;

	for (size_t i = 0U; i < 3U; i++) { zassert_ok(comm_link_snapshot(ports[i], &old[i])); }
	zassert_ok(comm_can_port_test_drop_completion(COMM_PORT_CAN1));
	int64_t start = k_uptime_get();

	/* CAN1 waits for its dropped completion; CAN2 TX must finish independently. */
	inject_message(2U, &message, false);
	receive_can(1U, &received); equal(&message, &received);
	/* Shared RX service must also consume CAN2 while CAN1 holds its mutex. */
	inject_message(1U, &message, false);
	receive_can(2U, &received); equal(&message, &received);
	zassert_true(k_uptime_get() - start < 90, "other CAN waited for CAN1 deadline");
	wait_ready(COMM_PORT_CAN1, false);
	wait_ready(COMM_PORT_CAN1, true);
	for (size_t i = 0U; i < 3U; i++) {
		zassert_ok(comm_link_snapshot(ports[i], &now));
		zassert_equal(now.counters[COMM_LINK_TX_TIMEOUTS] - old[i].counters[COMM_LINK_TX_TIMEOUTS],
			      i == 0U ? 1U : 0U);
	}
	k_msgq_purge(captured[0]);
	inject_message(2U, &message, false);
	receive_can(0U, &received); equal(&message, &received);
	receive_can(1U, &received); equal(&message, &received);
}

ZTEST(can_multi, test_can1_disable_keeps_can2_operating)
{
	struct comm_message message = make_message(17U, 61U), received;

	zassert_ok(comm_router_set_enabled(COMM_PORT_CAN1, false));
	wait_ready(COMM_PORT_CAN1, false);
	inject_message(2U, &message, false);
	receive_can(1U, &received); equal(&message, &received);
	zassert_equal(k_msgq_num_used_get(captured[0]), 0U);
	inject_message(1U, &message, false);
	receive_can(2U, &received); equal(&message, &received);
	zassert_ok(comm_router_set_enabled(COMM_PORT_CAN1, true));
	wait_ready(COMM_PORT_CAN1, true);
}

ZTEST(can_multi, test_can_rapid_disable_drops_partial_reassembly)
{
	struct comm_message message = make_message(17U, 11U), received;

	prepare_packets(0U, &message, token++);
	zassert_ok(can_send(devices[0], &packets[0][0], K_MSEC(100), NULL, NULL));
	zassert_ok(can_send(devices[0], &packets[0][1], K_MSEC(100), NULL, NULL));
	k_msleep(10);
	zassert_ok(comm_router_set_enabled(COMM_PORT_CAN1, false));
	zassert_ok(comm_router_set_enabled(COMM_PORT_CAN1, true));
	wait_ready(COMM_PORT_CAN1, false); wait_ready(COMM_PORT_CAN1, true);
	for (size_t i = 2U; i < packet_counts[0]; i++) {
		zassert_ok(can_send(devices[0], &packets[0][i], K_MSEC(100), NULL, NULL));
	}
	k_msleep(30);
	zassert_equal(k_msgq_num_used_get(captured[2]), 0U);
	zassert_equal(comm_router_take_tx(COMM_PORT_USB, &received), -EAGAIN);
	inject_message(0U, &message, false);
	receive_can(2U, &received); equal(&message, &received);
}

ZTEST(can_multi, test_can_crc_failure_is_port_local)
{
	struct comm_message bad = make_message(17U, 91U), good = make_message(17U, 47U), received;
	struct comm_link_snapshot old[2], now;

	for (size_t i = 0U; i < 2U; i++) { zassert_ok(comm_link_snapshot(ports[i], &old[i])); }
	inject_message(0U, &bad, true); inject_message(1U, &good, false);
	receive_can(2U, &received); equal(&good, &received);
	for (size_t i = 0U; i < 2U; i++) {
		zassert_ok(comm_link_snapshot(ports[i], &now));
		zassert_equal(now.counters[COMM_LINK_CRC_ERRORS] - old[i].counters[COMM_LINK_CRC_ERRORS],
			      i == 0U ? 1U : 0U);
	}
	inject_message(0U, &bad, false); receive_can(2U, &received); equal(&bad, &received);
}

ZTEST(can_multi, test_can_reassembly_timeout_is_port_local)
{
	struct comm_message message = make_message(17U, 33U), received;
	struct comm_link_snapshot old, now;

	zassert_ok(comm_link_snapshot(COMM_PORT_CAN1, &old));
	prepare_packets(0U, &message, token++);
	zassert_ok(can_send(devices[0], &packets[0][0], K_MSEC(100), NULL, NULL));
	inject_message(1U, &message, false); receive_can(2U, &received); equal(&message, &received);
	k_msleep(1050);
	zassert_ok(comm_link_snapshot(COMM_PORT_CAN1, &now));
	zassert_equal(now.counters[COMM_LINK_RX_TIMEOUTS], old.counters[COMM_LINK_RX_TIMEOUTS] + 1U);
	inject_message(0U, &message, false); receive_can(2U, &received); equal(&message, &received);
}

ZTEST(can_multi, test_can_rx_queue_overflow_is_port_local)
{
	struct comm_message message = make_message(17U, 83U), received;
	struct comm_link_snapshot old, now;

	zassert_ok(comm_link_snapshot(COMM_PORT_CAN1, &old));
	prepare_packets(0U, &message, token++);
	zassert_ok(comm_can_port_test_hold_rx(COMM_PORT_CAN1, true));
	for (size_t i = 0U; i < 70U; i++) {
		zassert_ok(can_send(devices[0], &packets[0][0], K_MSEC(100), NULL, NULL));
	}
	inject_message(1U, &message, false); receive_can(2U, &received); equal(&message, &received);
	zassert_ok(comm_link_snapshot(COMM_PORT_CAN1, &now));
	zassert_true(now.counters[COMM_LINK_RX_DROPPED] >= old.counters[COMM_LINK_RX_DROPPED] + 6U);
	zassert_ok(comm_can_port_test_hold_rx(COMM_PORT_CAN1, false));
	k_msleep(20);
	inject_message(0U, &message, false); receive_can(2U, &received); equal(&message, &received);
}

ZTEST(can_multi, test_can_native_filter_rejects_other_id_and_extended_frame)
{
	struct can_frame frame = {.id = 0x300U, .dlc = 8U};
	struct comm_link_snapshot old, now;

	zassert_ok(comm_link_snapshot(COMM_PORT_CAN1, &old));
	zassert_ok(can_send(devices[0], &frame, K_MSEC(100), NULL, NULL));
	frame.id = COMM_CAN_RX_BASE; frame.flags = CAN_FRAME_IDE;
	zassert_ok(can_send(devices[0], &frame, K_MSEC(100), NULL, NULL));
	k_msleep(20);
	zassert_ok(comm_link_snapshot(COMM_PORT_CAN1, &now));
	zassert_equal(now.counters[COMM_LINK_RX_FRAMES], old.counters[COMM_LINK_RX_FRAMES]);
	zassert_equal(k_msgq_num_used_get(captured[2]), 0U);
}

ZTEST(can_multi, test_can_source_order_preserved)
{
	struct comm_message a = make_message(17U, 31U), b = make_message(17U, 33U), received;

	a.id = 0x1234U; b.id = 0x1235U;
	inject_message(0U, &a, false); inject_message(0U, &b, false);
	receive_can(2U, &received); equal(&a, &received);
	receive_can(2U, &received); equal(&b, &received);
	receive_mock(COMM_PORT_USB, &received); equal(&a, &received);
	receive_mock(COMM_PORT_USB, &received); equal(&b, &received);
}

ZTEST(can_multi, test_can_invalid_dlc_does_not_affect_other_controller)
{
	struct can_frame frame = {.id = COMM_CAN_RX_BASE, .dlc = 7U};
	struct comm_message message = make_message(1U, 97U), received;
	struct comm_link_snapshot old, now;

	zassert_ok(comm_link_snapshot(COMM_PORT_CAN1, &old));
	zassert_ok(can_send(devices[0], &frame, K_MSEC(100), NULL, NULL));
	inject_message(1U, &message, false); receive_can(2U, &received); equal(&message, &received);
	zassert_ok(comm_link_snapshot(COMM_PORT_CAN1, &now));
	zassert_equal(now.counters[COMM_LINK_RX_DROPPED], old.counters[COMM_LINK_RX_DROPPED] + 1U);
}

ZTEST_SUITE(can_multi, NULL, setup, before, NULL, NULL);
