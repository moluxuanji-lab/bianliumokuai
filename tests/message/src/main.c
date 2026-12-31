/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <errno.h>
#include <string.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/crc.h>
#include <zephyr/ztest.h>
#include <message.h>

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
