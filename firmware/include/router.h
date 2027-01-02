/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef BIANLIU_COMM_ROUTER_H_
#define BIANLIU_COMM_ROUTER_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <message.h>

#define COMM_QUEUE_DEPTH 16U
#define COMM_APP_VERSION "0.1.0"

enum comm_port {
	COMM_PORT_ETH,
	COMM_PORT_CAN1,
	COMM_PORT_CAN2,
	COMM_PORT_RS485,
	COMM_PORT_USB,
	COMM_PORT_CAN3,
	COMM_PORT_COUNT
};

struct comm_port_stats {
	uint64_t rx_messages;
	uint64_t rx_bytes;
	uint64_t rx_dispatched;
	uint64_t rx_dropped;
	uint64_t validation_errors;
	uint64_t unsupported;
	uint64_t ingress_full;
	uint64_t tx_enqueued;
	uint64_t tx_messages;
	uint64_t tx_bytes;
	uint64_t tx_dropped;
	uint64_t tx_full;
	uint64_t tx_errors;
	uint64_t tx_purged;
};

struct comm_port_snapshot {
	bool enabled;
	bool ready;
	uint32_t generation;
	uint32_t queued;
	struct comm_port_stats stats;
};

struct comm_router_snapshot {
	uint32_t ingress_pending;
	struct comm_port_snapshot ports[COMM_PORT_COUNT];
};

/** Initialize once from a thread. All ports start enabled and not ready. */
int comm_router_init(void);

const char *comm_port_name(enum comm_port port);
int comm_port_parse(const char *name, enum comm_port *port);

/** Copy into the bounded ingress queue without waiting; returns negative errno on rejection.
 * Both submit functions reject NULL with -EINVAL before checking state or updating stats.
 * Thread only: the copy needs about 1 KiB of caller stack.
 */
int comm_router_submit(enum comm_port source, const struct comm_message *message);

/** Submit only if the source port is still at the specified generation. Thread only. */
int comm_router_submit_at_generation(enum comm_port source, const struct comm_message *message,
				     uint32_t generation);

/** Validate a wire frame, count malformed input and submit the decoded message. Thread only. */
int comm_router_submit_wire(enum comm_port source, const uint8_t *wire, size_t length);

/** Decode and submit only if the source port is still at the specified generation. Thread only. */
int comm_router_submit_wire_at_generation(enum comm_port source, const uint8_t *wire, size_t length,
					  uint32_t generation);

/** Nonblocking dequeue. -ENETDOWN for an unavailable port, -EAGAIN for an empty queue. */
int comm_router_take_tx(enum comm_port destination, struct comm_message *message);

/** Nonblocking dequeue that also returns the destination port generation. */
int comm_router_take_tx_tagged(enum comm_port destination, struct comm_message *message,
			       uint32_t *generation);

/** Report actual adapter completion, not queue acceptance; bytes include the 11-byte header. */
int comm_router_report_tx(enum comm_port destination, size_t payload_length, int result);

/** Disabling a port purges pending TX and invalidates its pending ingress messages. */
int comm_router_set_enabled(enum comm_port port, bool enabled);

/** Adapters set readiness after initialization or link changes; loss also purges pending TX. */
int comm_router_set_ready(enum comm_port port, bool ready);

/** Take one consistent snapshot of all port states and counters. */
int comm_router_get_snapshot(struct comm_router_snapshot *snapshot);

#endif /* BIANLIU_COMM_ROUTER_H_ */
