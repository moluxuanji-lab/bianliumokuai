/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <errno.h>
#include <string.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/crc.h>
#include <message.h>

int comm_message_validate(const struct comm_message *message)
{
	if (message == NULL) {
		return -EINVAL;
	}
	if (message->length > COMM_MAX_PAYLOAD) {
		return -EMSGSIZE;
	}
	if ((message->flags & ~COMM_FLAG_ACK_REQUEST) != 0U) {
		return -EINVAL;
	}
	if (message->id == 1U && message->length != 9U) {
		return -EINVAL;
	}
	return 0;
}

static uint16_t frame_crc(const uint8_t *wire, size_t payload_length)
{
	/* crc16_ccitt() reflects bits; CCITT-FALSE requires crc16_itu_t(). */
	uint16_t crc = crc16_itu_t(0xffffU, wire, 9U);

	return crc16_itu_t(crc, &wire[COMM_HEADER_SIZE], payload_length);
}

int comm_message_encode(const struct comm_message *message, uint8_t *wire,
			size_t capacity, size_t *written)
{
	int err = comm_message_validate(message);

	if (err != 0) {
		return err;
	}
	if (wire == NULL || written == NULL) {
		return -EINVAL;
	}
	if (capacity < COMM_HEADER_SIZE + message->length) {
		return -ENOSPC;
	}
	wire[0] = COMM_PROTOCOL_VERSION;
	wire[1] = message->flags;
	sys_put_be16(message->id, &wire[2]);
	sys_put_be16(0U, &wire[4]);
	wire[6] = 1U;
	sys_put_be16(message->length, &wire[7]);
	memcpy(&wire[COMM_HEADER_SIZE], message->payload, message->length);
	sys_put_be16(frame_crc(wire, message->length), &wire[9]);
	*written = COMM_HEADER_SIZE + message->length;
	return 0;
}

int comm_message_decode(const uint8_t *wire, size_t length, struct comm_message *message)
{
	uint16_t payload_length;
	uint16_t sequence;

	if (wire == NULL || message == NULL) {
		return -EINVAL;
	}
	if (length < COMM_HEADER_SIZE || length > COMM_MAX_WIRE_SIZE) {
		return -EMSGSIZE;
	}
	if (wire[0] != COMM_PROTOCOL_VERSION) {
		return -EPROTONOSUPPORT;
	}
	if ((wire[1] & ~COMM_FLAG_ACK_REQUEST) != 0U) {
		return -EINVAL;
	}
	payload_length = sys_get_be16(&wire[7]);
	if (payload_length > COMM_MAX_PAYLOAD || length != COMM_HEADER_SIZE + payload_length) {
		return -EMSGSIZE;
	}
	sequence = sys_get_be16(&wire[4]);
	if (wire[6] == 0U || sequence >= wire[6]) {
		return -EINVAL;
	}
	if (sequence != 0U || wire[6] != 1U) {
		return -ENOTSUP;
	}
	if (frame_crc(wire, payload_length) != sys_get_be16(&wire[9])) {
		return -EBADMSG;
	}
	if (sys_get_be16(&wire[2]) == 1U && payload_length != 9U) {
		return -EINVAL;
	}
	memset(message, 0, sizeof(*message));
	message->id = sys_get_be16(&wire[2]);
	message->flags = wire[1];
	message->length = payload_length;
	memcpy(message->payload, &wire[COMM_HEADER_SIZE], payload_length);
	return 0;
}
