/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef BIANLIU_COMM_CAN_TRANSPORT_H_
#define BIANLIU_COMM_CAN_TRANSPORT_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <message.h>

#define COMM_CAN_RX_BASE 0x400U
#define COMM_CAN_TX_BASE 0x500U
#define COMM_CAN_ID_MASK 0x700U
#define COMM_CAN_MAX_FRAMES 130U
#define COMM_CAN_REASSEMBLY_MS 1000U

typedef int (*comm_can_emit_t)(uint8_t sequence, const uint8_t data[8], void *user);

struct comm_can_rx {
	struct comm_message message;
	uint64_t started_ms;
	uint16_t crc;
	uint8_t token;
	uint8_t count;
	uint8_t expected;
	bool active;
};

/** Emit A, B, then payload frames; the callback must consume each frame before returning. */
int comm_can_fragment(const struct comm_message *message, uint8_t token,
		      comm_can_emit_t emit, void *user);

void comm_can_rx_reset(struct comm_can_rx *rx);

/** Drop an incomplete message at its absolute deadline; returns true only on expiry. */
bool comm_can_rx_expire(struct comm_can_rx *rx, uint64_t now_ms);

/** Feed one standard data frame; returns 1 on completion, 0 while accumulating, or errno. */
int comm_can_rx_feed(struct comm_can_rx *rx, uint8_t sequence, const uint8_t data[8],
		     uint8_t dlc, uint64_t now_ms, struct comm_message *complete);

#endif /* BIANLIU_COMM_CAN_TRANSPORT_H_ */
