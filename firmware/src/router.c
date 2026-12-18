/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>
#include <comm/router.h>

struct ingress_item {
	struct comm_message message;
	enum comm_port source;
	uint32_t generation;
};

struct port_state {
	bool enabled;
	bool ready;
	uint32_t generation;
	struct comm_port_stats stats;
};

K_MSGQ_DEFINE(ingress_queue, sizeof(struct ingress_item), COMM_QUEUE_DEPTH, 4);
K_THREAD_STACK_DEFINE(router_stack, CONFIG_COMM_ROUTER_STACK_SIZE);

static struct k_thread router_thread;
static struct k_spinlock state_lock;
static bool initialized;
static struct port_state ports[COMM_PORT_COUNT];
static struct k_msgq tx_queues[COMM_PORT_COUNT];
static uint8_t tx_buffers[COMM_PORT_COUNT][COMM_QUEUE_DEPTH * sizeof(struct comm_message)]
	__aligned(4);

static bool valid_port(enum comm_port port)
{
	return (unsigned int)port < COMM_PORT_COUNT;
}

static bool port_available(enum comm_port port)
{
	return ports[port].enabled && ports[port].ready;
}

static bool opposite_sides(enum comm_port a, enum comm_port b)
{
	return (a < COMM_PORT_USB) != (b < COMM_PORT_USB);
}

const char *comm_port_name(enum comm_port port)
{
	static const char *const names[] = {"eth", "can1", "can2", "rs485", "usb", "can3"};

	return valid_port(port) ? names[port] : "invalid";
}

int comm_port_parse(const char *name, enum comm_port *port)
{
	if (name == NULL || port == NULL) {
		return -EINVAL;
	}
	for (enum comm_port i = COMM_PORT_ETH; i < COMM_PORT_COUNT; i++) {
		if (strcmp(name, comm_port_name(i)) == 0) {
			*port = i;
			return 0;
		}
	}
	return -EINVAL;
}

static void dispatch(const struct ingress_item *item)
{
	k_spinlock_key_t key = k_spin_lock(&state_lock);
	struct port_state *source = &ports[item->source];

	if (!port_available(item->source) || source->generation != item->generation) {
		source->stats.rx_dropped++;
		k_spin_unlock(&state_lock, key);
		return;
	}
	for (enum comm_port i = COMM_PORT_ETH; i < COMM_PORT_COUNT; i++) {
		if (!opposite_sides(item->source, i) || !port_available(i)) {
			continue;
		}
		if (k_msgq_put(&tx_queues[i], &item->message, K_NO_WAIT) == 0) {
			ports[i].stats.tx_enqueued++;
		} else {
			ports[i].stats.tx_full++;
			ports[i].stats.tx_dropped++;
		}
	}
	source->stats.rx_dispatched++;
	k_spin_unlock(&state_lock, key);
}

static void router_entry(void *p1, void *p2, void *p3)
{
	struct ingress_item item;

	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);
	while (true) {
		if (k_msgq_get(&ingress_queue, &item, K_FOREVER) == 0) {
			dispatch(&item);
		}
	}
}

int comm_router_init(void)
{
	if (initialized) {
		return -EALREADY;
	}
	for (enum comm_port i = COMM_PORT_ETH; i < COMM_PORT_COUNT; i++) {
		ports[i].enabled = true;
		k_msgq_init(&tx_queues[i], tx_buffers[i], sizeof(struct comm_message),
			    COMM_QUEUE_DEPTH);
	}
	initialized = true;
	k_tid_t tid = k_thread_create(&router_thread, router_stack,
				     K_THREAD_STACK_SIZEOF(router_stack), router_entry,
				     NULL, NULL, NULL, CONFIG_COMM_ROUTER_PRIORITY, 0, K_NO_WAIT);

	(void)k_thread_name_set(tid, "comm_router");
	return 0;
}

static int submit(enum comm_port source, const struct comm_message *message,
		  const uint32_t *generation)
{
	struct ingress_item item;
	int err;

	if (!valid_port(source)) {
		return -EINVAL;
	}
	if (!initialized) {
		return -EACCES;
	}
	err = comm_message_validate(message);
	k_spinlock_key_t key = k_spin_lock(&state_lock);
	struct comm_port_stats *stats = &ports[source].stats;

	if (!port_available(source) ||
	    (generation != NULL && *generation != ports[source].generation)) {
		k_spin_unlock(&state_lock, key);
		return -ENETDOWN;
	}
	if (err != 0) {
		stats->rx_dropped++;
		stats->validation_errors++;
		k_spin_unlock(&state_lock, key);
		return err;
	}
	if (message->id < COMM_FIRST_BUSINESS_ID) {
		stats->unsupported++;
		k_spin_unlock(&state_lock, key);
		return -ENOTSUP;
	}
	item.message = *message;
	item.source = source;
	item.generation = ports[source].generation;
	err = k_msgq_put(&ingress_queue, &item, K_NO_WAIT);
	if (err == 0) {
		stats->rx_messages++;
		stats->rx_bytes += COMM_HEADER_SIZE + message->length;
	} else {
		stats->rx_dropped++;
		stats->ingress_full++;
		err = -ENOBUFS;
	}
	k_spin_unlock(&state_lock, key);
	return err;
}

int comm_router_submit(enum comm_port source, const struct comm_message *message)
{
	return submit(source, message, NULL);
}

int comm_router_submit_at_generation(enum comm_port source, const struct comm_message *message,
				     uint32_t generation)
{
	return submit(source, message, &generation);
}

static int submit_wire(enum comm_port source, const uint8_t *wire, size_t length,
		       const uint32_t *generation)
{
	struct comm_message message;
	int err;

	if (!valid_port(source)) {
		return -EINVAL;
	}
	if (!initialized) {
		return -EACCES;
	}
	err = comm_message_decode(wire, length, &message);
	if (err == 0) {
		return submit(source, &message, generation);
	}
	k_spinlock_key_t key = k_spin_lock(&state_lock);

	if (port_available(source) &&
	    (generation == NULL || *generation == ports[source].generation)) {
		ports[source].stats.validation_errors++;
		ports[source].stats.rx_dropped++;
	} else {
		err = -ENETDOWN;
	}
	k_spin_unlock(&state_lock, key);
	return err;
}

int comm_router_submit_wire(enum comm_port source, const uint8_t *wire, size_t length)
{
	return submit_wire(source, wire, length, NULL);
}

int comm_router_submit_wire_at_generation(enum comm_port source, const uint8_t *wire, size_t length,
					  uint32_t generation)
{
	return submit_wire(source, wire, length, &generation);
}

int comm_router_take_tx_tagged(enum comm_port destination, struct comm_message *message,
			       uint32_t *generation)
{
	int err;

	if (!valid_port(destination) || message == NULL) {
		return -EINVAL;
	}
	if (!initialized) {
		return -EACCES;
	}
	k_spinlock_key_t key = k_spin_lock(&state_lock);

	if (!port_available(destination)) {
		k_spin_unlock(&state_lock, key);
		return -ENETDOWN;
	}
	err = k_msgq_get(&tx_queues[destination], message, K_NO_WAIT);
	if (err == 0 && generation != NULL) {
		*generation = ports[destination].generation;
	}
	k_spin_unlock(&state_lock, key);
	return err == 0 ? 0 : -EAGAIN;
}

int comm_router_take_tx(enum comm_port destination, struct comm_message *message)
{
	return comm_router_take_tx_tagged(destination, message, NULL);
}

int comm_router_report_tx(enum comm_port destination, size_t payload_length, int result)
{
	if (!valid_port(destination) || payload_length > COMM_MAX_PAYLOAD || result > 0) {
		return -EINVAL;
	}
	if (!initialized) {
		return -EACCES;
	}
	k_spinlock_key_t key = k_spin_lock(&state_lock);
	struct comm_port_stats *stats = &ports[destination].stats;

	if (result == 0) {
		stats->tx_messages++;
		stats->tx_bytes += COMM_HEADER_SIZE + payload_length;
	} else {
		stats->tx_errors++;
		stats->tx_dropped++;
	}
	k_spin_unlock(&state_lock, key);
	return 0;
}

static void purge_port(enum comm_port port)
{
	uint32_t count = k_msgq_num_used_get(&tx_queues[port]);

	ports[port].generation++;
	ports[port].stats.tx_purged += count;
	ports[port].stats.tx_dropped += count;
	k_msgq_purge(&tx_queues[port]);
}

int comm_router_set_enabled(enum comm_port port, bool enabled)
{
	if (!valid_port(port)) {
		return -EINVAL;
	}
	if (!initialized) {
		return -EACCES;
	}
	k_spinlock_key_t key = k_spin_lock(&state_lock);

	if (ports[port].enabled != enabled) {
		ports[port].enabled = enabled;
		if (!enabled) {
			purge_port(port);
		}
	}
	k_spin_unlock(&state_lock, key);
	return 0;
}

int comm_router_set_enabled_mask(uint8_t mask)
{
	if ((mask & ~BIT_MASK(COMM_PORT_COUNT)) != 0U) {
		return -EINVAL;
	}
	if (!initialized) {
		return -EACCES;
	}
	k_spinlock_key_t key = k_spin_lock(&state_lock);

	for (enum comm_port port = COMM_PORT_ETH; port < COMM_PORT_COUNT; port++) {
		bool enabled = (mask & BIT(port)) != 0U;

		if (ports[port].enabled != enabled) {
			ports[port].enabled = enabled;
			if (!enabled) {
				purge_port(port);
			}
		}
	}
	k_spin_unlock(&state_lock, key);
	return 0;
}

int comm_router_set_ready(enum comm_port port, bool ready)
{
	if (!valid_port(port)) {
		return -EINVAL;
	}
	if (!initialized) {
		return -EACCES;
	}
	k_spinlock_key_t key = k_spin_lock(&state_lock);

	if (ports[port].ready != ready) {
		ports[port].ready = ready;
		if (!ready) {
			purge_port(port);
		}
	}
	k_spin_unlock(&state_lock, key);
	return 0;
}

int comm_router_get_snapshot(struct comm_router_snapshot *snapshot)
{
	if (snapshot == NULL) {
		return -EINVAL;
	}
	if (!initialized) {
		return -EACCES;
	}
	k_spinlock_key_t key = k_spin_lock(&state_lock);

	snapshot->ingress_pending = k_msgq_num_used_get(&ingress_queue);
	for (enum comm_port i = COMM_PORT_ETH; i < COMM_PORT_COUNT; i++) {
		snapshot->ports[i].enabled = ports[i].enabled;
		snapshot->ports[i].ready = ports[i].ready;
		snapshot->ports[i].generation = ports[i].generation;
		snapshot->ports[i].queued = k_msgq_num_used_get(&tx_queues[i]);
		snapshot->ports[i].stats = ports[i].stats;
	}
	k_spin_unlock(&state_lock, key);
	return 0;
}

#if defined(CONFIG_ZTEST)
/* Only the test image can pause the consumer and create ready mock ports. */
void comm_router_test_reset(bool run)
{
	k_thread_suspend(&router_thread);
	k_msgq_purge(&ingress_queue);
	for (enum comm_port i = COMM_PORT_ETH; i < COMM_PORT_COUNT; i++) {
		k_msgq_purge(&tx_queues[i]);
		memset(&ports[i], 0, sizeof(ports[i]));
		ports[i].enabled = true;
		ports[i].ready = true;
	}
	if (run) {
		k_thread_resume(&router_thread);
	}
}

void comm_router_test_resume(void)
{
	k_thread_resume(&router_thread);
}
#endif
