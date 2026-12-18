/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <string.h>
#include <zephyr/ztest.h>
#include <comm/rtu_framer.h>

static struct comm_rtu_framer framer;
static uint8_t captured[4][COMM_RTU_ADU_MAX_SIZE];
static size_t lengths[4], count;
static int emit_result;

static int collect(const uint8_t *adu, size_t length, void *user)
{
	ARG_UNUSED(user);
	zassert_true(count < ARRAY_SIZE(captured));
	zassert_true(length <= sizeof(captured[0]));
	memcpy(captured[count], adu, length);
	lengths[count++] = length;
	return emit_result;
}

static void before(void *fixture)
{
	ARG_UNUSED(fixture);
	comm_rtu_framer_init(&framer);
	count = 0U;
	emit_result = 0;
}

static uint64_t feed(size_t length, uint64_t first_us, uint8_t salt)
{
	for (size_t i = 0U; i < length; i++) {
		zassert_ok(comm_rtu_framer_byte(&framer, (uint8_t)(i + salt),
					       first_us + i * COMM_RTU_CHARACTER_US, collect, NULL));
	}
	return first_us + (length - 1U) * COMM_RTU_CHARACTER_US;
}

ZTEST(rtu_framer, test_rtu_contiguous_max_adu)
{
	uint64_t last = feed(256U, 0U, 13U);

	zassert_equal(count, 0U);
	zassert_ok(comm_rtu_framer_poll(&framer, last + COMM_RTU_RX_BOUNDARY_US, collect, NULL));
	zassert_equal(count, 1U);
	zassert_equal(lengths[0], 256U);
	for (size_t i = 0U; i < 256U; i++) {
		zassert_equal(captured[0][i], (uint8_t)(i + 13U));
	}
	zassert_equal(framer.frames, 1U);
	zassert_equal(framer.dropped, 0U);
	zassert_true(comm_rtu_framer_idle(&framer, last + COMM_RTU_RX_BOUNDARY_US));
}

ZTEST(rtu_framer, test_rtu_short_candidate_is_dropped)
{
	for (size_t length = 1U; length < 4U; length++) {
		comm_rtu_framer_init(&framer);
		uint64_t last = feed(length, 0U, 0U);

		zassert_ok(comm_rtu_framer_poll(&framer, last + 2344U, collect, NULL));
		zassert_equal(count, 0U);
		zassert_equal(framer.dropped, 1U);
		zassert_true(comm_rtu_framer_idle(&framer, last + 2344U));
	}
}

ZTEST(rtu_framer, test_rtu_byte_boundary_emits_previous_then_starts_next)
{
	uint64_t last = feed(4U, 0U, 11U);
	uint64_t next_last = feed(5U, last + 2344U, 79U);

	zassert_equal(count, 1U);
	zassert_equal(lengths[0], 4U);
	zassert_equal(captured[0][0], 11U);
	zassert_ok(comm_rtu_framer_poll(&framer, next_last + 2344U, collect, NULL));
	zassert_equal(count, 2U);
	zassert_equal(lengths[1], 5U);
	zassert_equal(captured[1][0], 79U);
	zassert_equal(framer.frames, 2U);
}

ZTEST(rtu_framer, test_rtu_t15_gap_discards_whole_candidate)
{
	uint64_t last = feed(4U, 0U, 1U);

	zassert_ok(comm_rtu_framer_byte(&framer, 0xffU, last + 1500U, collect, NULL));
	zassert_ok(comm_rtu_framer_byte(&framer, 0xeeU, last + 2021U, collect, NULL));
	zassert_true(framer.discard);
	zassert_equal(framer.dropped, 1U);
	zassert_equal(framer.gap_errors, 1U);
	zassert_ok(comm_rtu_framer_poll(&framer, last + 2021U + 2344U, collect, NULL));
	zassert_equal(count, 0U);
	zassert_equal(framer.dropped, 1U);
}

ZTEST(rtu_framer, test_rtu_exact_completion_thresholds)
{
	uint64_t last = feed(4U, 0U, 3U);

	zassert_ok(comm_rtu_framer_byte(&framer, 0xaaU, last + 1302U, collect, NULL));
	zassert_false(framer.discard);
	zassert_ok(comm_rtu_framer_poll(&framer, last + 1302U + 2344U, collect, NULL));
	zassert_equal(count, 1U);
	zassert_equal(lengths[0], 5U);
	comm_rtu_framer_init(&framer);
	last = feed(4U, 0U, 3U);
	zassert_ok(comm_rtu_framer_byte(&framer, 0xbbU, last + 1303U, collect, NULL));
	zassert_true(framer.discard);
	zassert_equal(framer.gap_errors, 1U);
	comm_rtu_framer_init(&framer);
	last = feed(4U, 0U, 3U);
	zassert_ok(comm_rtu_framer_byte(&framer, 0xccU, last + 2343U, collect, NULL));
	zassert_true(framer.discard);
	comm_rtu_framer_init(&framer);
	last = feed(4U, 0U, 3U);
	zassert_ok(comm_rtu_framer_byte(&framer, 0xddU, last + 2344U, collect, NULL));
	zassert_false(framer.discard);
	zassert_equal(framer.used, 1U);
	zassert_equal(count, 2U);
}

ZTEST(rtu_framer, test_rtu_poll_waits_for_late_byte_to_complete)
{
	uint64_t last = feed(4U, 0U, 17U);

	/* A peer starts before t3.5; its completed byte arrives after t3.5. */
	zassert_ok(comm_rtu_framer_poll(&framer, last + COMM_RTU_T35_US, collect, NULL));
	zassert_equal(count, 0U);
	zassert_ok(comm_rtu_framer_poll(&framer, last + 2200U, collect, NULL));
	zassert_equal(count, 0U);
	zassert_ok(comm_rtu_framer_byte(&framer, 0x55U, last + 2300U, collect, NULL));
	zassert_true(framer.discard);
	zassert_ok(comm_rtu_framer_poll(&framer, last + 2300U + 2344U, collect, NULL));
	zassert_equal(count, 0U);
	zassert_equal(framer.dropped, 1U);
}

ZTEST(rtu_framer, test_rtu_poll_exact_guard_and_no_duplicate_emit)
{
	uint64_t last = feed(4U, 100U, 7U);

	zassert_ok(comm_rtu_framer_poll(&framer, last + 2343U, collect, NULL));
	zassert_equal(count, 0U);
	zassert_ok(comm_rtu_framer_poll(&framer, last + 2344U, collect, NULL));
	zassert_equal(count, 1U);
	zassert_ok(comm_rtu_framer_poll(&framer, last + 6000U, collect, NULL));
	zassert_equal(count, 1U);
}

ZTEST(rtu_framer, test_rtu_overflow_discard_and_recovery)
{
	uint64_t last = feed(300U, 0U, 23U);

	zassert_true(framer.discard);
	zassert_equal(framer.used, 0U);
	zassert_equal(framer.overflows, 1U);
	zassert_equal(framer.dropped, 1U);
	last = feed(4U, last + 2344U, 97U);
	zassert_false(framer.discard);
	zassert_ok(comm_rtu_framer_poll(&framer, last + 2344U, collect, NULL));
	zassert_equal(count, 1U);
	zassert_equal(captured[0][0], 97U);
	zassert_equal(framer.dropped, 1U);
}

ZTEST(rtu_framer, test_rtu_gap_recovery_requires_proper_boundary)
{
	uint64_t last = feed(4U, 0U, 13U);

	zassert_ok(comm_rtu_framer_byte(&framer, 0xeeU, last + 1303U, collect, NULL));
	last += 1303U;
	zassert_ok(comm_rtu_framer_byte(&framer, 0xddU, last + 521U, collect, NULL));
	last += 521U;
	zassert_ok(comm_rtu_framer_poll(&framer, last + 2343U, collect, NULL));
	zassert_false(comm_rtu_framer_idle(&framer, last + 2343U));
	last = feed(4U, last + 2344U, 67U);
	zassert_ok(comm_rtu_framer_poll(&framer, last + 2344U, collect, NULL));
	zassert_equal(count, 1U);
	zassert_equal(captured[0][0], 67U);
	zassert_equal(framer.dropped, 1U);
}

ZTEST(rtu_framer, test_rtu_tx_end_guard_and_early_rx)
{
	zassert_true(comm_rtu_framer_idle(&framer, 0U));
	comm_rtu_framer_mark_tx_end(&framer, 1000U);
	zassert_false(comm_rtu_framer_idle(&framer, 3343U));
	zassert_true(comm_rtu_framer_idle(&framer, 3344U));
	zassert_ok(comm_rtu_framer_byte(&framer, 0xaaU, 2000U, collect, NULL));
	zassert_true(framer.discard);
	zassert_equal(framer.dropped, 1U);
	zassert_false(comm_rtu_framer_idle(&framer, 4344U));
	zassert_ok(comm_rtu_framer_poll(&framer, 4344U, collect, NULL));
	zassert_true(comm_rtu_framer_idle(&framer, 4344U));
	zassert_equal(count, 0U);
}

ZTEST(rtu_framer, test_rtu_reset_preserves_activity_and_counters)
{
	uint64_t last = feed(4U, 0U, 17U);

	zassert_ok(comm_rtu_framer_poll(&framer, last + 2344U, collect, NULL));
	last = feed(2U, last + 2344U, 23U);
	comm_rtu_framer_reset(&framer);
	zassert_equal(framer.used, 0U);
	zassert_false(framer.discard);
	zassert_true(framer.seen);
	zassert_equal(framer.last_us, last);
	zassert_equal(framer.frames, 1U);
	zassert_equal(framer.dropped, 0U);
	zassert_false(comm_rtu_framer_idle(&framer, last + 2343U));
	zassert_true(comm_rtu_framer_idle(&framer, last + 2344U));
}

ZTEST(rtu_framer, test_rtu_emit_failure_does_not_block_next_frame)
{
	uint64_t last = feed(4U, 0U, 17U);

	emit_result = -ENOSPC;
	zassert_ok(comm_rtu_framer_poll(&framer, last + 2344U, collect, NULL));
	zassert_equal(framer.dropped, 1U);
	zassert_equal(framer.frames, 0U);
	emit_result = 0;
	last = feed(4U, last + 2344U, 79U);
	zassert_ok(comm_rtu_framer_poll(&framer, last + 2344U, collect, NULL));
	zassert_equal(framer.frames, 1U);
	zassert_equal(framer.dropped, 1U);
	zassert_equal(count, 2U);
	zassert_equal(captured[1][0], 79U);
}

ZTEST(rtu_framer, test_rtu_bad_arguments_and_backwards_time)
{
	zassert_equal(comm_rtu_framer_byte(NULL, 0U, 0U, collect, NULL), -EINVAL);
	zassert_equal(comm_rtu_framer_byte(&framer, 0U, 0U, NULL, NULL), -EINVAL);
	zassert_equal(comm_rtu_framer_poll(NULL, 0U, collect, NULL), -EINVAL);
	zassert_equal(comm_rtu_framer_poll(&framer, 0U, NULL, NULL), -EINVAL);
	zassert_false(comm_rtu_framer_idle(NULL, 0U));
	zassert_ok(comm_rtu_framer_byte(&framer, 0x55U, 1000U, collect, NULL));
	zassert_equal(comm_rtu_framer_byte(&framer, 0x66U, 999U, collect, NULL), -EINVAL);
	zassert_equal(comm_rtu_framer_poll(&framer, 999U, collect, NULL), -EINVAL);
	zassert_equal(framer.used, 1U);
	zassert_equal(framer.last_us, 1000U);
}

ZTEST_SUITE(rtu_framer, NULL, NULL, before, NULL, NULL);
