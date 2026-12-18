/* SPDX-License-Identifier: Apache-2.0 */
#ifndef BIANLIU_COMM_RS485_TRANSPORT_H_
#define BIANLIU_COMM_RS485_TRANSPORT_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <comm/message.h>

#define COMM_RS485_MAX_ADU 256U
#define COMM_RS485_CHUNK 240U
#define COMM_RS485_REASSEMBLY_MS 2000U
#define COMM_RS485_FUNCTION 0x64U
#define COMM_RS485_ADU_OVERHEAD 16U

struct comm_rs485_rx {
	struct comm_message message;
	int64_t started_ms;
	uint16_t crc;
	uint8_t token;
	uint8_t count;
	uint8_t expected;
	bool active;
};

/* Returns zero for an unsupported payload length. Empty messages use one ADU. */
uint8_t comm_rs485_fragment_count(uint16_t length);

/* Encode one addressed ADU; written is unchanged on failure. No broadcast. */
int comm_rs485_encode_fragment(const struct comm_message *message, uint8_t destination,
			       uint8_t token, uint8_t sequence, uint8_t *adu,
			       size_t capacity, size_t *written);

void comm_rs485_rx_reset(struct comm_rs485_rx *rx);
bool comm_rs485_rx_expire(struct comm_rs485_rx *rx, int64_t now_ms);

/*
 * Feed one RTU-delimited ADU. Return 1 on completion, 0 while assembling,
 * -ENOMSG for another address/function (preserving current partial), or errno.
 * complete changes only on return 1. Its borrowed message is valid until the
 * next feed/reset, so consumers must copy it before calling the parser again.
 * The caller supplies reception time, not delayed worker execution time.
 */
int comm_rs485_rx_feed(struct comm_rs485_rx *rx, const uint8_t *adu, size_t length,
		       uint8_t local_address, int64_t now_ms,
		       const struct comm_message **complete);

#endif /* BIANLIU_COMM_RS485_TRANSPORT_H_ */
