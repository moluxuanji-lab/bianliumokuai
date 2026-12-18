/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <string.h>
#include <zephyr/ztest.h>
#include <comm/stream.h>

static struct comm_stream stream;
static struct comm_message expected, received[4];
static uint8_t wire[COMM_MAX_WIRE_SIZE], joined[COMM_MAX_WIRE_SIZE * 2];
static size_t wire_length, count;
static int rejection;

static int collect(const struct comm_message *message, void *user)
{
	ARG_UNUSED(user);
	zassert_true(count < ARRAY_SIZE(received));
	received[count++] = *message;
	return rejection;
}

static void prepare(size_t length)
{
	comm_stream_init(&stream);
	count = 0U;
	rejection = 0;
	memset(&expected, 0, sizeof(expected));
	expected.id = 0x1234U;
	expected.flags = 1U;
	expected.length = length;
	for (size_t i = 0; i < length; i++) { expected.payload[i] = (uint8_t)i; }
	zassert_ok(comm_message_encode(&expected, wire, sizeof(wire), &wire_length));
}

static void check(void)
{
	zassert_equal(count, 1U);
	zassert_equal(received[0].id, expected.id);
	zassert_equal(received[0].length, expected.length);
	zassert_equal(received[0].flags, expected.flags);
	zassert_mem_equal(received[0].payload, expected.payload, expected.length);
}

ZTEST(stream, test_stream_zero_one_max)
{
	const size_t sizes[] = {0U, 1U, 1024U};
	for (size_t i = 0; i < ARRAY_SIZE(sizes); i++) {
		prepare(sizes[i]);
		zassert_ok(comm_stream_feed(&stream, wire, wire_length, 0, collect, NULL));
		check();
		zassert_equal(stream.used, 0U);
	}
}

ZTEST(stream, test_stream_every_split)
{
	prepare(1024U);
	for (size_t split = 0U; split <= wire_length; split++) {
		comm_stream_init(&stream); count = 0U;
		zassert_ok(comm_stream_feed(&stream, wire, split, 0, collect, NULL));
		zassert_ok(comm_stream_feed(&stream, wire + split, wire_length - split,
					    1, collect, NULL));
		check();
	}
}

ZTEST(stream, test_stream_one_byte_and_64_byte_chunks)
{
	for (size_t chunk = 1U; chunk <= 64U; chunk += 63U) {
		prepare(1024U);
		for (size_t offset = 0U; offset < wire_length; offset += chunk) {
			zassert_ok(comm_stream_feed(&stream, wire + offset,
				MIN(chunk, wire_length - offset), 2, collect, NULL));
		}
		check();
	}
}

ZTEST(stream, test_stream_coalesced_frames)
{
	prepare(1024U);
	memcpy(joined, wire, wire_length); memcpy(joined + wire_length, wire, wire_length);
	zassert_ok(comm_stream_feed(&stream, joined, 2U * wire_length, 0, collect, NULL));
	zassert_equal(count, 2U);
	zassert_equal(stream.messages, 2U);
	zassert_mem_equal(received[1].payload, expected.payload, expected.length);
}

ZTEST(stream, test_stream_garbage_prefix)
{
	prepare(1U);
	memset(joined, 0xff, 37U); memcpy(joined + 37U, wire, wire_length);
	zassert_ok(comm_stream_feed(&stream, joined, 37U + wire_length, 0, collect, NULL));
	check(); zassert_equal(stream.invalid, 37U);
}

ZTEST(stream, test_stream_crc_error_and_recovery)
{
	prepare(1U); wire[9] ^= 1U;
	zassert_ok(comm_stream_feed(&stream, wire, wire_length, 0, collect, NULL));
	zassert_equal(count, 0U); zassert_equal(stream.crc_errors, 1U);
	comm_stream_expire(&stream, 200);
	wire[9] ^= 1U;
	zassert_ok(comm_stream_feed(&stream, wire, wire_length, 201, collect, NULL)); check();
}

ZTEST(stream, test_stream_invalid_headers)
{
	const size_t offsets[] = {0U, 1U, 4U, 6U, 7U};
	for (size_t i = 0U; i < ARRAY_SIZE(offsets); i++) {
		prepare(0U); wire[offsets[i]] = 0xff;
		zassert_ok(comm_stream_feed(&stream, wire, wire_length, 0, collect, NULL));
		zassert_equal(count, 0U); zassert_true(stream.invalid > 0U);
		zassert_true(stream.used < COMM_HEADER_SIZE);
	}
}

ZTEST(stream, test_stream_absolute_timeout)
{
	prepare(1U);
	zassert_ok(comm_stream_feed(&stream, wire, 5U, 10, collect, NULL));
	zassert_ok(comm_stream_feed(&stream, wire + 5U, 3U, 209, collect, NULL));
	comm_stream_expire(&stream, 210);
	zassert_equal(stream.timeouts, 1U); zassert_equal(stream.used, 0U);
	zassert_ok(comm_stream_feed(&stream, wire, wire_length, 211, collect, NULL)); check();
}

ZTEST(stream, test_stream_reset_drops_tail)
{
	prepare(1U);
	zassert_ok(comm_stream_feed(&stream, wire, 8U, 0, collect, NULL));
	comm_stream_reset(&stream);
	zassert_ok(comm_stream_feed(&stream, wire, wire_length, 1, collect, NULL)); check();
}

ZTEST(stream, test_stream_rejected_message_does_not_block_next)
{
	prepare(1U); rejection = -ENOSPC;
	zassert_ok(comm_stream_feed(&stream, wire, wire_length, 0, collect, NULL));
	rejection = 0;
	zassert_ok(comm_stream_feed(&stream, wire, wire_length, 1, collect, NULL));
	zassert_equal(stream.rejected, 1U); zassert_equal(stream.messages, 1U);
	zassert_equal(count, 2U);
}

ZTEST(stream, test_stream_bad_arguments)
{
	prepare(0U);
	zassert_equal(comm_stream_feed(NULL, wire, wire_length, 0, collect, NULL), -EINVAL);
	zassert_equal(comm_stream_feed(&stream, NULL, 1, 0, collect, NULL), -EINVAL);
	zassert_equal(comm_stream_feed(&stream, wire, wire_length, 0, NULL, NULL), -EINVAL);
	zassert_ok(comm_stream_feed(&stream, NULL, 0, 0, collect, NULL));
}

ZTEST_SUITE(stream, NULL, NULL, NULL, NULL, NULL);
