/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <string.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/ztest.h>
#include <comm/can_transport.h>

struct packet {
	uint8_t sequence;
	uint8_t data[8];
};

static struct packet packets[COMM_CAN_MAX_FRAMES];
static size_t count;

static int collect(uint8_t sequence, const uint8_t data[8], void *user)
{
	ARG_UNUSED(user);
	zassert_true(count < ARRAY_SIZE(packets));
	packets[count].sequence = sequence;
	memcpy(packets[count++].data, data, 8U);
	return 0;
}

static struct comm_message message(uint16_t length)
{
	struct comm_message msg = {.id = 0x1234U, .length = length, .flags = 1};

	for (size_t i = 0U; i < length; i++) {
		msg.payload[i] = (uint8_t)(i * 7U);
	}
	return msg;
}

static void prepare(uint16_t length)
{
	struct comm_message msg = message(length);

	count = 0U;
	zassert_ok(comm_can_fragment(&msg, 0xa5U, collect, NULL));
}

static int feed(struct comm_can_rx *rx, size_t index, uint64_t time,
		struct comm_message *output)
{
	return comm_can_rx_feed(rx, packets[index].sequence, packets[index].data,
				8U, time, output);
}

ZTEST(can_codec, test_boundary_lengths)
{
	static const uint16_t lengths[] = {0, 1, 8, 9, 1024};
	struct comm_can_rx rx = {0};
	struct comm_message output;

	for (size_t i = 0U; i < ARRAY_SIZE(lengths); i++) {
		prepare(lengths[i]);
		struct comm_message expected = message(lengths[i]);

		zassert_equal(count, 2U + DIV_ROUND_UP(lengths[i], 8U));
		for (size_t n = 0U; n < count; n++) {
			zassert_equal(feed(&rx, n, n, &output), n + 1U == count ? 1 : 0);
		}
		zassert_equal(output.id, expected.id);
		zassert_equal(output.length, expected.length);
		zassert_equal(output.flags, expected.flags);
		zassert_mem_equal(output.payload, expected.payload, expected.length);
		zassert_false(rx.active);
	}
}

ZTEST(can_codec, test_independent_wire_vector)
{
	struct comm_message msg = {.id = 0x1234U, .length = 4, .flags = 1,
		.payload = {0x00, 0x7f, 0x80, 0xff}};
	static const uint8_t a[8] = {1, 1, 0x12, 0x34, 0, 4, 3, 0xa5};

	count = 0;
	zassert_ok(comm_can_fragment(&msg, 0xa5U, collect, NULL));
	zassert_equal(count, 3U);
	zassert_mem_equal(packets[0].data, a, 8U);
	/* Expected CRC is supplied independently from binascii.crc_hqx. */
	zassert_equal(sys_get_be16(packets[1].data), 0x3befU);
	zassert_equal(packets[1].data[2], 0xa5U);
	zassert_mem_equal(packets[2].data, msg.payload, 4U);
	zassert_equal(packets[2].data[7], 0U);
}

ZTEST(can_codec, test_invalid_header_fields)
{
	struct comm_can_rx rx = {0};
	struct comm_message output;

	prepare(9U);
	packets[0].data[0] = 2U;
	zassert_equal(feed(&rx, 0, 0, &output), -EINVAL);
	prepare(9U);
	packets[0].data[1] = 2U;
	zassert_equal(feed(&rx, 0, 0, &output), -EINVAL);
	prepare(9U);
	sys_put_be16(1025U, &packets[0].data[4]);
	zassert_equal(feed(&rx, 0, 0, &output), -EINVAL);
	prepare(9U);
	packets[0].data[6]++;
	zassert_equal(feed(&rx, 0, 0, &output), -EINVAL);
	zassert_false(rx.active);
}

ZTEST(can_codec, test_missing_duplicate_and_out_of_order)
{
	struct comm_can_rx rx = {0};
	struct comm_message output;

	prepare(17U);
	zassert_ok(feed(&rx, 0, 0, &output));
	zassert_equal(feed(&rx, 2, 1, &output), -EILSEQ);
	zassert_false(rx.active);
	zassert_ok(feed(&rx, 0, 2, &output));
	zassert_ok(feed(&rx, 1, 3, &output));
	zassert_ok(feed(&rx, 2, 4, &output));
	zassert_equal(feed(&rx, 2, 5, &output), -EILSEQ);
	zassert_equal(feed(&rx, 3, 6, &output), -EILSEQ);
	zassert_ok(feed(&rx, 0, 7, &output));
	zassert_equal(feed(&rx, 0, 8, &output), -EILSEQ);
	zassert_false(rx.active);
}

ZTEST(can_codec, test_header_b_token_and_reserved_bytes)
{
	struct comm_can_rx rx = {0};
	struct comm_message output;

	prepare(8U);
	zassert_ok(feed(&rx, 0, 0, &output));
	packets[1].data[2]++;
	zassert_equal(feed(&rx, 1, 1, &output), -EILSEQ);
	prepare(8U);
	zassert_ok(feed(&rx, 0, 2, &output));
	packets[1].data[7] = 1U;
	zassert_equal(feed(&rx, 1, 3, &output), -EINVAL);
}

ZTEST(can_codec, test_crc_and_padding_errors_leave_output_unchanged)
{
	struct comm_can_rx rx = {0};
	struct comm_message output;
	struct comm_message original;

	memset(&output, 0xa5, sizeof(output));
	original = output;
	prepare(1U);
	zassert_ok(feed(&rx, 0, 0, &output));
	zassert_ok(feed(&rx, 1, 1, &output));
	packets[2].data[0] ^= 1U;
	zassert_equal(feed(&rx, 2, 2, &output), -EBADMSG);
	zassert_mem_equal(&output, &original, sizeof(output));
	prepare(1U);
	zassert_ok(feed(&rx, 0, 3, &output));
	zassert_ok(feed(&rx, 1, 4, &output));
	packets[2].data[7] = 1U;
	zassert_equal(feed(&rx, 2, 5, &output), -EINVAL);
}

ZTEST(can_codec, test_absolute_timeout_does_not_extend)
{
	struct comm_can_rx rx = {0};
	struct comm_message output;

	prepare(9U);
	zassert_ok(feed(&rx, 0, 100, &output));
	zassert_ok(feed(&rx, 1, 600, &output));
	zassert_ok(feed(&rx, 2, 1099, &output));
	zassert_equal(feed(&rx, 3, 1100, &output), -ETIMEDOUT);
	zassert_false(rx.active);
	zassert_false(comm_can_rx_expire(&rx, 1200));
	zassert_ok(feed(&rx, 0, 2000, &output));
	zassert_true(comm_can_rx_expire(&rx, 3000));
}

ZTEST(can_codec, test_new_header_recovers_incomplete_message)
{
	struct comm_can_rx rx = {0};
	struct comm_message output;

	prepare(1U);
	zassert_ok(feed(&rx, 0, 0, &output));
	packets[0].data[7]++;
	packets[1].data[2]++;
	zassert_ok(feed(&rx, 0, 1, &output));
	zassert_ok(feed(&rx, 1, 2, &output));
	zassert_equal(feed(&rx, 2, 3, &output), 1);
	zassert_equal(feed(&rx, 1, 4, &output), -EILSEQ);
}

static int fail_emit(uint8_t sequence, const uint8_t data[8], void *user)
{
	ARG_UNUSED(sequence);
	ARG_UNUSED(data);
	(*(size_t *)user)++;
	return -EIO;
}

ZTEST(can_codec, test_invalid_arguments_and_emit_failure)
{
	struct comm_can_rx rx = {0};
	struct comm_message msg = message(1U);
	struct comm_message output;
	size_t emitted = 0;

	zassert_equal(comm_can_fragment(NULL, 0, collect, NULL), -EINVAL);
	zassert_equal(comm_can_fragment(&msg, 0, NULL, NULL), -EINVAL);
	zassert_equal(comm_can_fragment(&msg, 0, fail_emit, &emitted), -EIO);
	zassert_equal(emitted, 1U);
	prepare(1U);
	zassert_equal(comm_can_rx_feed(NULL, 0, packets[0].data, 8, 0, &output), -EINVAL);
	zassert_equal(comm_can_rx_feed(&rx, 0, NULL, 8, 0, &output), -EINVAL);
	zassert_equal(comm_can_rx_feed(&rx, 0, packets[0].data, 8, 0, NULL), -EINVAL);
	zassert_equal(comm_can_rx_feed(&rx, 0, packets[0].data, 7, 0, &output), -EINVAL);
	zassert_equal(comm_can_rx_feed(&rx, 130, packets[0].data, 8, 0, &output), -EINVAL);
}

ZTEST_SUITE(can_codec, NULL, NULL, NULL, NULL, NULL);
