/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef BIANLIU_COMM_LINKS_H_
#define BIANLIU_COMM_LINKS_H_

#include <stdbool.h>
#include <stdint.h>
#include <router.h>

enum comm_link_counter {
	COMM_LINK_RX_FRAMES,
	COMM_LINK_TX_FRAMES,
	COMM_LINK_RX_DROPPED,
	COMM_LINK_RX_TIMEOUTS,
	COMM_LINK_CRC_ERRORS,
	COMM_LINK_DRIVER_ERRORS,
	COMM_LINK_TX_TIMEOUTS,
	COMM_LINK_FILTERED,
	COMM_LINK_RESTARTS,
	COMM_LINK_COUNTER_COUNT
};

struct comm_link_snapshot {
	uint32_t counters[COMM_LINK_COUNTER_COUNT];
};

int comm_can_link_start(void);
int comm_udp_link_start(void);
void comm_link_count(enum comm_port port, enum comm_link_counter counter);
int comm_link_snapshot(enum comm_port port, struct comm_link_snapshot *snapshot);

/** Read the current administrative state and invalidation generation. */
bool comm_link_port_state(enum comm_port port, uint32_t *generation);

#endif /* BIANLIU_COMM_LINKS_H_ */
