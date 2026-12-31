/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/ztest.h>
#include <router.h>
#include <router_test.h>

/* Independent expected bytes, calculated with Python binascii.crc_hqx(seed=0xffff). */
static const uint8_t golden[] = {
	0x01, 0x01, 0x12, 0x34, 0x00, 0x00, 0x01, 0x00, 0x04, 0x5b, 0x0c,
	0x00, 0x7f, 0x80, 0xff
};

static struct comm_message make_message(uint16_t id, uint16_t length)
{
	struct comm_message message = {.id = id, .length = length, .flags = 1U};

	for (size_t i = 0U; i < length; i++) {
		message.payload[i] = (uint8_t)(i ^ id);
	}
	return message;
}

static void assert_message(const struct comm_message *actual,
			   const struct comm_message *expected)
{
	zassert_equal(actual->id, expected->id);
	zassert_equal(actual->flags, expected->flags);
	zassert_equal(actual->length, expected->length);
	zassert_mem_equal(actual->payload, expected->payload, expected->length);
}

static void *router_setup(void)
{
	struct comm_router_snapshot snapshot;
	static const struct comm_message valid = {.id = COMM_FIRST_BUSINESS_ID};
	struct comm_message message = make_message(0x1234U, 1U);

	/* Parameter errors take precedence over initialization state. */
	zassert_equal(comm_router_submit(COMM_PORT_COUNT, &valid), -EINVAL);
	zassert_equal(comm_router_submit(COMM_PORT_ETH, NULL), -EINVAL);
	zassert_equal(comm_router_submit_wire(COMM_PORT_COUNT, golden, sizeof(golden)),
		      -EINVAL);
	zassert_equal(comm_router_submit_wire(COMM_PORT_ETH, NULL, sizeof(golden)), -EINVAL);
	zassert_equal(comm_router_take_tx(COMM_PORT_COUNT, &message), -EINVAL);
	zassert_equal(comm_router_take_tx(COMM_PORT_ETH, NULL), -EINVAL);
	zassert_equal(comm_router_report_tx(COMM_PORT_COUNT, 0U, 0), -EINVAL);
	zassert_equal(comm_router_report_tx(COMM_PORT_ETH, COMM_MAX_PAYLOAD + 1U, 0),
		      -EINVAL);
	zassert_equal(comm_router_report_tx(COMM_PORT_ETH, 0U, 1), -EINVAL);
	zassert_equal(comm_router_set_enabled(COMM_PORT_COUNT, true), -EINVAL);
	zassert_equal(comm_router_set_ready(COMM_PORT_COUNT, true), -EINVAL);
	zassert_equal(comm_router_get_snapshot(NULL), -EINVAL);

	/* Valid arguments still report the missing initialization. */
	zassert_equal(comm_router_submit(COMM_PORT_ETH, &valid), -EACCES);
	zassert_equal(comm_router_submit_wire(COMM_PORT_ETH, golden, sizeof(golden)), -EACCES);
	zassert_equal(comm_router_take_tx(COMM_PORT_ETH, &message), -EACCES);
	zassert_equal(comm_router_report_tx(COMM_PORT_ETH, 0U, 0), -EACCES);
	zassert_equal(comm_router_set_enabled(COMM_PORT_ETH, true), -EACCES);
	zassert_equal(comm_router_set_ready(COMM_PORT_ETH, true), -EACCES);
	zassert_equal(comm_router_get_snapshot(&snapshot), -EACCES);

	zassert_ok(comm_router_init());
	zassert_equal(comm_router_init(), -EALREADY);
	zassert_ok(comm_router_get_snapshot(&snapshot));
	zassert_equal(snapshot.ingress_pending, 0U);
	for (enum comm_port i = COMM_PORT_ETH; i < COMM_PORT_COUNT; i++) {
		zassert_true(snapshot.ports[i].enabled);
		zassert_false(snapshot.ports[i].ready);
		zassert_equal(snapshot.ports[i].stats.rx_messages, 0U);
		zassert_equal(snapshot.ports[i].stats.rx_dropped, 0U);
		zassert_equal(snapshot.ports[i].stats.validation_errors, 0U);
	}
	return NULL;
}

static void router_before(void *fixture)
{
	ARG_UNUSED(fixture);
	comm_router_test_reset(true);
}

static struct comm_router_snapshot snapshot_now(void)
{
	struct comm_router_snapshot snapshot;

	zassert_ok(comm_router_get_snapshot(&snapshot));
	return snapshot;
}

static void wait_processed(enum comm_port port, uint64_t count)
{
	int64_t deadline = k_uptime_get() + 2000;

	while (true) {
		struct comm_router_snapshot snapshot = snapshot_now();

		if (snapshot.ports[port].stats.rx_dispatched +
		    snapshot.ports[port].stats.rx_dropped >= count) {
			return;
		}
		zassert_true(k_uptime_get() < deadline, "Router did not process input");
		k_sleep(K_MSEC(1));
	}
}

ZTEST(router, test_all_six_sources_and_sixteen_paths)
{
	static const uint16_t lengths[] = {0U, 17U, 1024U};
	struct comm_message received;
	uint32_t paths = 0U;

	for (size_t n = 0U; n < ARRAY_SIZE(lengths); n++) {
		for (enum comm_port src = COMM_PORT_ETH; src < COMM_PORT_COUNT; src++) {
			comm_router_test_reset(true);
			struct comm_message sent = make_message(0x1234U, lengths[n]);

			zassert_ok(comm_router_submit(src, &sent));
			wait_processed(src, 1U);
			for (enum comm_port dst = COMM_PORT_ETH; dst < COMM_PORT_COUNT; dst++) {
				bool expected = (src < COMM_PORT_USB) != (dst < COMM_PORT_USB);
				int result = comm_router_take_tx(dst, &received);

				if (expected) {
					zassert_ok(result, "src=%d dst=%d", src, dst);
					assert_message(&received, &sent);
					zassert_ok(comm_router_report_tx(dst, received.length, 0));
					paths++;
				} else {
					zassert_equal(result, -EAGAIN, "src=%d dst=%d", src, dst);
				}
			}
		}
	}
	zassert_equal(paths, 16U * ARRAY_SIZE(lengths));
}

ZTEST(router, test_source_order_and_copy_ownership)
{
	struct comm_message sent = make_message(0x0100U, 12U);
	struct comm_message received;

	for (uint16_t n = 0U; n < COMM_QUEUE_DEPTH; n++) {
		sent.id = 0x0100U + n;
		sent.payload[0] = (uint8_t)n;
		zassert_ok(comm_router_submit(COMM_PORT_ETH, &sent));
	}
	memset(&sent, 0, sizeof(sent));
	wait_processed(COMM_PORT_ETH, COMM_QUEUE_DEPTH);
	for (enum comm_port dst = COMM_PORT_USB; dst < COMM_PORT_COUNT; dst++) {
		for (uint16_t n = 0U; n < COMM_QUEUE_DEPTH; n++) {
			zassert_ok(comm_router_take_tx(dst, &received));
			zassert_equal(received.id, 0x0100U + n);
			zassert_equal(received.payload[0], n);
		}
	}
}

ZTEST(router, test_destination_full_drops_new_without_blocking_other_port)
{
	struct comm_message message = make_message(0x1000U, 3U);
	struct comm_message received;

	for (uint16_t n = 0U; n <= COMM_QUEUE_DEPTH; n++) {
		message.id = 0x1000U + n;
		zassert_ok(comm_router_submit(COMM_PORT_ETH, &message));
		wait_processed(COMM_PORT_ETH, n + 1U);
		zassert_ok(comm_router_take_tx(COMM_PORT_CAN3, &received));
		zassert_equal(received.id, message.id);
	}
	struct comm_router_snapshot snapshot = snapshot_now();

	zassert_equal(snapshot.ports[COMM_PORT_USB].stats.tx_full, 1U);
	zassert_equal(snapshot.ports[COMM_PORT_USB].stats.tx_dropped, 1U);
	zassert_equal(snapshot.ports[COMM_PORT_CAN3].stats.tx_enqueued, 17U);
	for (uint16_t n = 0U; n < COMM_QUEUE_DEPTH; n++) {
		zassert_ok(comm_router_take_tx(COMM_PORT_USB, &received));
		zassert_equal(received.id, 0x1000U + n);
	}
	zassert_equal(comm_router_take_tx(COMM_PORT_USB, &received), -EAGAIN);
}

ZTEST(router, test_ingress_full)
{
	struct comm_message message = make_message(0x1234U, 0U);

	comm_router_test_reset(false);
	for (uint16_t i = 0U; i < COMM_QUEUE_DEPTH; i++) {
		zassert_ok(comm_router_submit(COMM_PORT_ETH, &message));
	}
	zassert_equal(comm_router_submit(COMM_PORT_ETH, &message), -ENOBUFS);
	struct comm_router_snapshot snapshot = snapshot_now();

	zassert_equal(snapshot.ingress_pending, COMM_QUEUE_DEPTH);
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.ingress_full, 1U);
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.rx_messages, 16U);
	comm_router_test_resume();
	wait_processed(COMM_PORT_ETH, 17U);
	snapshot = snapshot_now();
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.rx_dispatched, 16U);
}

ZTEST(router, test_disable_purges_tx_and_reenable_starts_empty)
{
	struct comm_message message = make_message(0x1234U, 1U);
	struct comm_message received;

	zassert_ok(comm_router_submit(COMM_PORT_ETH, &message));
	wait_processed(COMM_PORT_ETH, 1U);
	zassert_ok(comm_router_set_enabled(COMM_PORT_USB, false));
	zassert_equal(comm_router_take_tx(COMM_PORT_USB, &received), -ENETDOWN);
	zassert_equal(comm_router_submit(COMM_PORT_USB, &message), -ENETDOWN);
	zassert_ok(comm_router_set_enabled(COMM_PORT_USB, true));
	zassert_equal(comm_router_take_tx(COMM_PORT_USB, &received), -EAGAIN);
	zassert_ok(comm_router_take_tx(COMM_PORT_CAN3, &received));
	struct comm_router_snapshot snapshot = snapshot_now();

	zassert_equal(snapshot.ports[COMM_PORT_USB].stats.tx_purged, 1U);
	zassert_equal(snapshot.ports[COMM_PORT_USB].stats.tx_dropped, 1U);
}

ZTEST(router, test_disable_invalidates_pending_source_even_after_reenable)
{
	struct comm_message message = make_message(0x1234U, 1U);
	struct comm_message received;

	comm_router_test_reset(false);
	zassert_ok(comm_router_submit(COMM_PORT_ETH, &message));
	zassert_ok(comm_router_set_enabled(COMM_PORT_ETH, false));
	zassert_ok(comm_router_set_enabled(COMM_PORT_ETH, true));
	comm_router_test_resume();
	wait_processed(COMM_PORT_ETH, 1U);
	zassert_equal(comm_router_take_tx(COMM_PORT_USB, &received), -EAGAIN);
	zassert_equal(comm_router_take_tx(COMM_PORT_CAN3, &received), -EAGAIN);
	zassert_equal(snapshot_now().ports[COMM_PORT_ETH].stats.rx_dropped, 1U);
}

ZTEST(router, test_readiness_loss_purges_and_isolates_port)
{
	struct comm_message message = make_message(0x1234U, 1U);
	struct comm_message received;

	zassert_ok(comm_router_submit(COMM_PORT_ETH, &message));
	wait_processed(COMM_PORT_ETH, 1U);
	zassert_ok(comm_router_set_ready(COMM_PORT_USB, false));
	zassert_ok(comm_router_submit(COMM_PORT_ETH, &message));
	wait_processed(COMM_PORT_ETH, 2U);
	zassert_equal(comm_router_submit(COMM_PORT_USB, &message), -ENETDOWN);
	zassert_equal(comm_router_take_tx(COMM_PORT_USB, &received), -ENETDOWN);
	zassert_ok(comm_router_set_ready(COMM_PORT_USB, true));
	zassert_equal(comm_router_take_tx(COMM_PORT_USB, &received), -EAGAIN);
	zassert_ok(comm_router_take_tx(COMM_PORT_CAN3, &received));
	zassert_ok(comm_router_take_tx(COMM_PORT_CAN3, &received));
	zassert_equal(snapshot_now().ports[COMM_PORT_USB].stats.tx_enqueued, 1U);
}

ZTEST(router, test_enqueue_success_and_actual_tx_are_separate)
{
	struct comm_message message = make_message(0x1234U, 7U);
	struct comm_message received;

	zassert_ok(comm_router_submit(COMM_PORT_ETH, &message));
	wait_processed(COMM_PORT_ETH, 1U);
	struct comm_router_snapshot snapshot = snapshot_now();

	zassert_equal(snapshot.ports[COMM_PORT_USB].stats.tx_enqueued, 1U);
	zassert_equal(snapshot.ports[COMM_PORT_USB].stats.tx_messages, 0U);
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.rx_bytes, 18U);
	zassert_ok(comm_router_take_tx(COMM_PORT_USB, &received));
	zassert_ok(comm_router_report_tx(COMM_PORT_USB, received.length, -EIO));
	zassert_ok(comm_router_take_tx(COMM_PORT_CAN3, &received));
	zassert_ok(comm_router_report_tx(COMM_PORT_CAN3, received.length, 0));
	snapshot = snapshot_now();
	zassert_equal(snapshot.ports[COMM_PORT_USB].stats.tx_errors, 1U);
	zassert_equal(snapshot.ports[COMM_PORT_USB].stats.tx_dropped, 1U);
	zassert_equal(snapshot.ports[COMM_PORT_USB].stats.tx_messages, 0U);
	zassert_equal(snapshot.ports[COMM_PORT_CAN3].stats.tx_messages, 1U);
	zassert_equal(snapshot.ports[COMM_PORT_CAN3].stats.tx_bytes, 18U);
}

ZTEST(router, test_malformed_wire_is_counted_without_fanout)
{
	uint8_t wire[sizeof(golden)];
	struct comm_message received;

	memcpy(wire, golden, sizeof(wire));
	wire[9] ^= 1U;
	zassert_equal(comm_router_submit_wire(COMM_PORT_ETH, wire, sizeof(wire)), -EBADMSG);
	struct comm_router_snapshot snapshot = snapshot_now();

	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.validation_errors, 1U);
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.rx_dropped, 1U);
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.rx_messages, 0U);
	zassert_equal(comm_router_take_tx(COMM_PORT_USB, &received), -EAGAIN);
	zassert_ok(comm_router_submit_wire(COMM_PORT_ETH, golden, sizeof(golden)));
	wait_processed(COMM_PORT_ETH, 2U);
	zassert_ok(comm_router_take_tx(COMM_PORT_USB, &received));
	zassert_equal(received.id, 0x1234U);
}

ZTEST(router, test_reserved_ids_are_not_forwarded_or_counted_as_business)
{
	struct comm_message message = make_message(1U, 9U);
	struct comm_message received;

	for (enum comm_port src = COMM_PORT_ETH; src < COMM_PORT_COUNT; src++) {
		zassert_equal(comm_router_submit(src, &message), -ENOTSUP);
		message.id = 0xffU;
		zassert_equal(comm_router_submit(src, &message), -ENOTSUP);
		message.id = 1U;
	}
	struct comm_router_snapshot snapshot = snapshot_now();

	for (enum comm_port p = COMM_PORT_ETH; p < COMM_PORT_COUNT; p++) {
		zassert_equal(snapshot.ports[p].stats.rx_messages, 0U);
		zassert_equal(snapshot.ports[p].stats.unsupported, 2U);
		zassert_equal(comm_router_take_tx(p, &received), -EAGAIN);
	}
}

static void assert_null_submissions(void)
{
	struct comm_router_snapshot snapshot;
	const struct comm_port_stats *stats = &snapshot.ports[COMM_PORT_ETH].stats;

	zassert_equal(comm_router_submit(COMM_PORT_ETH, NULL), -EINVAL);
	zassert_equal(comm_router_submit_wire(COMM_PORT_ETH, NULL, 0U), -EINVAL);
	zassert_equal(comm_router_submit_wire(COMM_PORT_ETH, NULL, sizeof(golden)), -EINVAL);
	zassert_ok(comm_router_get_snapshot(&snapshot));
	zassert_equal(snapshot.ingress_pending, 0U);
	zassert_equal(stats->rx_messages, 0U);
	zassert_equal(stats->rx_dropped, 0U);
	zassert_equal(stats->validation_errors, 0U);
}

ZTEST(router, test_null_submissions_ignore_port_state_and_do_not_count)
{
	assert_null_submissions();
	zassert_ok(comm_router_set_ready(COMM_PORT_ETH, false));
	assert_null_submissions();
	zassert_ok(comm_router_set_ready(COMM_PORT_ETH, true));
	zassert_ok(comm_router_set_enabled(COMM_PORT_ETH, false));
	assert_null_submissions();
}

ZTEST(router, test_short_wire_is_counted_only_on_available_source)
{
	struct comm_router_snapshot snapshot;

	zassert_ok(comm_router_set_ready(COMM_PORT_ETH, false));
	zassert_equal(comm_router_submit_wire(COMM_PORT_ETH, golden, 1U), -ENETDOWN);
	zassert_ok(comm_router_get_snapshot(&snapshot));
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.validation_errors, 0U);
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.rx_dropped, 0U);
	zassert_ok(comm_router_set_ready(COMM_PORT_ETH, true));
	zassert_equal(comm_router_submit_wire(COMM_PORT_ETH, golden, 1U), -EMSGSIZE);
	zassert_ok(comm_router_get_snapshot(&snapshot));
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.validation_errors, 1U);
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.rx_dropped, 1U);
	zassert_equal(snapshot.ingress_pending, 0U);
}

ZTEST(router, test_invalid_message_is_counted_only_on_available_source)
{
	struct comm_router_snapshot snapshot;
	struct comm_message message = make_message(0x1234U, 1U);

	message.length = COMM_MAX_PAYLOAD + 1U;
	zassert_ok(comm_router_set_ready(COMM_PORT_ETH, false));
	zassert_equal(comm_router_submit(COMM_PORT_ETH, &message), -ENETDOWN);
	zassert_ok(comm_router_get_snapshot(&snapshot));
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.validation_errors, 0U);
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.rx_dropped, 0U);
	zassert_ok(comm_router_set_ready(COMM_PORT_ETH, true));
	zassert_equal(comm_router_submit(COMM_PORT_ETH, &message), -EMSGSIZE);
	zassert_ok(comm_router_get_snapshot(&snapshot));
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.validation_errors, 1U);
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.rx_dropped, 1U);
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.rx_messages, 0U);
	zassert_equal(snapshot.ingress_pending, 0U);
}

ZTEST(router, test_public_argument_validation)
{
	struct comm_message message = make_message(0x1234U, 1U);
	enum comm_port port;

	zassert_equal(comm_router_submit((enum comm_port)-1, &message), -EINVAL);
	zassert_equal(comm_router_submit(COMM_PORT_COUNT, &message), -EINVAL);
	zassert_equal(comm_router_take_tx(COMM_PORT_ETH, NULL), -EINVAL);
	zassert_equal(comm_router_set_ready(COMM_PORT_COUNT, true), -EINVAL);
	zassert_equal(comm_router_set_enabled(COMM_PORT_COUNT, true), -EINVAL);
	zassert_equal(comm_router_get_snapshot(NULL), -EINVAL);
	zassert_equal(comm_router_report_tx(COMM_PORT_ETH, 1025U, 0), -EINVAL);
	zassert_equal(comm_router_report_tx(COMM_PORT_ETH, 1U, 1), -EINVAL);
	zassert_ok(comm_port_parse("can3", &port));
	zassert_equal(port, COMM_PORT_CAN3);
	zassert_equal(comm_port_parse("CAN3", &port), -EINVAL);
	zassert_equal(comm_port_parse(NULL, &port), -EINVAL);
	zassert_equal(comm_port_parse("eth", NULL), -EINVAL);
	zassert_equal(strcmp(comm_port_name(COMM_PORT_COUNT), "invalid"), 0);
}

ZTEST_SUITE(router, NULL, router_setup, router_before, NULL, NULL);

