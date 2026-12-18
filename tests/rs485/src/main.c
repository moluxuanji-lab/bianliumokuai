/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/ztest.h>
#include <comm/links.h>
#include <comm/rs485_backend.h>
#include <comm/rs485_link.h>
#include <comm/rs485_transport.h>

struct rs485_test_adu {
	uint8_t bytes[COMM_RS485_MAX_ADU];
	uint16_t length;
	int64_t sent_ms;
	int64_t previous_tc_ms;
};
extern struct k_msgq rs485_test_captured;
extern atomic_t rs485_test_hold, rs485_test_busy, rs485_test_error;
extern atomic_t rs485_test_enabled, rs485_test_de, rs485_test_tc_count, rs485_test_cancels;
void rs485_test_backend_reset(void);
bool rs485_test_complete(int result);
void comm_router_test_reset(bool run);
static struct comm_message message, received;
static uint8_t wire[COMM_RS485_MAX_ADU];
static uint8_t rx_token;

static struct comm_router_snapshot snapshot(void)
{
	struct comm_router_snapshot s;

	zassert_ok(comm_router_get_snapshot(&s));
	return s;
}

static struct comm_rs485_status status(void)
{
	struct comm_rs485_status s;

	comm_rs485_get_status(&s);
	return s;
}

static void wait_ready(bool ready)
{
	int64_t deadline = k_uptime_get() + 3000;

	do {
		if (snapshot().ports[COMM_PORT_RS485].ready == ready) {
			return;
		}
		k_msleep(1);
	} while (k_uptime_get() < deadline);
	zassert_unreachable("RS485 ready did not become %d", ready);
}

static void wait_tx(uint64_t success, uint64_t error)
{
	int64_t deadline = k_uptime_get() + 3000;

	do {
		struct comm_router_snapshot s = snapshot();
		const struct comm_port_stats *stats = &s.ports[COMM_PORT_RS485].stats;

		if (stats->tx_messages == success && stats->tx_errors == error) {
			return;
		}
		k_msleep(1);
	} while (k_uptime_get() < deadline);
	zassert_unreachable("RS485 TX counters did not reach success=%llu error=%llu",
		(unsigned long long)success, (unsigned long long)error);
}

static void equal(const struct comm_message *actual, const struct comm_message *expected)
{
	zassert_equal(actual->id, expected->id);
	zassert_equal(actual->flags, expected->flags);
	zassert_equal(actual->length, expected->length);
	zassert_mem_equal(actual->payload, expected->payload, expected->length);
}

static void prepare(uint16_t length)
{
	memset(&message, 0, sizeof(message));
	message.id = 0x2345U;
	message.flags = 1U;
	message.length = length;
	for (size_t i = 0U; i < length; i++) {
		message.payload[i] = (uint8_t)(i * 13U + 17U);
	}
}

static size_t encode(uint8_t token, uint8_t sequence, uint8_t destination)
{
	size_t length;

	zassert_ok(comm_rs485_encode_fragment(&message, destination, token, sequence,
		wire, sizeof(wire), &length));
	return length;
}

static void inject_message(void)
{
	uint8_t token = rx_token++;
	uint8_t count = comm_rs485_fragment_count(message.length);

	for (uint8_t i = 0U; i < count; i++) {
		size_t length = encode(token, i, CONFIG_COMM_RS485_BOARD_ADDR);

		zassert_ok(comm_rs485_link_rx_adu(wire, length));
		/* Model separately delimited ADUs without overflowing the four-slot queue. */
		k_msleep(2);
	}
}

static void take_mock(enum comm_port port, struct comm_message *result)
{
	int64_t deadline = k_uptime_get() + 1000;
	int err;

	do {
		err = comm_router_take_tx(port, result);
		if (err == 0) {
			return;
		}
		k_msleep(1);
	} while (k_uptime_get() < deadline);
	zassert_ok(err, "mock destination %d has no message", port);
}

static struct rs485_test_adu take_adu(void)
{
	struct rs485_test_adu adu;

	zassert_ok(k_msgq_get(&rs485_test_captured, &adu, K_SECONDS(2)), "no RS485 output");
	return adu;
}

static void take_wire_message(struct comm_message *result)
{
	struct comm_rs485_rx parser = {0};
	const struct comm_message *complete = NULL;

	for (unsigned int i = 0U; i < 5U; i++) {
		struct rs485_test_adu adu = take_adu();
		int err = comm_rs485_rx_feed(&parser, adu.bytes, adu.length,
			CONFIG_COMM_RS485_PEER_ADDR, adu.sent_ms, &complete);

		zassert_true(err >= 0, "invalid emitted ADU (%d)", err);
		if (err == 1) {
			*result = *complete;
			return;
		}
	}
	zassert_unreachable("RS485 output incomplete after five ADUs");
}

static void *setup(void)
{
	zassert_ok(comm_router_init());
	zassert_ok(comm_rs485_link_start());
	wait_ready(true);
	return NULL;
}

static void before(void *fixture)
{
	ARG_UNUSED(fixture);
	/* Reset the mock first so a prior cancelled TC cannot leak into the next test. */
	rs485_test_backend_reset();
	comm_rs485_test_reset();
	comm_router_test_reset(true);
	zassert_ok(comm_router_set_ready(COMM_PORT_RS485, false));
	wait_ready(true);
	prepare(1024U);
}

ZTEST(rs485_adapter, test_rs485_default_readiness_and_start_contract)
{
	zassert_true(status().started);
	zassert_true(status().ready);
	zassert_false(status().quarantined);
	zassert_false(atomic_get(&rs485_test_de));
	zassert_equal(comm_rs485_link_start(), -EALREADY);
}

ZTEST(rs485_adapter, test_rs485_rx_boundaries_fanout_and_same_side_isolation)
{
	const uint16_t lengths[] = {0U, 1U, 1024U};

	for (size_t i = 0U; i < ARRAY_SIZE(lengths); i++) {
		prepare(lengths[i]);
		inject_message();
		take_mock(COMM_PORT_USB, &received); equal(&received, &message);
		take_mock(COMM_PORT_CAN3, &received); equal(&received, &message);
		zassert_equal(comm_router_take_tx(COMM_PORT_ETH, &received), -EAGAIN);
		zassert_equal(comm_router_take_tx(COMM_PORT_CAN1, &received), -EAGAIN);
		zassert_equal(comm_router_take_tx(COMM_PORT_CAN2, &received), -EAGAIN);
		zassert_equal(k_msgq_num_used_get(&rs485_test_captured), 0U);
	}
}

ZTEST(rs485_adapter, test_rs485_tx_boundaries_and_five_adus_reconstruct_payload)
{
	const uint16_t lengths[] = {0U, 1U, 1024U};
	const enum comm_port others[] = {COMM_PORT_ETH, COMM_PORT_CAN1, COMM_PORT_CAN2};
	unsigned int completed_adus = 0U;

	for (size_t n = 0U; n < ARRAY_SIZE(lengths); n++) {
		prepare(lengths[n]);
		zassert_ok(comm_router_submit(COMM_PORT_CAN3, &message));
		take_wire_message(&received); equal(&received, &message);
		wait_tx(n + 1U, 0U);
		completed_adus += comm_rs485_fragment_count(message.length);
		zassert_equal(atomic_get(&rs485_test_tc_count), completed_adus);
		zassert_equal(snapshot().ports[COMM_PORT_RS485].stats.tx_enqueued, n + 1U);
		for (size_t i = 0U; i < ARRAY_SIZE(others); i++) {
			take_mock(others[i], &received); equal(&received, &message);
		}
		zassert_equal(comm_router_take_tx(COMM_PORT_USB, &received), -EAGAIN);
	}
}

ZTEST(rs485_adapter, test_rs485_success_waits_for_tc_of_every_adu)
{
	prepare(241U);
	atomic_set(&rs485_test_hold, 1);
	zassert_ok(comm_router_submit(COMM_PORT_CAN3, &message));
	struct rs485_test_adu first = take_adu();

	zassert_true(atomic_get(&rs485_test_de));
	zassert_true(status().tx_active);
	zassert_equal(snapshot().ports[COMM_PORT_RS485].stats.tx_messages, 0U);
	zassert_equal(snapshot().ports[COMM_PORT_RS485].stats.tx_enqueued, 1U);
	zassert_true(rs485_test_complete(0));
	struct rs485_test_adu second = take_adu();

	zassert_true(second.sent_ms - second.previous_tc_ms >= 3, "missing mock t3.5 guard");
	zassert_equal(first.length, 256U);
	zassert_equal(second.length, 17U);
	zassert_equal(snapshot().ports[COMM_PORT_RS485].stats.tx_messages, 0U);
	zassert_true(rs485_test_complete(0));
	wait_tx(1U, 0U);
	zassert_false(atomic_get(&rs485_test_de));
}

ZTEST(rs485_adapter, test_rs485_source_order_preserved)
{
	prepare(17U);
	message.id = 0x2345U;
	zassert_ok(comm_router_submit(COMM_PORT_CAN3, &message));
	message.id = 0x2346U;
	zassert_ok(comm_router_submit(COMM_PORT_CAN3, &message));
	take_wire_message(&received);
	zassert_equal(received.id, 0x2345U);
	take_wire_message(&received);
	zassert_equal(received.id, 0x2346U);
	wait_tx(2U, 0U);
}

ZTEST(rs485_adapter, test_rs485_rx_queue_overflow_recovery_and_other_ports)
{
	struct comm_link_snapshot old, now;

	prepare(1U);
	size_t length = encode(rx_token++, 0U, CONFIG_COMM_RS485_BOARD_ADDR);

	zassert_ok(comm_link_snapshot(COMM_PORT_RS485, &old));
	for (unsigned int i = 0U; i < 4U; i++) {
		zassert_ok(comm_rs485_link_rx_adu(wire, length));
	}
	zassert_equal(comm_rs485_link_rx_adu(wire, length), -ENOSPC);
	k_msleep(20);
	zassert_ok(comm_link_snapshot(COMM_PORT_RS485, &now));
	zassert_true(now.counters[COMM_LINK_RX_DROPPED] > old.counters[COMM_LINK_RX_DROPPED]);
	zassert_equal(comm_router_take_tx(COMM_PORT_USB, &received), -EAGAIN);
	zassert_ok(comm_router_submit(COMM_PORT_ETH, &message));
	take_mock(COMM_PORT_USB, &received); equal(&received, &message);
	take_mock(COMM_PORT_CAN3, &received); equal(&received, &message);
	inject_message();
	take_mock(COMM_PORT_USB, &received); equal(&received, &message);
	take_mock(COMM_PORT_CAN3, &received); equal(&received, &message);
	zassert_false(status().quarantined);
}

ZTEST(rs485_adapter, test_rs485_crc_foreign_and_partial_timeout_recovery)
{
	struct comm_link_snapshot old, now;

	zassert_ok(comm_link_snapshot(COMM_PORT_RS485, &old));
	prepare(1U);
	size_t length = encode(rx_token++, 0U, CONFIG_COMM_RS485_BOARD_ADDR);

	wire[length - 1U] ^= 1U;
	zassert_ok(comm_rs485_link_rx_adu(wire, length));
	k_msleep(5);
	length = encode(rx_token++, 0U, CONFIG_COMM_RS485_PEER_ADDR);
	zassert_ok(comm_rs485_link_rx_adu(wire, length));
	wire[0] = CONFIG_COMM_RS485_BOARD_ADDR; wire[1] = 3U;
	zassert_ok(comm_rs485_link_rx_adu(wire, length));
	k_msleep(5);
	prepare(241U);
	length = encode(rx_token++, 0U, CONFIG_COMM_RS485_BOARD_ADDR);
	zassert_ok(comm_rs485_link_rx_adu(wire, length));
	k_msleep(2050);
	zassert_equal(comm_router_take_tx(COMM_PORT_USB, &received), -EAGAIN);
	zassert_ok(comm_link_snapshot(COMM_PORT_RS485, &now));
	zassert_equal(now.counters[COMM_LINK_CRC_ERRORS], old.counters[COMM_LINK_CRC_ERRORS] + 1U);
	zassert_true(now.counters[COMM_LINK_FILTERED] >= old.counters[COMM_LINK_FILTERED] + 2U);
	zassert_equal(now.counters[COMM_LINK_RX_TIMEOUTS], old.counters[COMM_LINK_RX_TIMEOUTS] + 1U);
	inject_message();
	take_mock(COMM_PORT_USB, &received); equal(&received, &message);
}

ZTEST(rs485_adapter, test_rs485_fast_disable_drops_old_partial_generation)
{
	prepare(241U);
	uint8_t old_token = rx_token++;
	size_t length = encode(old_token, 0U, CONFIG_COMM_RS485_BOARD_ADDR);

	zassert_ok(comm_rs485_link_rx_adu(wire, length));
	k_msleep(5);
	zassert_ok(comm_router_set_enabled(COMM_PORT_RS485, false));
	zassert_ok(comm_router_set_enabled(COMM_PORT_RS485, true));
	wait_ready(false);
	zassert_equal(comm_rs485_link_rx_adu(wire, length), -ENETDOWN);
	wait_ready(true);
	length = encode(old_token, 1U, CONFIG_COMM_RS485_BOARD_ADDR);
	zassert_ok(comm_rs485_link_rx_adu(wire, length));
	k_msleep(10);
	zassert_equal(comm_router_take_tx(COMM_PORT_USB, &received), -EAGAIN);
	inject_message();
	take_mock(COMM_PORT_USB, &received); equal(&received, &message);
}

ZTEST(rs485_adapter, test_rs485_disable_cancels_active_tx_and_rearms)
{
	atomic_val_t previous_cancels = atomic_get(&rs485_test_cancels);

	atomic_set(&rs485_test_hold, 1);
	zassert_ok(comm_router_submit(COMM_PORT_CAN3, &message));
	(void)take_adu();
	zassert_true(atomic_get(&rs485_test_de));
	zassert_ok(comm_router_set_enabled(COMM_PORT_RS485, false));
	zassert_ok(comm_router_set_enabled(COMM_PORT_RS485, true));
	wait_ready(false);
	zassert_false(atomic_get(&rs485_test_de));
	wait_tx(0U, 1U);
	wait_ready(true);
	zassert_false(status().quarantined);
	zassert_true(atomic_get(&rs485_test_cancels) > previous_cancels);
	zassert_equal(k_msgq_num_used_get(&rs485_test_captured), 0U, "old TX fragments continued");
	take_mock(COMM_PORT_CAN1, &received); equal(&received, &message);
	atomic_clear(&rs485_test_hold);
	prepare(1U);
	zassert_ok(comm_router_submit(COMM_PORT_CAN3, &message));
	take_wire_message(&received); equal(&received, &message);
	wait_tx(1U, 1U);
}

ZTEST(rs485_adapter, test_rs485_tx_timeout_quarantines_only_rs485)
{
	struct comm_link_snapshot old, now;

	prepare(1U);
	zassert_ok(comm_link_snapshot(COMM_PORT_RS485, &old));
	atomic_set(&rs485_test_hold, 1);
	zassert_ok(comm_router_submit(COMM_PORT_CAN3, &message));
	(void)take_adu();
	wait_tx(0U, 1U);
	wait_ready(false);
	zassert_true(status().quarantined);
	zassert_false(atomic_get(&rs485_test_de));
	zassert_ok(comm_link_snapshot(COMM_PORT_RS485, &now));
	zassert_equal(now.counters[COMM_LINK_TX_TIMEOUTS], old.counters[COMM_LINK_TX_TIMEOUTS] + 1U);
	take_mock(COMM_PORT_CAN1, &received); equal(&received, &message);
	zassert_ok(comm_router_submit(COMM_PORT_ETH, &message));
	take_mock(COMM_PORT_USB, &received); equal(&received, &message);
	take_mock(COMM_PORT_CAN3, &received); equal(&received, &message);
	zassert_equal(comm_router_take_tx(COMM_PORT_RS485, &received), -ENETDOWN);
}

ZTEST(rs485_adapter, test_rs485_busy_bus_deadline_does_not_quarantine)
{
	prepare(1U);
	atomic_set(&rs485_test_busy, 1);
	zassert_ok(comm_router_submit(COMM_PORT_CAN3, &message));
	wait_tx(0U, 1U);
	zassert_false(status().quarantined);
	zassert_true(status().ready);
	zassert_false(atomic_get(&rs485_test_de));
	zassert_equal(k_msgq_num_used_get(&rs485_test_captured), 0U);
	take_mock(COMM_PORT_CAN1, &received); equal(&received, &message);
	atomic_clear(&rs485_test_busy);
	zassert_ok(comm_router_submit(COMM_PORT_CAN3, &message));
	take_wire_message(&received); equal(&received, &message);
	wait_tx(1U, 1U);
}

ZTEST(rs485_adapter, test_rs485_rx_driver_error_drops_partial_and_recovers)
{
	struct comm_link_snapshot old, now;

	prepare(241U);
	uint8_t token = rx_token++;
	size_t length = encode(token, 0U, CONFIG_COMM_RS485_BOARD_ADDR);

	zassert_ok(comm_rs485_link_rx_adu(wire, length));
	k_msleep(5);
	zassert_ok(comm_link_snapshot(COMM_PORT_RS485, &old));
	comm_rs485_link_rx_error(-EIO);
	length = encode(token, 1U, CONFIG_COMM_RS485_BOARD_ADDR);
	zassert_ok(comm_rs485_link_rx_adu(wire, length));
	k_msleep(10);
	zassert_equal(comm_router_take_tx(COMM_PORT_USB, &received), -EAGAIN);
	zassert_ok(comm_link_snapshot(COMM_PORT_RS485, &now));
	zassert_equal(now.counters[COMM_LINK_DRIVER_ERRORS], old.counters[COMM_LINK_DRIVER_ERRORS] + 1U);
	inject_message();
	take_mock(COMM_PORT_USB, &received); equal(&received, &message);
	zassert_true(status().ready);
}

ZTEST(rs485_adapter, test_rs485_send_error_isolates_other_destinations)
{
	atomic_set(&rs485_test_error, -EIO);
	zassert_ok(comm_router_submit(COMM_PORT_CAN3, &message));
	wait_tx(0U, 1U);
	wait_ready(false);
	zassert_true(status().quarantined);
	zassert_false(atomic_get(&rs485_test_de));
	zassert_equal(k_msgq_num_used_get(&rs485_test_captured), 0U);
	take_mock(COMM_PORT_CAN1, &received); equal(&received, &message);
	take_mock(COMM_PORT_CAN2, &received); equal(&received, &message);
	atomic_clear(&rs485_test_error);
	k_msleep(300);
	zassert_true(status().quarantined);
	zassert_false(status().ready);
}

ZTEST(rs485_adapter, test_rs485_negative_tc_quarantines_only_rs485)
{
	struct comm_link_snapshot old, now;

	prepare(1U);
	zassert_ok(comm_link_snapshot(COMM_PORT_RS485, &old));
	atomic_set(&rs485_test_hold, 1);
	zassert_ok(comm_router_submit(COMM_PORT_CAN3, &message));
	(void)take_adu();
	zassert_true(rs485_test_complete(-EIO));
	wait_tx(0U, 1U);
	wait_ready(false);
	zassert_true(status().quarantined);
	zassert_false(atomic_get(&rs485_test_de));
	zassert_ok(comm_link_snapshot(COMM_PORT_RS485, &now));
	zassert_equal(now.counters[COMM_LINK_DRIVER_ERRORS], old.counters[COMM_LINK_DRIVER_ERRORS] + 1U);
	take_mock(COMM_PORT_CAN1, &received); equal(&received, &message);
	zassert_ok(comm_router_submit(COMM_PORT_ETH, &message));
	take_mock(COMM_PORT_USB, &received); equal(&received, &message);
	take_mock(COMM_PORT_CAN3, &received); equal(&received, &message);
}

ZTEST(rs485_adapter, test_rs485_idle_backend_fault_latches_without_tx)
{
	struct comm_link_snapshot old, now;

	prepare(1U);
	zassert_false(status().tx_active);
	zassert_ok(comm_link_snapshot(COMM_PORT_RS485, &old));
	comm_rs485_link_fault();
	wait_ready(false);
	zassert_true(status().quarantined);
	zassert_false(atomic_get(&rs485_test_de));
	zassert_ok(comm_link_snapshot(COMM_PORT_RS485, &now));
	zassert_equal(now.counters[COMM_LINK_DRIVER_ERRORS], old.counters[COMM_LINK_DRIVER_ERRORS] + 1U);
	zassert_ok(comm_router_submit(COMM_PORT_CAN3, &message));
	take_mock(COMM_PORT_CAN1, &received); equal(&received, &message);
	take_mock(COMM_PORT_CAN2, &received); equal(&received, &message);
	zassert_equal(snapshot().ports[COMM_PORT_RS485].stats.tx_enqueued, 0U);
	zassert_equal(snapshot().ports[COMM_PORT_RS485].stats.tx_errors, 0U);
	zassert_equal(k_msgq_num_used_get(&rs485_test_captured), 0U);
}

ZTEST(rs485_adapter, test_rs485_partial_rx_defers_outgoing_train)
{
	prepare(241U);
	struct comm_message incoming = message;
	uint8_t token = rx_token++;
	size_t length = encode(token, 0U, CONFIG_COMM_RS485_BOARD_ADDR);

	zassert_ok(comm_rs485_link_rx_adu(wire, length));
	k_msleep(10);
	prepare(17U);
	message.id = 0x3456U;
	zassert_ok(comm_router_submit(COMM_PORT_CAN3, &message));
	k_msleep(20);
	zassert_equal(k_msgq_num_used_get(&rs485_test_captured), 0U,
		"started outgoing ADU while incoming message was partial");
	zassert_equal(snapshot().ports[COMM_PORT_RS485].stats.tx_enqueued, 1U);
	zassert_equal(snapshot().ports[COMM_PORT_RS485].stats.tx_messages, 0U);
	take_mock(COMM_PORT_CAN1, &received); equal(&received, &message);
	zassert_ok(comm_rs485_encode_fragment(&incoming, CONFIG_COMM_RS485_BOARD_ADDR,
		token, 1U, wire, sizeof(wire), &length));
	zassert_ok(comm_rs485_link_rx_adu(wire, length));
	take_mock(COMM_PORT_USB, &received); equal(&received, &incoming);
	take_mock(COMM_PORT_CAN3, &received); equal(&received, &incoming);
	take_wire_message(&received); equal(&received, &message);
	wait_tx(1U, 0U);
}

ZTEST_SUITE(rs485_adapter, NULL, setup, before, NULL, NULL);
