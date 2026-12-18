/* SPDX-License-Identifier: Apache-2.0 */
#ifndef BIANLIU_COMM_RTU_FRAMER_H_
#define BIANLIU_COMM_RTU_FRAMER_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define COMM_RTU_ADU_MAX_SIZE 256U
#define COMM_RTU_CHARACTER_US 521U
#define COMM_RTU_T15_US 782U
#define COMM_RTU_T35_US 1823U
/*
 * RX timestamps denote completed bytes, rather than their start bits.
 * At 19200/8N1, a completion delta contains the next byte's 10 wire bits:
 *   t1.5 violation: ceil((10 + 15) * 1000000 / 19200) = 1303 us;
 *   frame boundary: ceil((10 + 35) * 1000000 / 19200) = 2344 us.
 * Therefore 1302 is accepted, 1303..2343 discarded, and >=2344 a boundary.
 * Poll uses the same 2344-us guard so a byte which started too early still
 * has time to complete and invalidate the candidate before it is emitted.
 */
#define COMM_RTU_RX_INVALID_GAP_US 1303U
#define COMM_RTU_RX_BOUNDARY_US 2344U

typedef int (*comm_rtu_emit_t)(const uint8_t *adu, size_t length, void *user);

struct comm_rtu_framer {
	uint8_t bytes[COMM_RTU_ADU_MAX_SIZE];
	size_t used;
	uint64_t last_us;
	bool seen;
	bool discard;
	uint32_t frames;
	uint32_t dropped;
	uint32_t gap_errors;
	uint32_t overflows;
};

/* One consumer only; callbacks consume/copy the ADU before returning. */
void comm_rtu_framer_init(struct comm_rtu_framer *framer);
/* Discard partial bytes; preserve last activity and every counter. */
void comm_rtu_framer_reset(struct comm_rtu_framer *framer);
/*
 * Times are monotonic microseconds captured at RX byte completion.
 * CRC, address and function-code validation belong to the ADU codec.
 * Return 0, or -EINVAL for invalid arguments/backwards time. A callback
 * failure increments dropped and does not prevent the following frame.
 */
int comm_rtu_framer_byte(struct comm_rtu_framer *framer, uint8_t byte, uint64_t now_us,
			 comm_rtu_emit_t emit, void *user);
int comm_rtu_framer_poll(struct comm_rtu_framer *framer, uint64_t now_us,
			 comm_rtu_emit_t emit, void *user);
bool comm_rtu_framer_idle(const struct comm_rtu_framer *framer, uint64_t now_us);
/* Reset RX and start the same conservative quiet guard after a TX completion. */
void comm_rtu_framer_mark_tx_end(struct comm_rtu_framer *framer, uint64_t now_us);

#endif /* BIANLIU_COMM_RTU_FRAMER_H_ */
