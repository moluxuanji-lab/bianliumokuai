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

/* Runs before anything initializes the router, so it is the only place where the
 * -EACCES paths of every entry point can be observed.
 */
static void assert_uninitialized_api(void)
{
	struct comm_message message = make_message(0x0100U, 1U);
	struct comm_router_snapshot snapshot;

	zassert_equal(comm_router_submit(COMM_PORT_ETH, &message), -EACCES);
	zassert_equal(comm_router_submit_wire(COMM_PORT_ETH, golden, sizeof(golden)), -EACCES);
	zassert_equal(comm_router_take_tx(COMM_PORT_ETH, &message), -EACCES);
	zassert_equal(comm_router_report_tx(COMM_PORT_ETH, 1U, 0), -EACCES);
	zassert_equal(comm_router_set_enabled(COMM_PORT_ETH, false), -EACCES);
	zassert_equal(comm_router_set_ready(COMM_PORT_ETH, true), -EACCES);
	zassert_equal(comm_router_get_snapshot(&snapshot), -EACCES);
	/* Argument errors take precedence over the uninitialized state. */
	zassert_equal(comm_router_submit(COMM_PORT_COUNT, &message), -EINVAL);
	zassert_equal(comm_router_get_snapshot(NULL), -EINVAL);
}

static void *router_setup(void)
{
	struct comm_router_snapshot snapshot;

	assert_uninitialized_api();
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

ZTEST(router, test_null_message_is_an_argument_error_even_on_unavailable_port)
{
	zassert_ok(comm_router_set_ready(COMM_PORT_ETH, false));
	zassert_equal(comm_router_submit(COMM_PORT_ETH, NULL), -EINVAL);
	struct comm_router_snapshot snapshot = snapshot_now();

	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.rx_dropped, 0U);
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.validation_errors, 0U);
	zassert_ok(comm_router_set_ready(COMM_PORT_ETH, true));
	zassert_equal(comm_router_submit(COMM_PORT_ETH, NULL), -EINVAL);
}

ZTEST(router, test_source_readiness_loss_invalidates_pending_even_after_recovery)
{
	struct comm_message message = make_message(0x1234U, 1U);
	struct comm_message received;

	comm_router_test_reset(false);
	zassert_ok(comm_router_submit(COMM_PORT_ETH, &message));
	zassert_ok(comm_router_set_ready(COMM_PORT_ETH, false));
	zassert_ok(comm_router_set_ready(COMM_PORT_ETH, true));
	comm_router_test_resume();
	wait_processed(COMM_PORT_ETH, 1U);
	zassert_equal(comm_router_take_tx(COMM_PORT_USB, &received), -EAGAIN);
	zassert_equal(comm_router_take_tx(COMM_PORT_CAN3, &received), -EAGAIN);
	zassert_equal(snapshot_now().ports[COMM_PORT_ETH].stats.rx_dropped, 1U);
}

ZTEST(router, test_submit_wire_on_unavailable_port_is_not_counted)
{
	zassert_ok(comm_router_set_ready(COMM_PORT_ETH, false));
	zassert_equal(comm_router_submit_wire(COMM_PORT_ETH, golden, sizeof(golden)), -ENETDOWN);
	zassert_equal(comm_router_submit_wire(COMM_PORT_ETH, golden, 1U), -ENETDOWN);
	struct comm_router_snapshot snapshot = snapshot_now();

	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.validation_errors, 0U);
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.rx_dropped, 0U);
	zassert_ok(comm_router_set_ready(COMM_PORT_ETH, true));
	zassert_ok(comm_router_submit_wire(COMM_PORT_ETH, golden, sizeof(golden)));
	wait_processed(COMM_PORT_ETH, 1U);
}

ZTEST(router, test_dispatch_is_counted_even_without_available_destination)
{
	struct comm_message message = make_message(0x1234U, 1U);

	zassert_ok(comm_router_set_ready(COMM_PORT_USB, false));
	zassert_ok(comm_router_set_ready(COMM_PORT_CAN3, false));
	zassert_ok(comm_router_submit(COMM_PORT_ETH, &message));
	wait_processed(COMM_PORT_ETH, 1U);
	struct comm_router_snapshot snapshot = snapshot_now();

	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.rx_dispatched, 1U);
	zassert_equal(snapshot.ports[COMM_PORT_ETH].stats.rx_dropped, 0U);
	zassert_equal(snapshot.ports[COMM_PORT_USB].stats.tx_enqueued, 0U);
	zassert_equal(snapshot.ports[COMM_PORT_USB].stats.tx_dropped, 0U);
	zassert_equal(snapshot.ports[COMM_PORT_CAN3].stats.tx_enqueued, 0U);
	zassert_equal(snapshot.ports[COMM_PORT_CAN3].stats.tx_dropped, 0U);
}

/* Two host-side producers submit at the same time. The DSP side fans out to USB,
 * which a consumer thread drains while dispatch is still running, and to CAN3,
 * which is left queued. Per-source order must survive the interleaving.
 */
#define CONCURRENT_PER_SOURCE 2U
#define CONCURRENT_SOURCES 2U
#define CONCURRENT_TOTAL (CONCURRENT_PER_SOURCE * CONCURRENT_SOURCES)

K_THREAD_STACK_DEFINE(consumer_stack, 2048);
K_THREAD_STACK_ARRAY_DEFINE(producer_stacks, CONCURRENT_SOURCES, 2048);
static struct k_thread consumer_thread;
static struct k_thread producer_threads[CONCURRENT_SOURCES];
static K_SEM_DEFINE(producers_start, 0, CONCURRENT_SOURCES);
static K_SEM_DEFINE(consumer_done, 0, 1);
static struct comm_message concurrent_tx[CONCURRENT_SOURCES][CONCURRENT_PER_SOURCE];
static struct comm_message concurrent_rx[CONCURRENT_TOTAL];
static size_t concurrent_rx_count;

static void concurrent_producer(void *messages, void *source, void *unused)
{
	ARG_UNUSED(unused);

	k_sem_take(&producers_start, K_FOREVER);
	for (size_t i = 0U; i < CONCURRENT_PER_SOURCE; i++) {
		zassert_ok(comm_router_submit((enum comm_port)(uintptr_t)source,
					      &((struct comm_message *)messages)[i]));
	}
}

static void concurrent_consumer(void *unused1, void *unused2, void *unused3)
{
	int64_t deadline = k_uptime_get() + 2000;

	ARG_UNUSED(unused1);
	ARG_UNUSED(unused2);
	ARG_UNUSED(unused3);
	while (concurrent_rx_count < CONCURRENT_TOTAL) {
		int err = comm_router_take_tx(COMM_PORT_USB, &concurrent_rx[concurrent_rx_count]);

		if (err == 0) {
			concurrent_rx_count++;
		} else if (err == -EAGAIN) {
			if (k_uptime_get() >= deadline) {
				zassert_true(false, "USB queue did not deliver every message");
				break;
			}
			k_sleep(K_MSEC(1));
		} else {
			zassert_equal(err, -EAGAIN, "unexpected take_tx result %d", err);
			break;
		}
	}
	k_sem_give(&consumer_done);
}

static void assert_source_order(const struct comm_message *messages, size_t count, uint16_t id_base)
{
	size_t seen = 0U;

	/* ids are id_base + sequence; payload[0] repeats the sequence independently. */
	for (size_t i = 0U; i < count; i++) {
		if ((messages[i].id & 0xFF00U) != id_base) {
			continue;
		}
		zassert_equal(messages[i].id, id_base + (uint16_t)seen);
		zassert_equal(messages[i].payload[0], (uint8_t)seen);
		seen++;
	}
	zassert_equal(seen, CONCURRENT_PER_SOURCE);
}

ZTEST(router, test_concurrent_sources_keep_per_source_order)
{
	static const uint16_t id_bases[CONCURRENT_SOURCES] = {0x2000U, 0x3000U};
	static const enum comm_port sources[CONCURRENT_SOURCES] = {COMM_PORT_ETH, COMM_PORT_RS485};
	k_tid_t tids[CONCURRENT_SOURCES + 1U];
	struct comm_message received;

	for (size_t s = 0U; s < CONCURRENT_SOURCES; s++) {
		for (size_t i = 0U; i < CONCURRENT_PER_SOURCE; i++) {
			concurrent_tx[s][i] = make_message(id_bases[s] + (uint16_t)i, 8U);
			concurrent_tx[s][i].payload[0] = (uint8_t)i;
		}
	}
	concurrent_rx_count = 0U;
	/* Below the router priority so dispatch keeps draining the ingress queue. */
	tids[0] = k_thread_create(&consumer_thread, consumer_stack,
				  K_THREAD_STACK_SIZEOF(consumer_stack), concurrent_consumer,
				  NULL, NULL, NULL, CONFIG_COMM_ROUTER_PRIORITY + 2, 0, K_NO_WAIT);
	for (size_t s = 0U; s < CONCURRENT_SOURCES; s++) {
		tids[s + 1U] = k_thread_create(&producer_threads[s], producer_stacks[s],
					       K_THREAD_STACK_SIZEOF(producer_stacks[s]),
					       concurrent_producer, concurrent_tx[s],
					       (void *)(uintptr_t)sources[s], NULL,
					       CONFIG_COMM_ROUTER_PRIORITY + 1, 0, K_NO_WAIT);
	}
	for (size_t s = 0U; s < CONCURRENT_SOURCES; s++) {
		k_sem_give(&producers_start);
	}
	zassert_equal(k_sem_take(&consumer_done, K_SECONDS(5)), 0, "consumer did not finish");
	for (size_t t = 1U; t <= CONCURRENT_SOURCES; t++) {
		zassert_ok(k_thread_join(tids[t], K_SECONDS(5)));
	}
	zassert_ok(k_thread_join(tids[0], K_SECONDS(5)));

	/* USB delivered every message exactly once and each source kept its order. */
	for (size_t s = 0U; s < CONCURRENT_SOURCES; s++) {
		assert_source_order(concurrent_rx, CONCURRENT_TOTAL, id_bases[s]);
	}
	/* CAN3 was not drained: the same copies are still queued in per-source order. */
	for (size_t n = 0U; n < CONCURRENT_TOTAL; n++) {
		zassert_ok(comm_router_take_tx(COMM_PORT_CAN3, &concurrent_rx[n]));
	}
	for (size_t s = 0U; s < CONCURRENT_SOURCES; s++) {
		assert_source_order(concurrent_rx, CONCURRENT_TOTAL, id_bases[s]);
	}
	zassert_equal(comm_router_take_tx(COMM_PORT_CAN3, &received), -EAGAIN);
	struct comm_router_snapshot snapshot = snapshot_now();

	for (size_t s = 0U; s < CONCURRENT_SOURCES; s++) {
		zassert_equal(snapshot.ports[sources[s]].stats.rx_messages, CONCURRENT_PER_SOURCE);
		zassert_equal(snapshot.ports[sources[s]].stats.rx_dispatched, CONCURRENT_PER_SOURCE);
		zassert_equal(snapshot.ports[sources[s]].stats.rx_dropped, 0U);
	}
	zassert_equal(snapshot.ports[COMM_PORT_USB].stats.tx_enqueued, CONCURRENT_TOTAL);
	zassert_equal(snapshot.ports[COMM_PORT_CAN3].stats.tx_enqueued, CONCURRENT_TOTAL);
	zassert_equal(snapshot.ingress_pending, 0U);
}

ZTEST_SUITE(router, NULL, router_setup, router_before, NULL, NULL);

