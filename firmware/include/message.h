/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef BIANLIU_COMM_MESSAGE_H_
#define BIANLIU_COMM_MESSAGE_H_

#include <stddef.h>
#include <stdint.h>

#define COMM_HEADER_SIZE 11U
#define COMM_MAX_PAYLOAD 1024U
#define COMM_MAX_WIRE_SIZE (COMM_HEADER_SIZE + COMM_MAX_PAYLOAD)
#define COMM_PROTOCOL_VERSION 1U
#define COMM_FLAG_ACK_REQUEST 1U
#define COMM_FIRST_BUSINESS_ID 0x0100U

/* Host representation; never cast a wire buffer to this type. */
struct comm_message {
	uint16_t id;
	uint16_t length;
	uint8_t flags;
	uint8_t payload[COMM_MAX_PAYLOAD];
};

/** Validate a complete message. Returns 0, -EINVAL or -EMSGSIZE. */
int comm_message_validate(const struct comm_message *message);

/** Encode a complete message (sequence 0, total 1); returns 0 or negative errno. */
int comm_message_encode(const struct comm_message *message, uint8_t *wire,
			size_t capacity, size_t *written);

/** Decode exactly one frame. On failure the output is unchanged. */
int comm_message_decode(const uint8_t *wire, size_t length, struct comm_message *message);

#endif /* BIANLIU_COMM_MESSAGE_H_ */
