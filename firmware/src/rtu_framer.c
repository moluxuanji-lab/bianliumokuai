/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <string.h>
#include <comm/rtu_framer.h>

void comm_rtu_framer_init(struct comm_rtu_framer *framer)
{
	if (framer != NULL) {
		memset(framer, 0, sizeof(*framer));
	}
}

void comm_rtu_framer_reset(struct comm_rtu_framer *framer)
{
	if (framer != NULL) {
		framer->used = 0U;
		framer->discard = false;
	}
}

static void finish_candidate(struct comm_rtu_framer *framer, comm_rtu_emit_t emit, void *user)
{
	if (!framer->discard && framer->used != 0U) {
		if (framer->used < 4U || emit(framer->bytes, framer->used, user) != 0) {
			framer->dropped++;
		} else {
			framer->frames++;
		}
	}
	comm_rtu_framer_reset(framer);
}

static void discard_candidate(struct comm_rtu_framer *framer, bool overflow)
{
	if (!framer->discard) {
		framer->dropped++;
		if (overflow) {
			framer->overflows++;
		} else {
			framer->gap_errors++;
		}
	}
	framer->discard = true;
	framer->used = 0U;
}

int comm_rtu_framer_byte(struct comm_rtu_framer *framer, uint8_t byte, uint64_t now_us,
			 comm_rtu_emit_t emit, void *user)
{
	if (framer == NULL || emit == NULL || (framer->seen && now_us < framer->last_us)) {
		return -EINVAL;
	}
	if (framer->seen) {
		uint64_t elapsed = now_us - framer->last_us;

		if (elapsed >= COMM_RTU_RX_BOUNDARY_US) {
			finish_candidate(framer, emit, user);
		} else if (framer->discard || framer->used == 0U ||
			   elapsed >= COMM_RTU_RX_INVALID_GAP_US) {
			/* Includes a first byte received too early after reset/TX. */
			discard_candidate(framer, false);
		}
	}
	framer->seen = true;
	framer->last_us = now_us;
	if (!framer->discard) {
		if (framer->used == sizeof(framer->bytes)) {
			discard_candidate(framer, true);
		} else {
			framer->bytes[framer->used++] = byte;
		}
	}
	return 0;
}

int comm_rtu_framer_poll(struct comm_rtu_framer *framer, uint64_t now_us,
			 comm_rtu_emit_t emit, void *user)
{
	if (framer == NULL || emit == NULL || (framer->seen && now_us < framer->last_us)) {
		return -EINVAL;
	}
	if (framer->seen && now_us - framer->last_us >= COMM_RTU_RX_BOUNDARY_US) {
		finish_candidate(framer, emit, user);
	}
	return 0;
}

bool comm_rtu_framer_idle(const struct comm_rtu_framer *framer, uint64_t now_us)
{
	if (framer == NULL || framer->used != 0U || framer->discard) {
		return false;
	}
	return !framer->seen || (now_us >= framer->last_us &&
			       now_us - framer->last_us >= COMM_RTU_RX_BOUNDARY_US);
}

void comm_rtu_framer_mark_tx_end(struct comm_rtu_framer *framer, uint64_t now_us)
{
	if (framer != NULL) {
		comm_rtu_framer_reset(framer);
		framer->seen = true;
		framer->last_us = now_us;
	}
}
