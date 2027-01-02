/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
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
	zassert_equal(comm_router_submit_at_generation(COMM_PORT_COUNT, &valid, 0U), -EINVAL);
	zassert_equal(comm_router_submit_at_generation(COMM_PORT_ETH, NULL, 0U), -EINVAL);
	zassert_equal(comm_router_submit_wire(COMM_PORT_COUNT, golden, sizeof(golden)),
		      -EINVAL);
	zassert_equal(comm_router_submit_wire(COMM_PORT_ETH, NULL, sizeof(golden)), -EINVAL);
	zassert_equal(comm_router_submit_wire_at_generation(COMM_PORT_COUNT, golden,
							    sizeof(golden), 0U), -EINVAL);
	zassert_equal(comm_router_submit_wire_at_generation(COMM_PORT_ETH, NULL,
							    sizeof(golden), 0U), -EINVAL);
	zassert_equal(comm_router_take_tx(COMM_PORT_COUNT, &message), -EINVAL);
	zassert_equal(comm_router_take_tx(COMM_PORT_ETH, NULL), -EINVAL);
	zassert_equal(comm_router_take_tx_tagged(COMM_PORT_COUNT, &message, NULL), -EINVAL);
	zassert_equal(comm_router_take_tx_tagged(COMM_PORT_ETH, NULL, NULL), -EINVAL);
	zassert_equal(comm_router_report_tx(COMM_PORT_COUNT, 0U, 0), -EINVAL);
	zassert_equal(comm_router_report_tx(COMM_PORT_ETH, COMM_MAX_PAYLOAD + 1U, 0),
		      -EINVAL);
	zassert_equal(comm_router_report_tx(COMM_PORT_ETH, 0U, 1), -EINVAL);
	zassert_equal(comm_router_set_enabled(COMM_PORT_COUNT, true), -EINVAL);
	zassert_equal(comm_router_set_ready(COMM_PORT_COUNT, true), -EINVAL);
	zassert_equal(comm_router_get_snapshot(NULL), -EINVAL);

	/* Valid arguments still report the missing initialization. */
	zassert_equal(comm_router_submit(COMM_PORT_ETH, &valid), -EACCES);
	zassert_equal(comm_router_submit_at_generation(COMM_PORT_ETH, &valid, 0U), -EACCES);
	zassert_equal(comm_router_submit_wire(COMM_PORT_ETH, golden, sizeof(golden)), -EACCES);
	zassert_equal(comm_router_submit_wire_at_generation(COMM_PORT_ETH, golden,
							    sizeof(golden), 0U), -EACCES);
	zassert_equal(comm_router_take_tx(COMM_PORT_ETH, &message), -EACCES);
	zassert_equal(comm_router_take_tx_tagged(COMM_PORT_ETH, &message, NULL), -EACCES);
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
		/* zassert_* does not return on failure, so leave the loop explicitly. */
		if (k_uptime_get() >= deadline) {
			zassert_true(false, "Router did not process input within 2000 ms");
			return;
		}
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

ZTEST(router, test_source_readiness_loss_invalidates_pending_even_after_recovery)
{
	struct comm_message message = make_message(0x1234U, 1U);
	struct comm_message received;
	struct comm_router_snapshot snapshot;

	comm_router_test_reset(false);
	zassert_ok(comm_router_submit(COMM_PORT_ETH, &message));
	zassert_ok(comm_router_set_ready(COMM_PORT_ETH, false));
	zassert_ok(comm_router_set_ready(COMM_PORT_ETH, true));
	comm_router_test_resume();
	wait_processed(COMM_PORT_ETH, 1U);
	zassert_equal(comm_router_take_tx(COMM_PORT_USB, &received), -EAGAIN);
	zassert_equal(comm_router_take_tx(COMM_PORT_CAN3, &received), -EAGAIN);
	snapshot = snapshot_now();
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.rx_messages, 1U);
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.rx_dispatched, 0U);
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.rx_dropped, 1U);
	zassert_equal(snapshot.ports[COMM_PORT_USB].stats.tx_enqueued, 0U);
	zassert_equal(snapshot.ports[COMM_PORT_CAN3].stats.tx_enqueued, 0U);
	zassert_equal(snapshot.ingress_pending, 0U);
}

ZTEST(router, test_submit_wire_on_unavailable_port_is_not_counted)
{
	struct comm_router_snapshot snapshot;
	struct comm_message received;

	zassert_ok(comm_router_set_ready(COMM_PORT_ETH, false));
	zassert_equal(comm_router_submit_wire(COMM_PORT_ETH, golden, sizeof(golden)), -ENETDOWN);
	zassert_equal(comm_router_submit_wire(COMM_PORT_ETH, golden, 1U), -ENETDOWN);
	snapshot = snapshot_now();

	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.rx_messages, 0U);
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.rx_bytes, 0U);
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.rx_dropped, 0U);
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.validation_errors, 0U);
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.unsupported, 0U);
	zassert_equal(snapshot.ports[COMM_PORT_USB].stats.tx_enqueued, 0U);
	zassert_equal(snapshot.ports[COMM_PORT_CAN3].stats.tx_enqueued, 0U);
	zassert_equal(snapshot.ingress_pending, 0U);

	zassert_ok(comm_router_set_ready(COMM_PORT_ETH, true));
	zassert_ok(comm_router_submit_wire(COMM_PORT_ETH, golden, sizeof(golden)));
	wait_processed(COMM_PORT_ETH, 1U);
	snapshot = snapshot_now();
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.rx_messages, 1U);
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.rx_bytes, sizeof(golden));
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.rx_dispatched, 1U);
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.rx_dropped, 0U);
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.validation_errors, 0U);
	zassert_equal(snapshot.ports[COMM_PORT_USB].stats.tx_enqueued, 1U);
	zassert_equal(snapshot.ports[COMM_PORT_CAN3].stats.tx_enqueued, 1U);
	zassert_ok(comm_router_take_tx(COMM_PORT_USB, &received));
	zassert_equal(received.id, 0x1234U);
	zassert_equal(received.length, 4U);
	zassert_ok(comm_router_take_tx(COMM_PORT_CAN3, &received));
	zassert_equal(received.id, 0x1234U);
	zassert_equal(received.length, 4U);
}

ZTEST(router, test_dispatch_is_counted_even_without_available_destination)
{
	struct comm_message message = make_message(0x1234U, 1U);
	struct comm_router_snapshot snapshot;

	zassert_ok(comm_router_set_ready(COMM_PORT_USB, false));
	zassert_ok(comm_router_set_ready(COMM_PORT_CAN3, false));
	zassert_ok(comm_router_submit(COMM_PORT_ETH, &message));
	wait_processed(COMM_PORT_ETH, 1U);
	snapshot = snapshot_now();

	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.rx_dispatched, 1U);
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.rx_dropped, 0U);
	zassert_equal(snapshot.ports[COMM_PORT_USB].stats.tx_enqueued, 0U);
	zassert_equal(snapshot.ports[COMM_PORT_USB].stats.tx_dropped, 0U);
	zassert_equal(snapshot.ports[COMM_PORT_CAN3].stats.tx_enqueued, 0U);
	zassert_equal(snapshot.ports[COMM_PORT_CAN3].stats.tx_dropped, 0U);
	zassert_equal(snapshot.ingress_pending, 0U);
}

/* Two source threads alternate while the router is paused, so both messages
 * from each source remain queued together before dispatch starts. The consumer
 * then drains USB after dispatch and CAN3 afterwards, checking both copies.
 * Workers only record failures; the test thread cancels and joins every worker
 * before asserting so a failed case cannot leave tasks behind.
 */
#define INTERLEAVED_PER_SOURCE 2U
#define INTERLEAVED_SOURCES 2U
#define INTERLEAVED_TOTAL (INTERLEAVED_PER_SOURCE * INTERLEAVED_SOURCES)
#define INTERLEAVED_WAIT K_SECONDS(5)

struct interleaved_source {
	enum comm_port port;
	struct k_sem *turn;
	struct k_sem *done;
};

struct interleaved_producer_state {
	int result;
	size_t submitted;
};

struct interleaved_run {
	int result;
	int cleanup_result;
	int queued_snapshot_result;
	int final_snapshot_result;
	int consumer_start_result;
	int consumer_take_result;
	size_t received;
	struct comm_router_snapshot queued_snapshot;
	struct comm_router_snapshot final_snapshot;
	struct comm_message tx[INTERLEAVED_SOURCES][INTERLEAVED_PER_SOURCE];
	struct comm_message rx[INTERLEAVED_TOTAL];
};

K_THREAD_STACK_DEFINE(interleaved_consumer_stack, 2048);
K_THREAD_STACK_ARRAY_DEFINE(interleaved_producer_stacks, INTERLEAVED_SOURCES, 3072);
static struct k_thread interleaved_consumer_thread;
static struct k_thread interleaved_producer_threads[INTERLEAVED_SOURCES];
static K_SEM_DEFINE(interleaved_eth_turn, 0, 1);
static K_SEM_DEFINE(interleaved_eth_done, 0, 1);
static K_SEM_DEFINE(interleaved_rs485_turn, 0, 1);
static K_SEM_DEFINE(interleaved_rs485_done, 0, 1);
static K_SEM_DEFINE(interleaved_consumer_start, 0, 1);
static K_SEM_DEFINE(interleaved_consumer_done, 0, 1);
static const struct interleaved_source interleaved_sources[INTERLEAVED_SOURCES] = {
	{COMM_PORT_ETH, &interleaved_eth_turn, &interleaved_eth_done},
	{COMM_PORT_RS485, &interleaved_rs485_turn, &interleaved_rs485_done},
};
static const uint16_t interleaved_id_bases[INTERLEAVED_SOURCES] = {0x2000U, 0x3000U};
static struct interleaved_producer_state interleaved_producer_states[INTERLEAVED_SOURCES];
static struct interleaved_run interleaved_run_state;
static atomic_t interleaved_stop;

static void interleaved_producer(void *messages, void *source_ptr, void *state_ptr)
{
	const struct interleaved_source *source = source_ptr;
	struct interleaved_producer_state *state = state_ptr;
	struct comm_message *tx = messages;

	for (size_t i = 0U; i < INTERLEAVED_PER_SOURCE; i++) {
		int err;

		if (atomic_get(&interleaved_stop) != 0) {
			return;
		}
		err = k_sem_take(source->turn, INTERLEAVED_WAIT);
		if (err != 0) {
			state->result = err;
			return;
		}
		if (atomic_get(&interleaved_stop) != 0) {
			return;
		}
		err = comm_router_submit(source->port, &tx[i]);
		if (err != 0) {
			state->result = err;
			k_sem_give(source->done);
			return;
		}
		state->submitted++;
		k_sem_give(source->done);
	}
}

static void interleaved_consumer(void *run_ptr, void *unused2, void *unused3)
{
	struct interleaved_run *run = run_ptr;
	int64_t deadline;

	ARG_UNUSED(unused2);
	ARG_UNUSED(unused3);
	run->consumer_start_result = k_sem_take(&interleaved_consumer_start, INTERLEAVED_WAIT);
	if (run->consumer_start_result != 0 || atomic_get(&interleaved_stop) != 0) {
		k_sem_give(&interleaved_consumer_done);
		return;
	}
	deadline = k_uptime_get() + 2000;
	while (run->received < INTERLEAVED_TOTAL) {
		int err;

		if (atomic_get(&interleaved_stop) != 0) {
			break;
		}
		err = comm_router_take_tx(COMM_PORT_USB, &run->rx[run->received]);

		if (err == 0) {
			run->received++;
		} else if (err == -EAGAIN) {
			if (k_uptime_get() >= deadline) {
				run->consumer_take_result = -ETIMEDOUT;
				break;
			}
			k_sleep(K_MSEC(1));
		} else {
			run->consumer_take_result = err;
			break;
		}
	}
	k_sem_give(&interleaved_consumer_done);
}

static void record_first_error(int *result, int err)
{
	if (*result == 0 && err != 0) {
		*result = err;
	}
}

static int interleaved_join(k_tid_t tid)
{
	int err = k_thread_join(tid, INTERLEAVED_WAIT);
	int cleanup_err;

	if (err == 0) {
		return 0;
	}
	if (k_thread_join(tid, K_NO_WAIT) == 0) {
		return err;
	}
	k_thread_abort(tid);
	cleanup_err = k_thread_join(tid, INTERLEAVED_WAIT);
	return cleanup_err == 0 ? err : cleanup_err;
}

static void run_interleaved(bool fail_first_submission)
{
	struct interleaved_run *run = &interleaved_run_state;
	k_tid_t producer_tids[INTERLEAVED_SOURCES] = {NULL};
	k_tid_t consumer_tid = NULL;
	int err;

	memset(run, 0, sizeof(*run));
	memset(interleaved_producer_states, 0, sizeof(interleaved_producer_states));
	atomic_clear(&interleaved_stop);
	k_sem_reset(&interleaved_eth_turn);
	k_sem_reset(&interleaved_eth_done);
	k_sem_reset(&interleaved_rs485_turn);
	k_sem_reset(&interleaved_rs485_done);
	k_sem_reset(&interleaved_consumer_start);
	k_sem_reset(&interleaved_consumer_done);

	comm_router_test_reset(false);
	if (fail_first_submission) {
		err = comm_router_set_ready(COMM_PORT_ETH, false);
		if (err != 0) {
			run->result = err;
			comm_router_test_resume();
			return;
		}
	}

	for (size_t s = 0U; s < INTERLEAVED_SOURCES; s++) {
		for (size_t i = 0U; i < INTERLEAVED_PER_SOURCE; i++) {
			run->tx[s][i] = make_message(interleaved_id_bases[s] + (uint16_t)i, 8U);
			run->tx[s][i].payload[0] = (uint8_t)i;
			run->tx[s][i].payload[1] = (uint8_t)s;
		}
	}

	consumer_tid = k_thread_create(
		&interleaved_consumer_thread, interleaved_consumer_stack,
		K_THREAD_STACK_SIZEOF(interleaved_consumer_stack), interleaved_consumer,
		run, NULL, NULL, CONFIG_COMM_ROUTER_PRIORITY + 2, 0, K_NO_WAIT);
	if (consumer_tid == NULL) {
		run->result = -ENOMEM;
	}
	for (size_t s = 0U; s < INTERLEAVED_SOURCES && run->result == 0; s++) {
		producer_tids[s] = k_thread_create(
			&interleaved_producer_threads[s], interleaved_producer_stacks[s],
			K_THREAD_STACK_SIZEOF(interleaved_producer_stacks[s]), interleaved_producer,
			run->tx[s], (void *)&interleaved_sources[s],
			&interleaved_producer_states[s], CONFIG_COMM_ROUTER_PRIORITY + 1, 0,
			K_NO_WAIT);
		if (producer_tids[s] == NULL) {
			run->result = -ENOMEM;
		}
	}

	/* Alternate the source threads: ETH[0], RS485[0], ETH[1], RS485[1]. */
	for (size_t i = 0U; i < INTERLEAVED_PER_SOURCE && run->result == 0; i++) {
		for (size_t s = 0U; s < INTERLEAVED_SOURCES; s++) {
			k_sem_give(interleaved_sources[s].turn);
			err = k_sem_take(interleaved_sources[s].done, INTERLEAVED_WAIT);
			if (err != 0) {
				record_first_error(&run->result, err);
				break;
			}
			if (interleaved_producer_states[s].result != 0) {
				record_first_error(&run->result,
						   interleaved_producer_states[s].result);
				break;
			}
		}
	}

	if (run->result == 0) {
		run->queued_snapshot_result =
			comm_router_get_snapshot(&run->queued_snapshot);
		record_first_error(&run->result, run->queued_snapshot_result);
	}

	if (run->result != 0) {
		atomic_set(&interleaved_stop, 1);
		for (size_t s = 0U; s < INTERLEAVED_SOURCES; s++) {
			k_sem_give(interleaved_sources[s].turn);
		}
		k_sem_give(&interleaved_consumer_start);
	}

	for (size_t s = 0U; s < INTERLEAVED_SOURCES; s++) {
		if (producer_tids[s] != NULL) {
			record_first_error(&run->cleanup_result,
					   interleaved_join(producer_tids[s]));
		}
	}

	comm_router_test_resume();
	if (run->result == 0) {
		k_sem_give(&interleaved_consumer_start);
		err = k_sem_take(&interleaved_consumer_done, INTERLEAVED_WAIT);
		record_first_error(&run->result, err);
		if (err != 0) {
			atomic_set(&interleaved_stop, 1);
		}
	}
	if (consumer_tid != NULL) {
		record_first_error(&run->cleanup_result, interleaved_join(consumer_tid));
	}
	if (run->result == 0) {
		record_first_error(&run->result, run->consumer_start_result);
		record_first_error(&run->result, run->consumer_take_result);
		run->final_snapshot_result =
			comm_router_get_snapshot(&run->final_snapshot);
		record_first_error(&run->result, run->final_snapshot_result);
	}
}

static void assert_source_order(const struct comm_message *messages, size_t count,
				const struct comm_message *expected, uint16_t id_base)
{
	size_t seen = 0U;

	/* ids are id_base + sequence; payload[0] is sequence and payload[1] is source. */
	for (size_t i = 0U; i < count; i++) {
		if ((messages[i].id & 0xFF00U) != id_base) {
			continue;
		}
		zassert_true(seen < INTERLEAVED_PER_SOURCE,
			     "source 0x%04x delivered too many messages",
			     (unsigned int)id_base);
		zassert_equal(messages[i].id, id_base + (uint16_t)seen);
		assert_message(&messages[i], &expected[seen]);
		seen++;
	}
	zassert_equal(seen, INTERLEAVED_PER_SOURCE);
}

static void assert_interleaved_success(void)
{
	struct interleaved_run *run = &interleaved_run_state;
	struct comm_message received;

	zassert_equal(run->result, 0, "interleaved run error %d", run->result);
	zassert_equal(run->cleanup_result, 0, "worker cleanup error %d",
		      run->cleanup_result);
	zassert_equal(run->queued_snapshot_result, 0);
	zassert_equal(run->final_snapshot_result, 0);
	zassert_equal(run->consumer_start_result, 0);
	zassert_equal(run->consumer_take_result, 0);
	zassert_equal(run->received, INTERLEAVED_TOTAL);
	for (size_t s = 0U; s < INTERLEAVED_SOURCES; s++) {
		zassert_equal(interleaved_producer_states[s].result, 0);
		zassert_equal(interleaved_producer_states[s].submitted,
			      INTERLEAVED_PER_SOURCE);
	}

	zassert_equal(run->queued_snapshot.ingress_pending, INTERLEAVED_TOTAL);
	for (size_t s = 0U; s < INTERLEAVED_SOURCES; s++) {
		enum comm_port port = interleaved_sources[s].port;

		zassert_equal(run->queued_snapshot.ports[port].stats.rx_messages,
			      INTERLEAVED_PER_SOURCE);
		zassert_equal(run->queued_snapshot.ports[port].stats.rx_dispatched, 0U);
		zassert_equal(run->queued_snapshot.ports[port].stats.rx_dropped, 0U);
	}

	/* USB delivered every message once and each source kept its own order. */
	for (size_t s = 0U; s < INTERLEAVED_SOURCES; s++) {
		assert_source_order(run->rx, INTERLEAVED_TOTAL, run->tx[s],
				    interleaved_id_bases[s]);
	}
	zassert_equal(comm_router_take_tx(COMM_PORT_USB, &received), -EAGAIN);

	/* CAN3 held the second copy in the same per-source order until drained. */
	for (size_t n = 0U; n < INTERLEAVED_TOTAL; n++) {
		zassert_ok(comm_router_take_tx(COMM_PORT_CAN3, &run->rx[n]));
	}
	for (size_t s = 0U; s < INTERLEAVED_SOURCES; s++) {
		assert_source_order(run->rx, INTERLEAVED_TOTAL, run->tx[s],
				    interleaved_id_bases[s]);
	}
	zassert_equal(comm_router_take_tx(COMM_PORT_CAN3, &received), -EAGAIN);

	for (size_t s = 0U; s < INTERLEAVED_SOURCES; s++) {
		enum comm_port port = interleaved_sources[s].port;

		zassert_equal(run->final_snapshot.ports[port].stats.rx_messages,
			      INTERLEAVED_PER_SOURCE);
		zassert_equal(run->final_snapshot.ports[port].stats.rx_dispatched,
			      INTERLEAVED_PER_SOURCE);
		zassert_equal(run->final_snapshot.ports[port].stats.rx_dropped, 0U);
	}
	zassert_equal(run->final_snapshot.ports[COMM_PORT_USB].stats.tx_enqueued,
		      INTERLEAVED_TOTAL);
	zassert_equal(run->final_snapshot.ports[COMM_PORT_CAN3].stats.tx_enqueued,
		      INTERLEAVED_TOTAL);
	zassert_equal(run->final_snapshot.ingress_pending, 0U);
}

ZTEST(router, test_interleaved_source_threads_keep_per_source_order)
{
	run_interleaved(false);
	assert_interleaved_success();
}

ZTEST(router, test_interleaved_failure_reclaims_workers)
{
	run_interleaved(true);
	zassert_equal(interleaved_run_state.result, -ENETDOWN);
	zassert_equal(interleaved_run_state.cleanup_result, 0,
		      "failed submission required aborting or timed out while cleaning up");
	zassert_equal(interleaved_producer_states[0].result, -ENETDOWN);
	zassert_equal(interleaved_producer_states[0].submitted, 0U);
	zassert_equal(interleaved_producer_states[1].submitted, 0U);
	zassert_equal(interleaved_run_state.received, 0U);

	/* Reusing the same static workers proves the failed run left none behind. */
	run_interleaved(false);
	assert_interleaved_success();
}

ZTEST(router, test_generation_tagged_submit_and_take)
{
	struct comm_message message = make_message(0x1234U, 4U);
	struct comm_message received;
	struct comm_router_snapshot snapshot = snapshot_now();
	uint32_t eth_gen = snapshot.ports[COMM_PORT_ETH].generation;
	uint32_t can3_gen = snapshot.ports[COMM_PORT_CAN3].generation;
	uint32_t tagged_gen = 0U;

	/* Disable and re-enable advances generation; old generation cannot submit or count errors. */
	zassert_ok(comm_router_set_enabled(COMM_PORT_ETH, false));
	zassert_ok(comm_router_set_enabled(COMM_PORT_ETH, true));
	snapshot = snapshot_now();
	zassert_true(snapshot.ports[COMM_PORT_ETH].generation > eth_gen);
	zassert_equal(comm_router_submit_at_generation(COMM_PORT_ETH, &message, eth_gen),
		      -ENETDOWN);
	zassert_equal(comm_router_submit_wire_at_generation(COMM_PORT_ETH, golden, 1U, eth_gen),
		      -ENETDOWN);
	snapshot = snapshot_now();
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.rx_messages, 0U);
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.rx_dropped, 0U);
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.validation_errors, 0U);

	/* Ready loss also advances generation. */
	eth_gen = snapshot.ports[COMM_PORT_ETH].generation;
	zassert_ok(comm_router_set_ready(COMM_PORT_ETH, false));
	zassert_ok(comm_router_set_ready(COMM_PORT_ETH, true));
	snapshot = snapshot_now();
	zassert_true(snapshot.ports[COMM_PORT_ETH].generation > eth_gen);
	zassert_equal(comm_router_submit_at_generation(COMM_PORT_ETH, &message, eth_gen),
		      -ENETDOWN);

	/* Current generation succeeds and take_tx_tagged reports destination generation. */
	eth_gen = snapshot.ports[COMM_PORT_ETH].generation;
	zassert_ok(comm_router_submit_at_generation(COMM_PORT_ETH, &message, eth_gen));
	wait_processed(COMM_PORT_ETH, 1U);
	zassert_ok(comm_router_take_tx_tagged(COMM_PORT_CAN3, &received, &tagged_gen));
	assert_message(&received, &message);
	zassert_equal(tagged_gen, can3_gen);
}

ZTEST_SUITE(router, NULL, router_setup, router_before, NULL, NULL);

