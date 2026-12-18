/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <string.h>
#include <zephyr/device.h>
#include <zephyr/drivers/can.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/atomic.h>
#include <comm/can_transport.h>
#include <comm/links.h>

LOG_MODULE_REGISTER(comm_can, LOG_LEVEL_INF);

struct received_frame {
	struct can_frame frame;
	uint64_t received_ms;
	uint32_t epoch;
};

struct can_link {
	const struct device *device;
	enum comm_port port;
	struct k_msgq *rx_queue;
	struct k_mutex *mutex;
	struct k_sem *completion;
	struct k_thread tx_thread;
	struct comm_can_rx reassembly;
	atomic_t initialized, ready, tx_result, rx_epoch, rx_overflows;
	atomic_val_t last_overflows;
	uint32_t generation;
	uint64_t restart_after, next_control;
	enum can_state previous_state;
	bool started, quarantined;
#if defined(CONFIG_ZTEST)
	atomic_t drop_completion;
	atomic_t hold_rx;
#endif
};

#define DEFINE_LINK(name, alias_name, port_id)                                      \
	K_MSGQ_DEFINE(name##_rx_queue, sizeof(struct received_frame), 64, 4);          \
	K_MUTEX_DEFINE(name##_mutex);                                                \
	K_SEM_DEFINE(name##_complete, 0, 1);                                         \
	static struct can_link name = {                                             \
		.device = DEVICE_DT_GET(DT_ALIAS(alias_name)), .port = port_id,        \
		.rx_queue = &name##_rx_queue, .mutex = &name##_mutex,                  \
		.completion = &name##_complete, .previous_state = CAN_STATE_STOPPED,   \
	}

#if defined(CONFIG_COMM_M3)
DEFINE_LINK(can1_link, comm_can1, COMM_PORT_CAN1);
DEFINE_LINK(can2_link, comm_can2, COMM_PORT_CAN2);
#endif
DEFINE_LINK(can3_link, comm_can, COMM_PORT_CAN3);

static struct can_link *const links[] = {
#if defined(CONFIG_COMM_M3)
	&can1_link, &can2_link,
#endif
	&can3_link,
};
static K_THREAD_STACK_DEFINE(can_rx_stack, 4096);
static K_THREAD_STACK_ARRAY_DEFINE(can_tx_stacks, ARRAY_SIZE(links), 4096);
static struct k_thread rx_thread;
static bool rx_started;

static struct can_link *find_link(enum comm_port port)
{
	for (size_t i = 0U; i < ARRAY_SIZE(links); i++) {
		if (links[i]->port == port) {
			return links[i];
		}
	}
	return NULL;
}

#if defined(CONFIG_ZTEST)
int comm_can_port_test_drop_completion(enum comm_port port)
{
	struct can_link *link = find_link(port);

	if (link == NULL) {
		return -EINVAL;
	}
	atomic_set(&link->drop_completion, 1);
	return 0;
}

void comm_can_link_test_drop_completion(void)
{
	(void)comm_can_port_test_drop_completion(COMM_PORT_CAN3);
}

int comm_can_port_test_hold_rx(enum comm_port port, bool hold)
{
	struct can_link *link = find_link(port);

	if (link == NULL) {
		return -EINVAL;
	}
	atomic_set(&link->hold_rx, hold);
	return 0;
}
#endif

static void received(const struct device *dev, struct can_frame *frame, void *user)
{
	struct can_link *link = user;
	struct received_frame item = {
		.frame = *frame, .received_ms = (uint64_t)k_uptime_get(),
		.epoch = (uint32_t)atomic_get(&link->rx_epoch),
	};

	ARG_UNUSED(dev);
	comm_link_count(link->port, COMM_LINK_RX_FRAMES);
	if (!atomic_get(&link->ready)) {
		comm_link_count(link->port, COMM_LINK_FILTERED);
		return;
	}
	if (frame->flags != 0U || frame->dlc != 8U ||
	    k_msgq_put(link->rx_queue, &item, K_NO_WAIT) != 0) {
		atomic_inc(&link->rx_overflows);
		comm_link_count(link->port, COMM_LINK_RX_DROPPED);
	}
}

static void sent(const struct device *dev, int error, void *user)
{
	struct can_link *link = user;

	ARG_UNUSED(dev);
#if defined(CONFIG_ZTEST)
	if (atomic_cas(&link->drop_completion, 1, 0)) {
		return;
	}
#endif
	atomic_set(&link->tx_result, error);
	k_sem_give(link->completion);
}

/* Caller holds only this controller's mutex. Native stop does not gate CAN1 clock. */
static void stop_for_retry(struct can_link *link)
{
	atomic_clear(&link->ready);
	(void)comm_router_set_ready(link->port, false);
	if (link->started) {
		int err = can_stop(link->device);

		if (err != 0 && err != -EALREADY) {
			comm_link_count(link->port, COMM_LINK_DRIVER_ERRORS);
			link->quarantined = true;
			LOG_ERR("%s stop failed; reset required", comm_port_name(link->port));
		}
		link->started = false;
	}
	link->restart_after = (uint64_t)k_uptime_get() + 250U;
}

struct transmit_context {
	struct can_link *link;
	uint32_t generation;
};

static int transmit(uint8_t sequence, const uint8_t data[8], void *user)
{
	struct transmit_context *context = user;
	struct can_link *link = context->link;
	struct can_frame frame = {.id = COMM_CAN_TX_BASE + sequence, .dlc = 8};
	uint32_t generation;
	int err;

	memcpy(frame.data, data, 8U);
	k_mutex_lock(link->mutex, K_FOREVER);
	if (!link->started || !comm_link_port_state(link->port, &generation) ||
	    generation != context->generation) {
		k_mutex_unlock(link->mutex);
		return -ENETDOWN;
	}
	k_sem_reset(link->completion);
	err = can_send(link->device, &frame, K_NO_WAIT, sent, link);
	if (err == 0) {
		err = k_sem_take(link->completion, K_MSEC(CONFIG_COMM_CAN_TX_TIMEOUT_MS));
		if (err == 0) {
			err = (int)atomic_get(&link->tx_result);
		} else {
			err = -ETIMEDOUT;
			comm_link_count(link->port, COMM_LINK_TX_TIMEOUTS);
		}
	}
	if (err != 0) {
		comm_link_count(link->port, COMM_LINK_DRIVER_ERRORS);
		/* bxCAN stop synchronously aborts/completes outstanding callbacks. */
		stop_for_retry(link);
	} else {
		comm_link_count(link->port, COMM_LINK_TX_FRAMES);
	}
	k_mutex_unlock(link->mutex);
	return err;
}

static void tx_entry(void *a, void *b, void *c)
{
	struct can_link *link = a;
	struct comm_message message;
	struct transmit_context context = {.link = link};
	uint8_t token = 0U;

	ARG_UNUSED(b);
	ARG_UNUSED(c);
	while (true) {
		if (comm_router_take_tx_tagged(link->port, &message, &context.generation) == 0) {
			int err = comm_can_fragment(&message, token++, transmit, &context);

			(void)comm_router_report_tx(link->port, message.length, err);
		} else {
			k_sleep(K_MSEC(5));
		}
	}
}

static void invalidate_rx(struct can_link *link)
{
	atomic_inc(&link->rx_epoch);
	k_msgq_purge(link->rx_queue);
	comm_can_rx_reset(&link->reassembly);
}

static void control(struct can_link *link)
{
	uint32_t generation;
	bool enabled = comm_link_port_state(link->port, &generation);
	enum can_state state = CAN_STATE_STOPPED;

	/* Never wait behind another controller's 100 ms TX deadline. */
	if (k_mutex_lock(link->mutex, K_NO_WAIT) != 0) {
		return;
	}
	if (generation != link->generation) {
		atomic_clear(&link->ready);
		invalidate_rx(link);
		/* Catch a rapid off/on even when the administrative state is on again. */
		if (link->started) {
			stop_for_retry(link);
		}
	}
	if (!enabled && link->started) {
		stop_for_retry(link);
	}
	if (enabled && !link->started && !link->quarantined &&
	    (uint64_t)k_uptime_get() >= link->restart_after) {
		int err = can_start(link->device);

		if (err == 0 || err == -EALREADY) {
			link->started = true;
			comm_link_count(link->port, COMM_LINK_RESTARTS);
		} else {
			comm_link_count(link->port, COMM_LINK_DRIVER_ERRORS);
			link->restart_after = (uint64_t)k_uptime_get() + 250U;
		}
	}
	int err = can_get_state(link->device, &state, NULL);

	if (err != 0 || (state == CAN_STATE_BUS_OFF && link->previous_state != state)) {
		comm_link_count(link->port, COMM_LINK_DRIVER_ERRORS);
	}
	link->previous_state = state;
	bool ready = enabled && link->started && err == 0 && state != CAN_STATE_BUS_OFF &&
		     state != CAN_STATE_STOPPED;

	(void)comm_router_set_ready(link->port, ready);
	(void)comm_link_port_state(link->port, &link->generation);
	if (generation != link->generation) {
		invalidate_rx(link);
	}
	if (!ready) {
		comm_can_rx_reset(&link->reassembly);
	}
	atomic_set(&link->ready, ready);
	k_mutex_unlock(link->mutex);
}

static void process_frame(struct can_link *link, const struct received_frame *item)
{
	struct comm_message message;
	uint32_t generation;

	if (!atomic_get(&link->ready) ||
	    item->epoch != (uint32_t)atomic_get(&link->rx_epoch) ||
	    !comm_link_port_state(link->port, &generation) || generation != link->generation) {
		comm_can_rx_reset(&link->reassembly);
		return;
	}
	if (comm_can_rx_expire(&link->reassembly, item->received_ms)) {
		comm_link_count(link->port, COMM_LINK_RX_TIMEOUTS);
		comm_link_count(link->port, COMM_LINK_RX_DROPPED);
	}
	if ((item->frame.id & 0xffU) == 0U && link->reassembly.active &&
	    link->reassembly.token != item->frame.data[7]) {
		comm_link_count(link->port, COMM_LINK_RX_DROPPED);
	}
	int err = comm_can_rx_feed(&link->reassembly, (uint8_t)(item->frame.id & 0xffU),
				   item->frame.data, item->frame.dlc, item->received_ms, &message);

	if (err == 1) {
		if (comm_router_submit_at_generation(link->port, &message, generation) != 0) {
			comm_link_count(link->port, COMM_LINK_RX_DROPPED);
		}
	} else if (err < 0) {
		comm_link_count(link->port, COMM_LINK_RX_DROPPED);
		if (err == -ETIMEDOUT) {
			comm_link_count(link->port, COMM_LINK_RX_TIMEOUTS);
		} else if (err == -EBADMSG) {
			comm_link_count(link->port, COMM_LINK_CRC_ERRORS);
		}
	}
}

static void rx_entry(void *a, void *b, void *c)
{
	struct received_frame item;

	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);
	while (true) {
		for (size_t i = 0U; i < ARRAY_SIZE(links); i++) {
			struct can_link *link = links[i];
			uint64_t now = (uint64_t)k_uptime_get();

			if (!atomic_get(&link->initialized)) {
				continue;
			}
			if (now >= link->next_control) {
				control(link);
				link->next_control = now + 20U;
			}
#if defined(CONFIG_ZTEST)
			if (atomic_get(&link->hold_rx)) {
				continue;
			}
#endif
			atomic_val_t overflows = atomic_get(&link->rx_overflows);

			if (overflows != link->last_overflows) {
				link->last_overflows = overflows;
				invalidate_rx(link);
			}
			/* Independent queues and a fixed per-round budget prevent RX starvation. */
			for (unsigned int n = 0U; n < 8U; n++) {
				if (k_msgq_get(link->rx_queue, &item, K_NO_WAIT) != 0) {
					break;
				}
				process_frame(link, &item);
			}
			if (k_msgq_num_used_get(link->rx_queue) == 0U &&
			    comm_can_rx_expire(&link->reassembly, (uint64_t)k_uptime_get())) {
				comm_link_count(link->port, COMM_LINK_RX_TIMEOUTS);
				comm_link_count(link->port, COMM_LINK_RX_DROPPED);
			}
		}
		/* Give every TX worker time even under continuous RX load. */
		k_sleep(K_MSEC(1));
	}
}

int comm_can_port_start(enum comm_port port)
{
	struct can_link *link = find_link(port);
	const struct can_filter filter = {.id = COMM_CAN_RX_BASE, .mask = COMM_CAN_ID_MASK};
	int err;

	if (link == NULL) {
		return -EINVAL;
	}
	if (atomic_get(&link->initialized)) {
		return -EALREADY;
	}
	if (!device_is_ready(link->device)) {
		return -ENODEV;
	}
	err = can_set_bitrate(link->device, 500000U);
	if (err == 0) {
		err = can_set_mode(link->device, IS_ENABLED(CONFIG_COMM_CAN_TEST_LOOPBACK) ?
				   CAN_MODE_LOOPBACK : CAN_MODE_NORMAL);
	}
	if (err != 0) {
		return err;
	}
	err = can_add_rx_filter(link->device, received, link, &filter);
	if (err < 0) {
		return err;
	}
	atomic_set(&link->initialized, 1);
	if (!rx_started) {
		rx_started = true;
		k_thread_create(&rx_thread, can_rx_stack, K_THREAD_STACK_SIZEOF(can_rx_stack),
				rx_entry, NULL, NULL, NULL, 5, 0, K_NO_WAIT);
		(void)k_thread_name_set(&rx_thread, "can_rx");
	}
	for (size_t i = 0U; i < ARRAY_SIZE(links); i++) {
		if (links[i] == link) {
			k_thread_create(&link->tx_thread, can_tx_stacks[i],
					K_THREAD_STACK_SIZEOF(can_tx_stacks[i]), tx_entry,
					link, NULL, NULL, 6, 0, K_NO_WAIT);
			(void)k_thread_name_set(&link->tx_thread, comm_port_name(port));
			break;
		}
	}
	LOG_INF("%s enabled: 500 kbit/s, RX 0x4xx, TX 0x5xx", comm_port_name(port));
	return 0;
}

int comm_can_link_start(void)
{
	return comm_can_port_start(COMM_PORT_CAN3);
}
