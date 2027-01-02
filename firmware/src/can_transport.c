/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <errno.h>
#include <string.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/crc.h>
#include <zephyr/sys/util.h>
#include <can_transport.h>

static uint8_t frame_count(uint16_t length)
{
	return (uint8_t)(2U + DIV_ROUND_UP(length, 8U));
}

static uint16_t message_crc(const struct comm_message *message, uint8_t count)
{
	uint8_t header[9] = {COMM_PROTOCOL_VERSION, message->flags};

	sys_put_be16(message->id, &header[2]);
	sys_put_be16(0U, &header[4]);
	header[6] = count;
	sys_put_be16(message->length, &header[7]);
	uint16_t crc = crc16_itu_t(0xffffU, header, sizeof(header));

	return crc16_itu_t(crc, message->payload, message->length);
}

int comm_can_fragment(const struct comm_message *message, uint8_t token,
		      comm_can_emit_t emit, void *user)
{
	int err = comm_message_validate(message);
	uint8_t data[8] = {0};

	if (err != 0) {
		return err;
	}
	if (emit == NULL) {
		return -EINVAL;
	}
	uint8_t count = frame_count(message->length);

	data[0] = COMM_PROTOCOL_VERSION;
	data[1] = message->flags;
	sys_put_be16(message->id, &data[2]);
	sys_put_be16(message->length, &data[4]);
	data[6] = count;
	data[7] = token;
	err = emit(0U, data, user);
	if (err != 0) {
		return err;
	}
	memset(data, 0, sizeof(data));
	sys_put_be16(message_crc(message, count), data);
	data[2] = token;
	err = emit(1U, data, user);
	for (uint8_t seq = 2U; err == 0 && seq < count; seq++) {
		size_t offset = (size_t)(seq - 2U) * 8U;
		size_t length = MIN(8U, message->length - offset);

		memset(data, 0, sizeof(data));
		memcpy(data, &message->payload[offset], length);
		err = emit(seq, data, user);
	}
	return err;
}

void comm_can_rx_reset(struct comm_can_rx *rx)
{
	if (rx != NULL) {
		rx->active = false;
		rx->expected = 0U;
	}
}

bool comm_can_rx_expire(struct comm_can_rx *rx, uint64_t now_ms)
{
	if (rx != NULL && rx->active && now_ms >= rx->started_ms &&
	    now_ms - rx->started_ms >= COMM_CAN_REASSEMBLY_MS) {
		comm_can_rx_reset(rx);
		return true;
	}
	return false;
}

static int reject(struct comm_can_rx *rx, int error)
{
	comm_can_rx_reset(rx);
	return error;
}

int comm_can_rx_feed(struct comm_can_rx *rx, uint8_t sequence, const uint8_t data[8],
		     uint8_t dlc, uint64_t now_ms, struct comm_message *complete)
{
	if (rx == NULL || data == NULL || complete == NULL) {
		return -EINVAL;
	}
	if (dlc != 8U || sequence >= COMM_CAN_MAX_FRAMES) {
		return reject(rx, -EINVAL);
	}
	if (comm_can_rx_expire(rx, now_ms) && sequence != 0U) {
		return -ETIMEDOUT;
	}
	if (sequence == 0U) {
		bool duplicate = rx->active && rx->token == data[7];

		comm_can_rx_reset(rx);
		if (duplicate) {
			return -EILSEQ;
		}
		rx->message.id = sys_get_be16(&data[2]);
		rx->message.flags = data[1];
		rx->message.length = sys_get_be16(&data[4]);
		int err = comm_message_validate(&rx->message);

		if (data[0] != COMM_PROTOCOL_VERSION || err != 0 ||
		    data[6] != frame_count(rx->message.length)) {
			return -EINVAL;
		}
		rx->count = data[6];
		rx->token = data[7];
		rx->started_ms = now_ms;
		rx->expected = 1U;
		rx->active = true;
		return 0;
	}
	if (!rx->active || sequence != rx->expected) {
		return reject(rx, -EILSEQ);
	}
	if (sequence == 1U) {
		if (data[2] != rx->token) {
			return reject(rx, -EILSEQ);
		}
		for (size_t i = 3U; i < 8U; i++) {
			if (data[i] != 0U) {
				return reject(rx, -EINVAL);
			}
		}
		rx->crc = sys_get_be16(data);
	} else {
		size_t offset = (size_t)(sequence - 2U) * 8U;
		size_t length = MIN(8U, rx->message.length - offset);

		for (size_t i = length; i < 8U; i++) {
			if (data[i] != 0U) {
				return reject(rx, -EINVAL);
			}
		}
		memcpy(&rx->message.payload[offset], data, length);
	}
	rx->expected++;
	if (rx->expected != rx->count) {
		return 0;
	}
	comm_can_rx_reset(rx);
	if (rx->crc != message_crc(&rx->message, rx->count)) {
		return -EBADMSG;
	}
	memset(complete, 0, sizeof(*complete));
	complete->id = rx->message.id;
	complete->length = rx->message.length;
	complete->flags = rx->message.flags;
	memcpy(complete->payload, rx->message.payload, rx->message.length);
	return 1;
}
