/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <string.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/crc.h>
#include <zephyr/sys/util.h>
#include <comm/rs485_transport.h>

uint8_t comm_rs485_fragment_count(uint16_t length)
{
	if (length > COMM_MAX_PAYLOAD) {
		return 0U;
	}
	return (uint8_t)MAX(1U, DIV_ROUND_UP(length, COMM_RS485_CHUNK));
}

static uint16_t message_crc(const struct comm_message *message, uint8_t count)
{
	uint8_t header[9] = {COMM_PROTOCOL_VERSION, message->flags};

	sys_put_be16(message->id, header + 2U);
	sys_put_be16(0U, header + 4U);
	header[6] = count;
	sys_put_be16(message->length, header + 7U);
	uint16_t crc = crc16_itu_t(0xffffU, header, sizeof(header));

	return crc16_itu_t(crc, message->payload, message->length);
}

int comm_rs485_encode_fragment(const struct comm_message *message, uint8_t destination,
			       uint8_t token, uint8_t sequence, uint8_t *adu,
			       size_t capacity, size_t *written)
{
	int err = comm_message_validate(message);

	if (err != 0) {
		return err;
	}
	if (adu == NULL || written == NULL || destination == 0U || destination > 247U) {
		return -EINVAL;
	}
	uint8_t count = comm_rs485_fragment_count(message->length);

	if (sequence >= count) {
		return -EINVAL;
	}
	size_t offset = (size_t)sequence * COMM_RS485_CHUNK;
	size_t part = MIN(COMM_RS485_CHUNK, message->length - offset);
	size_t length = COMM_RS485_ADU_OVERHEAD + part;

	if (capacity < length) {
		return -ENOSPC;
	}
	adu[0] = destination;
	adu[1] = COMM_RS485_FUNCTION;
	adu[2] = token;
	adu[3] = COMM_PROTOCOL_VERSION;
	adu[4] = message->flags;
	sys_put_be16(message->id, adu + 5U);
	sys_put_be16(sequence, adu + 7U);
	adu[9] = count;
	sys_put_be16(message->length, adu + 10U);
	sys_put_be16(message_crc(message, count), adu + 12U);
	memcpy(adu + 14U, message->payload + offset, part);
	/* Native ANSI helper is Modbus polynomial 0xA001, seed 0xffff, no xorout. */
	sys_put_le16(crc16_ansi(adu, length - 2U), adu + length - 2U);
	*written = length;
	return 0;
}

void comm_rs485_rx_reset(struct comm_rs485_rx *rx)
{
	if (rx != NULL) {
		rx->active = false;
		rx->expected = 0U;
	}
}

bool comm_rs485_rx_expire(struct comm_rs485_rx *rx, int64_t now_ms)
{
	if (rx != NULL && rx->active && now_ms >= rx->started_ms &&
	    now_ms - rx->started_ms >= COMM_RS485_REASSEMBLY_MS) {
		comm_rs485_rx_reset(rx);
		return true;
	}
	return false;
}

static int reject(struct comm_rs485_rx *rx, int error)
{
	comm_rs485_rx_reset(rx);
	return error;
}

int comm_rs485_rx_feed(struct comm_rs485_rx *rx, const uint8_t *adu, size_t length,
		       uint8_t local_address, int64_t now_ms,
		       const struct comm_message **complete)
{
	if (rx == NULL || adu == NULL || complete == NULL ||
	    local_address == 0U || local_address > 247U) {
		return -EINVAL;
	}
	if (length < 2U) {
		return reject(rx, -EMSGSIZE);
	}
	if (adu[0] != local_address || adu[1] != COMM_RS485_FUNCTION) {
		return -ENOMSG;
	}
	if (length < COMM_RS485_ADU_OVERHEAD || length > COMM_RS485_MAX_ADU) {
		return reject(rx, -EMSGSIZE);
	}
	uint16_t sequence = sys_get_be16(adu + 7U);

	if (comm_rs485_rx_expire(rx, now_ms) && sequence != 0U) {
		return -ETIMEDOUT;
	}
	if (crc16_ansi(adu, length - 2U) != sys_get_le16(adu + length - 2U)) {
		return reject(rx, -EBADMSG);
	}
	if (adu[3] != COMM_PROTOCOL_VERSION) {
		return reject(rx, -EPROTONOSUPPORT);
	}
	uint16_t id = sys_get_be16(adu + 5U);
	uint16_t payload_length = sys_get_be16(adu + 10U);
	uint8_t count = adu[9];

	if (payload_length > COMM_MAX_PAYLOAD) {
		return reject(rx, -EMSGSIZE);
	}
	if ((adu[4] & ~COMM_FLAG_ACK_REQUEST) != 0U || (id == 1U && payload_length != 9U) ||
	    count != comm_rs485_fragment_count(payload_length) || sequence >= count) {
		return reject(rx, -EINVAL);
	}
	size_t offset = (size_t)sequence * COMM_RS485_CHUNK;
	size_t part = MIN(COMM_RS485_CHUNK, payload_length - offset);

	if (length != COMM_RS485_ADU_OVERHEAD + part) {
		return reject(rx, -EMSGSIZE);
	}
	if (sequence == 0U) {
		bool duplicate = rx->active && rx->token == adu[2];

		comm_rs485_rx_reset(rx);
		if (duplicate) {
			return -EILSEQ;
		}
		rx->message.id = id;
		rx->message.flags = adu[4];
		rx->message.length = payload_length;
		rx->started_ms = now_ms;
		rx->crc = sys_get_be16(adu + 12U);
		rx->token = adu[2];
		rx->count = count;
		rx->active = true;
	} else if (!rx->active || sequence != rx->expected || rx->token != adu[2] ||
		   rx->message.id != id || rx->message.flags != adu[4] ||
		   rx->message.length != payload_length || rx->count != count ||
		   rx->crc != sys_get_be16(adu + 12U)) {
		return reject(rx, -EILSEQ);
	}
	memcpy(rx->message.payload + offset, adu + 14U, part);
	rx->expected++;
	if (rx->expected < rx->count) {
		return 0;
	}
	comm_rs485_rx_reset(rx);
	if (rx->crc != message_crc(&rx->message, rx->count)) {
		return -EBADMSG;
	}
	*complete = &rx->message;
	return 1;
}
