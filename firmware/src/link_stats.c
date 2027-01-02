/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <errno.h>
#include <zephyr/sys/atomic.h>
#include <links.h>

static atomic_t counters[COMM_PORT_COUNT][COMM_LINK_COUNTER_COUNT];

void comm_link_count(enum comm_port port, enum comm_link_counter counter)
{
	if ((unsigned int)port < COMM_PORT_COUNT &&
	    (unsigned int)counter < COMM_LINK_COUNTER_COUNT) {
		atomic_inc(&counters[port][counter]);
	}
}

int comm_link_snapshot(enum comm_port port, struct comm_link_snapshot *snapshot)
{
	if ((unsigned int)port >= COMM_PORT_COUNT || snapshot == NULL) {
		return -EINVAL;
	}
	for (size_t i = 0U; i < COMM_LINK_COUNTER_COUNT; i++) {
		snapshot->counters[i] = (uint32_t)atomic_get(&counters[port][i]);
	}
	return 0;
}

bool comm_link_port_state(enum comm_port port, uint32_t *generation)
{
	struct comm_router_snapshot snapshot;

	if (comm_router_get_snapshot(&snapshot) != 0 || (unsigned int)port >= COMM_PORT_COUNT) {
		return false;
	}
	if (generation != NULL) {
		*generation = snapshot.ports[port].generation;
	}
	return snapshot.ports[port].enabled;
}
