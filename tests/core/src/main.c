/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/crc.h>
#include <zephyr/ztest.h>
#include <comm/router.h>

void comm_router_test_reset(bool run);
void comm_router_test_resume(void);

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

ZTEST(codec, test_known_crc_vector)
{
	static const uint8_t text[] = "123456789";
	struct comm_message message;
	uint8_t wire[COMM_MAX_WIRE_SIZE];
	size_t written = 0U;

	zassert_equal(crc16_itu_t(0xffffU, text, sizeof(text) - 1U), 0x29b1U);
	zassert_ok(comm_message_decode(golden, sizeof(golden), &message));
	zassert_equal(message.id, 0x1234U);
	zassert_equal(message.length, 4U);
	zassert_equal(message.flags, 1U);
	zassert_mem_equal(message.payload, &golden[COMM_HEADER_SIZE], 4U);
	zassert_ok(comm_message_encode(&message, wire, sizeof(wire), &written));
	zassert_equal(written, sizeof(golden));
	zassert_mem_equal(wire, golden, sizeof(golden));
}

ZTEST(codec, test_payload_boundaries)
{
	static const uint16_t lengths[] = {0U, 1U, 1024U};
	struct comm_message decoded;
	uint8_t wire[COMM_MAX_WIRE_SIZE];
	size_t written;

	for (size_t i = 0U; i < ARRAY_SIZE(lengths); i++) {
		struct comm_message original = make_message(0xabcdU, lengths[i]);

		zassert_ok(comm_message_encode(&original, wire, sizeof(wire), &written));
		zassert_equal(written, COMM_HEADER_SIZE + lengths[i]);
		zassert_equal(wire[2], 0xabU);
		zassert_equal(wire[3], 0xcdU);
		zassert_equal(wire[4], 0U);
		zassert_equal(wire[5], 0U);
		zassert_equal(wire[6], 1U);
		zassert_ok(comm_message_decode(wire, written, &decoded));
		assert_message(&decoded, &original);
	}
}

ZTEST(codec, test_zero_payload_known_bytes)
{
	static const uint8_t empty[] = {1, 0, 1, 0, 0, 0, 1, 0, 0, 0x7c, 0};
	struct comm_message message;

	zassert_ok(comm_message_decode(empty, sizeof(empty), &message));
	zassert_equal(message.id, 0x0100U);
	zassert_equal(message.length, 0U);
}

ZTEST(codec, test_reject_truncated_extra_and_oversized)
{
	struct comm_message message;
	uint8_t wire[COMM_MAX_WIRE_SIZE + 1U] = {0};

	memcpy(wire, golden, sizeof(golden));
	zassert_equal(comm_message_decode(wire, 10U, &message), -EMSGSIZE);
	zassert_equal(comm_message_decode(wire, sizeof(golden) - 1U, &message), -EMSGSIZE);
	zassert_equal(comm_message_decode(wire, sizeof(golden) + 1U, &message), -EMSGSIZE);
	zassert_equal(comm_message_decode(wire, sizeof(wire), &message), -EMSGSIZE);
	sys_put_be16(1025U, &wire[7]);
	zassert_equal(comm_message_decode(wire, COMM_MAX_WIRE_SIZE, &message), -EMSGSIZE);
}

ZTEST(codec, test_reject_version_and_flags)
{
	struct comm_message message;
	uint8_t wire[sizeof(golden)];

	memcpy(wire, golden, sizeof(wire));
	wire[0] = 2U;
	zassert_equal(comm_message_decode(wire, sizeof(wire), &message), -EPROTONOSUPPORT);
	wire[0] = 1U;
	wire[1] = 2U;
	zassert_equal(comm_message_decode(wire, sizeof(wire), &message), -EINVAL);
}

ZTEST(codec, test_reject_fragment_fields)
{
	struct comm_message message;
	uint8_t wire[sizeof(golden)];

	memcpy(wire, golden, sizeof(wire));
	wire[6] = 0U;
	zassert_equal(comm_message_decode(wire, sizeof(wire), &message), -EINVAL);
	wire[6] = 1U;
	wire[5] = 1U;
	zassert_equal(comm_message_decode(wire, sizeof(wire), &message), -EINVAL);
	wire[6] = 2U;
	zassert_equal(comm_message_decode(wire, sizeof(wire), &message), -ENOTSUP);
	wire[5] = 0U;
	zassert_equal(comm_message_decode(wire, sizeof(wire), &message), -ENOTSUP);
}

ZTEST(codec, test_bad_crc_leaves_output_unchanged)
{
	struct comm_message message;
	struct comm_message original;
	uint8_t wire[sizeof(golden)];

	memset(&message, 0xa5, sizeof(message));
	original = message;
	memcpy(wire, golden, sizeof(wire));
	wire[14] ^= 1U;
	zassert_equal(comm_message_decode(wire, sizeof(wire), &message), -EBADMSG);
	zassert_mem_equal(&message, &original, sizeof(message));
	memcpy(wire, golden, sizeof(wire));
	wire[2] ^= 1U;
	zassert_equal(comm_message_decode(wire, sizeof(wire), &message), -EBADMSG);
}

ZTEST(codec, test_encode_errors_and_null_arguments)
{
	struct comm_message message = make_message(0x0100U, 4U);
	uint8_t wire[COMM_MAX_WIRE_SIZE];
	size_t written = 123U;

	zassert_equal(comm_message_encode(&message, wire, 1U, &written), -ENOSPC);
	zassert_equal(written, 123U);
	zassert_equal(comm_message_encode(NULL, wire, sizeof(wire), &written), -EINVAL);
	zassert_equal(comm_message_encode(&message, NULL, sizeof(wire), &written), -EINVAL);
	zassert_equal(comm_message_encode(&message, wire, sizeof(wire), NULL), -EINVAL);
	zassert_equal(comm_message_decode(NULL, sizeof(wire), &message), -EINVAL);
	zassert_equal(comm_message_decode(wire, sizeof(wire), NULL), -EINVAL);
	message.length = 1025U;
	zassert_equal(comm_message_encode(&message, wire, sizeof(wire), &written), -EMSGSIZE);
	message.length = 4U;
	message.flags = 2U;
	zassert_equal(comm_message_encode(&message, wire, sizeof(wire), &written), -EINVAL);
}

ZTEST(codec, test_time_payload_length)
{
	struct comm_message message = make_message(1U, 9U);
	uint8_t wire[COMM_MAX_WIRE_SIZE];
	size_t written;

	zassert_ok(comm_message_encode(&message, wire, sizeof(wire), &written));
	zassert_ok(comm_message_decode(wire, written, &message));
	message.length = 8U;
	zassert_equal(comm_message_validate(&message), -EINVAL);
	memcpy(wire, golden, sizeof(golden));
	sys_put_be16(1U, &wire[2]);
	uint16_t crc = crc16_itu_t(0xffffU, wire, 9U);

	crc = crc16_itu_t(crc, &wire[COMM_HEADER_SIZE], 4U);
	sys_put_be16(crc, &wire[9]);
	zassert_equal(comm_message_decode(wire, sizeof(golden), &message), -EINVAL);
}

ZTEST_SUITE(codec, NULL, NULL, NULL, NULL, NULL);

static void *router_setup(void)
{
	struct comm_router_snapshot snapshot;

	zassert_ok(comm_router_init());
	zassert_equal(comm_router_init(), -EALREADY);
	zassert_ok(comm_router_get_snapshot(&snapshot));
	for (enum comm_port i = COMM_PORT_ETH; i < COMM_PORT_COUNT; i++) {
		zassert_true(snapshot.ports[i].enabled);
		zassert_false(snapshot.ports[i].ready);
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

ZTEST(router, test_public_argument_validation)
{
	struct comm_message message = make_message(0x1234U, 1U);
	enum comm_port port;

	zassert_equal(comm_router_submit((enum comm_port)-1, &message), -EINVAL);
	zassert_equal(comm_router_submit(COMM_PORT_COUNT, &message), -EINVAL);
	zassert_equal(comm_router_submit(COMM_PORT_ETH, NULL), -EINVAL);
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
