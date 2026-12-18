/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <string.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/crc.h>
#include <zephyr/ztest.h>
#include <comm/rs485_transport.h>

static struct comm_message expected;
static uint8_t adus[5][COMM_RS485_MAX_ADU];
static size_t lengths[5];
static uint8_t count;

static void encode_prepared(uint8_t token)
{
	count = comm_rs485_fragment_count(expected.length);
	for (uint8_t i = 0U; i < count; i++) {
		zassert_ok(comm_rs485_encode_fragment(&expected, 2U, token, i, adus[i],
						     sizeof(adus[i]), &lengths[i]));
	}
}

static void prepare(uint16_t length)
{
	memset(&expected, 0, sizeof(expected));
	expected.id = 0x1234U;
	expected.flags = 1U;
	expected.length = length;
	for (size_t i = 0U; i < length; i++) {
		expected.payload[i] = (uint8_t)(i * 7U);
	}
	encode_prepared(0xa5U);
}

static int feed(struct comm_rs485_rx *rx, size_t index, int64_t time,
		const struct comm_message **output)
{
	return comm_rs485_rx_feed(rx, adus[index], lengths[index], 2U, time, output);
}

static void repair_crc(size_t index)
{
	sys_put_le16(crc16_ansi(adus[index], lengths[index] - 2U),
		     adus[index] + lengths[index] - 2U);
}

static void equal(const struct comm_message *message)
{
	zassert_not_null(message);
	zassert_equal(message->id, expected.id);
	zassert_equal(message->flags, expected.flags);
	zassert_equal(message->length, expected.length);
	zassert_mem_equal(message->payload, expected.payload, expected.length);
}

ZTEST(rs485_codec, test_rs485_boundary_lengths)
{
	const uint16_t sizes[] = {0U, 1U, 239U, 240U, 241U, 479U, 480U, 481U, 1024U};
	const uint8_t counts[] = {1U, 1U, 1U, 1U, 2U, 2U, 2U, 3U, 5U};

	for (size_t n = 0U; n < ARRAY_SIZE(sizes); n++) {
		struct comm_rs485_rx rx = {0};
		const struct comm_message *output = &expected;

		prepare(sizes[n]);
		zassert_equal(count, counts[n]);
		for (uint8_t i = 0U; i < count; i++) {
			zassert_equal(feed(&rx, i, 10 + i * 20, &output), i + 1U == count ? 1 : 0);
			zassert_true(lengths[i] <= COMM_RS485_MAX_ADU);
			zassert_equal(sys_get_be16(adus[i] + 7U), i);
			zassert_equal(adus[i][9], count);
			zassert_equal(sys_get_be16(adus[i] + 10U), sizes[n]);
			if (i + 1U != count) {
				zassert_equal(output, &expected, "partial feed changed output pointer");
			}
		}
		zassert_equal(output, &rx.message);
		zassert_false(rx.active);
		equal(output);
	}
}

ZTEST(rs485_codec, test_rs485_independent_crc_and_adu_golden_vector)
{
	/* Modbus vector and full ADU generated independently with bitwise Python CRC. */
	static const uint8_t vector[] = {
		0x02, 0x64, 0xa5, 0x01, 0x01, 0x12, 0x34, 0x00, 0x00, 0x01,
		0x00, 0x04, 0x5b, 0x0c, 0x00, 0x7f, 0x80, 0xff, 0x0d, 0x16,
	};
	struct comm_rs485_rx rx = {0};
	const struct comm_message *output = NULL;

	zassert_equal(crc16_ansi((const uint8_t *)"123456789", 9U), 0x4b37U);
	zassert_equal(crc16_itu_t(0xffffU, (const uint8_t *)"123456789", 9U), 0x29b1U);
	prepare(4U);
	expected.payload[0] = 0x00U; expected.payload[1] = 0x7fU;
	expected.payload[2] = 0x80U; expected.payload[3] = 0xffU;
	encode_prepared(0xa5U);
	zassert_equal(lengths[0], sizeof(vector));
	zassert_mem_equal(adus[0], vector, sizeof(vector));
	zassert_equal(comm_rs485_rx_feed(&rx, vector, sizeof(vector), 2U, 0, &output), 1);
	equal(output);
}

ZTEST(rs485_codec, test_rs485_full_payload_uses_five_adus_and_logical_total)
{
	prepare(1024U);
	zassert_equal(count, 5U);
	for (size_t i = 0U; i < 4U; i++) {
		zassert_equal(lengths[i], 256U);
	}
	zassert_equal(lengths[4], 80U);
	for (size_t i = 0U; i < count; i++) {
		/* CRC includes normalized total=5; canonical total=1 would differ. */
		zassert_equal(sys_get_be16(adus[i] + 12U), 0x6e7aU);
	}
}

ZTEST(rs485_codec, test_rs485_truncated_oversized_and_wrong_exact_length)
{
	const size_t truncated[] = {0U, 1U, 2U, 15U};
	struct comm_rs485_rx rx = {0};
	const struct comm_message *output = &expected;
	uint8_t oversized[257] = {2U, COMM_RS485_FUNCTION};

	prepare(1U);
	for (size_t i = 0U; i < ARRAY_SIZE(truncated); i++) {
		zassert_equal(comm_rs485_rx_feed(&rx, adus[0], truncated[i], 2U, 0, &output),
			      -EMSGSIZE);
	}
	zassert_equal(comm_rs485_rx_feed(&rx, oversized, sizeof(oversized), 2U, 0, &output),
		      -EMSGSIZE);
	/* A valid outer CRC cannot excuse an extra/missing fragment payload byte. */
	lengths[0]--;
	repair_crc(0U);
	zassert_equal(feed(&rx, 0U, 0, &output), -EMSGSIZE);
	zassert_equal(output, &expected);
	zassert_false(rx.active);
}

ZTEST(rs485_codec, test_rs485_invalid_header_fields)
{
	const uint8_t offsets[] = {3U, 4U, 7U, 9U, 10U};
	const int errors[] = {-EPROTONOSUPPORT, -EINVAL, -EINVAL, -EINVAL, -EMSGSIZE};

	for (size_t i = 0U; i < ARRAY_SIZE(offsets); i++) {
		struct comm_rs485_rx rx = {0};
		const struct comm_message *output = &expected;

		prepare(1U);
		adus[0][offsets[i]] = 0xffU;
		repair_crc(0U);
		zassert_equal(feed(&rx, 0U, 0, &output), errors[i]);
		zassert_equal(output, &expected);
		zassert_false(rx.active);
	}
	prepare(1U);
	sys_put_be16(1U, adus[0] + 5U);
	repair_crc(0U);
	struct comm_rs485_rx rx = {0};
	const struct comm_message *output = &expected;

	zassert_equal(feed(&rx, 0U, 0, &output), -EINVAL, "invalid time message length");
}

ZTEST(rs485_codec, test_rs485_outer_and_logical_crc_errors_then_recovery)
{
	struct comm_rs485_rx rx = {0};
	const struct comm_message *output = &expected;

	prepare(1U);
	adus[0][14] ^= 1U;
	zassert_equal(feed(&rx, 0U, 0, &output), -EBADMSG);
	zassert_equal(output, &expected);
	prepare(1U);
	adus[0][12] ^= 1U;
	repair_crc(0U);
	zassert_equal(feed(&rx, 0U, 1, &output), -EBADMSG);
	zassert_equal(output, &expected);
	prepare(1U);
	zassert_equal(feed(&rx, 0U, 2, &output), 1);
	equal(output);
}

ZTEST(rs485_codec, test_rs485_complete_payload_crc_is_not_only_adu_crc)
{
	struct comm_rs485_rx rx = {0};
	const struct comm_message *output = &expected;

	prepare(1024U);
	for (size_t i = 0U; i < 4U; i++) {
		zassert_equal(feed(&rx, i, i * 20, &output), 0);
	}
	adus[4][14] ^= 1U;
	repair_crc(4U);
	zassert_equal(feed(&rx, 4U, 80, &output), -EBADMSG);
	zassert_equal(output, &expected);
	zassert_false(rx.active);
}

ZTEST(rs485_codec, test_rs485_sequence_missing_duplicate_and_out_of_order)
{
	struct comm_rs485_rx rx = {0};
	const struct comm_message *output = &expected;

	prepare(1024U);
	zassert_equal(feed(&rx, 1U, 0, &output), -EILSEQ);
	zassert_equal(feed(&rx, 0U, 1, &output), 0);
	zassert_equal(feed(&rx, 2U, 2, &output), -EILSEQ);
	zassert_false(rx.active);
	zassert_equal(feed(&rx, 0U, 3, &output), 0);
	zassert_equal(feed(&rx, 1U, 4, &output), 0);
	zassert_equal(feed(&rx, 1U, 5, &output), -EILSEQ);
	zassert_false(rx.active);
	zassert_equal(output, &expected);
}

ZTEST(rs485_codec, test_rs485_active_duplicate_start_and_new_token_restart)
{
	struct comm_rs485_rx rx = {0};
	const struct comm_message *output = &expected;

	prepare(1024U);
	zassert_equal(feed(&rx, 0U, 0, &output), 0);
	zassert_equal(feed(&rx, 0U, 1, &output), -EILSEQ);
	zassert_false(rx.active);
	zassert_equal(feed(&rx, 0U, 2, &output), 0);
	encode_prepared(0xa6U);
	zassert_equal(feed(&rx, 0U, 10, &output), 0);
	zassert_equal(rx.started_ms, 10);
	for (size_t i = 1U; i < count; i++) {
		zassert_equal(feed(&rx, i, 10 + i, &output), i + 1U == count ? 1 : 0);
	}
	equal(output);
}

ZTEST(rs485_codec, test_rs485_fragment_metadata_must_remain_stable)
{
	const uint8_t offsets[] = {2U, 4U, 5U, 9U, 11U, 12U};

	for (size_t i = 0U; i < ARRAY_SIZE(offsets); i++) {
		struct comm_rs485_rx rx = {0};
		const struct comm_message *output = &expected;

		prepare(500U);
		zassert_equal(feed(&rx, 0U, 0, &output), 0);
		adus[1][offsets[i]] ^= 1U;
		repair_crc(1U);
		zassert_true(feed(&rx, 1U, 1, &output) < 0);
		zassert_false(rx.active);
		zassert_equal(output, &expected);
	}
}

ZTEST(rs485_codec, test_rs485_absolute_timeout_and_fresh_start)
{
	struct comm_rs485_rx rx = {0};
	const struct comm_message *output = &expected;

	prepare(1024U);
	zassert_equal(feed(&rx, 0U, 100, &output), 0);
	zassert_false(comm_rs485_rx_expire(&rx, 99));
	zassert_equal(feed(&rx, 1U, 2099, &output), 0);
	zassert_equal(feed(&rx, 2U, 2100, &output), -ETIMEDOUT);
	zassert_false(rx.active);
	zassert_equal(feed(&rx, 0U, 2101, &output), 0);
	for (size_t i = 1U; i < count; i++) {
		zassert_equal(feed(&rx, i, 2101 + i, &output), i + 1U == count ? 1 : 0);
	}
	equal(output);
	zassert_equal(feed(&rx, 0U, 3000, &output), 0);
	zassert_false(comm_rs485_rx_expire(&rx, 4999));
	zassert_true(comm_rs485_rx_expire(&rx, 5000));
	zassert_false(comm_rs485_rx_expire(&rx, 5001));
}

ZTEST(rs485_codec, test_rs485_foreign_address_and_function_preserve_partial)
{
	struct comm_rs485_rx rx = {0};
	const struct comm_message *output = &expected;
	uint8_t foreign[] = {1U, COMM_RS485_FUNCTION, 0U, 0U};

	prepare(241U);
	zassert_equal(feed(&rx, 0U, 100, &output), 0);
	zassert_equal(comm_rs485_rx_feed(&rx, foreign, sizeof(foreign), 2U, 500, &output),
		      -ENOMSG);
	foreign[0] = 2U; foreign[1] = 3U;
	zassert_equal(comm_rs485_rx_feed(&rx, foreign, sizeof(foreign), 2U, 2000, &output),
		      -ENOMSG);
	zassert_true(rx.active);
	zassert_equal(rx.expected, 1U);
	zassert_equal(rx.started_ms, 100);
	zassert_equal(output, &expected);
	zassert_equal(feed(&rx, 1U, 2099, &output), 1);
	equal(output);
	zassert_equal(feed(&rx, 0U, 3000, &output), 0);
	zassert_equal(comm_rs485_rx_feed(&rx, foreign, sizeof(foreign), 2U, 4900, &output),
		      -ENOMSG);
	zassert_equal(feed(&rx, 1U, 5000, &output), -ETIMEDOUT, "foreign traffic extended deadline");
}

ZTEST(rs485_codec, test_rs485_reset_and_bad_arguments)
{
	struct comm_rs485_rx rx = {0};
	const struct comm_message *output = &expected;
	size_t written = 99U;

	prepare(241U);
	zassert_equal(feed(&rx, 0U, 0, &output), 0);
	comm_rs485_rx_reset(&rx);
	zassert_equal(feed(&rx, 1U, 1, &output), -EILSEQ);
	comm_rs485_rx_reset(NULL);
	zassert_false(comm_rs485_rx_expire(NULL, 0));
	zassert_equal(comm_rs485_rx_feed(NULL, adus[0], lengths[0], 2U, 0, &output), -EINVAL);
	zassert_equal(comm_rs485_rx_feed(&rx, NULL, 1U, 2U, 0, &output), -EINVAL);
	zassert_equal(comm_rs485_rx_feed(&rx, adus[0], lengths[0], 0U, 0, &output), -EINVAL);
	zassert_equal(comm_rs485_rx_feed(&rx, adus[0], lengths[0], 248U, 0, &output), -EINVAL);
	zassert_equal(comm_rs485_rx_feed(&rx, adus[0], lengths[0], 2U, 0, NULL), -EINVAL);
	zassert_equal(comm_rs485_encode_fragment(NULL, 2U, 0U, 0U, adus[0], 256U, &written), -EINVAL);
	zassert_equal(comm_rs485_encode_fragment(&expected, 0U, 0U, 0U, adus[0], 256U, &written), -EINVAL);
	zassert_equal(comm_rs485_encode_fragment(&expected, 248U, 0U, 0U, adus[0], 256U, &written), -EINVAL);
	zassert_equal(comm_rs485_encode_fragment(&expected, 2U, 0U, count, adus[0], 256U, &written), -EINVAL);
	zassert_equal(comm_rs485_encode_fragment(&expected, 2U, 0U, 0U, NULL, 256U, &written), -EINVAL);
	zassert_equal(comm_rs485_encode_fragment(&expected, 2U, 0U, 0U, adus[0], 256U, NULL), -EINVAL);
	zassert_equal(comm_rs485_encode_fragment(&expected, 2U, 0U, 0U, adus[0], 255U, &written), -ENOSPC);
	zassert_equal(written, 99U);
	expected.length = 1025U;
	zassert_equal(comm_rs485_fragment_count(expected.length), 0U);
	zassert_equal(comm_rs485_encode_fragment(&expected, 2U, 0U, 0U, adus[0], 256U, &written), -EMSGSIZE);
}

ZTEST_SUITE(rs485_codec, NULL, NULL, NULL, NULL, NULL);
