/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <errno.h>
#include <string.h>
#include <zephyr/device.h>
#include <zephyr/drivers/can.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/atomic.h>
#include <can_transport.h>
#include <links.h>
#include <links_test.h>

LOG_MODULE_REGISTER(comm_can);

struct received_frame {
	struct can_frame frame;
	uint64_t received_ms;
	uint32_t epoch;
};

static const struct device *const can_dev = DEVICE_DT_GET(DT_ALIAS(comm_can));
K_MSGQ_DEFINE(can_rx_queue, sizeof(struct received_frame), 64, 4);
K_SEM_DEFINE(tx_complete, 0, 1);
K_MUTEX_DEFINE(can_mutex);
static K_THREAD_STACK_DEFINE(can_rx_stack, 4096);
static K_THREAD_STACK_DEFINE(can_tx_stack, 4096);
static struct k_thread rx_thread;
static struct k_thread tx_thread;
static struct comm_can_rx reassembly;
static atomic_t tx_result;
static atomic_t rx_epoch;
static atomic_t rx_overflows;
static enum can_state previous_state = CAN_STATE_STOPPED;
static bool started;
static bool initialized;
static bool quarantined;
static uint64_t restart_after;

#if defined(CONFIG_ZTEST)
static atomic_t drop_completion;

void comm_can_link_test_drop_completion(void)
{
	atomic_set(&drop_completion, 1);
}
#endif

static void received(const struct device *dev, struct can_frame *frame, void *user)
{
	struct received_frame item = {
		.frame = *frame,
		.received_ms = (uint64_t)k_uptime_get(),
		.epoch = (uint32_t)atomic_get(&rx_epoch),
	};

	ARG_UNUSED(dev);
	ARG_UNUSED(user);
	comm_link_count(COMM_PORT_CAN3, COMM_LINK_RX_FRAMES);
	if (frame->flags != 0U || frame->dlc != 8U ||
	    k_msgq_put(&can_rx_queue, &item, K_NO_WAIT) != 0) {
		atomic_inc(&rx_overflows);
		comm_link_count(COMM_PORT_CAN3, COMM_LINK_RX_DROPPED);
	}
}

static void sent(const struct device *dev, int error, void *user)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(user);
#if defined(CONFIG_ZTEST)
	if (atomic_cas(&drop_completion, 1, 0)) {
		return;
	}
#endif
	atomic_set(&tx_result, error);
	k_sem_give(&tx_complete);
}

static void stop_for_retry(void)
{
	(void)comm_router_set_ready(COMM_PORT_CAN3, false);
	if (started) {
		int err = can_stop(can_dev);

		if (err != 0 && err != -EALREADY) {
			comm_link_count(COMM_PORT_CAN3, COMM_LINK_DRIVER_ERRORS);
			quarantined = true;
			LOG_ERR("CAN stop failed; adapter quarantined until reset");
		}
		started = false;
	}
	restart_after = (uint64_t)k_uptime_get() + 250U;
}

static int transmit(uint8_t sequence, const uint8_t data[8], void *user)
{
	struct can_frame frame = {.id = COMM_CAN_TX_BASE + sequence, .dlc = 8};
	int err;
	uint32_t generation;

	memcpy(frame.data, data, 8U);
	k_mutex_lock(&can_mutex, K_FOREVER);
	if (!started || !comm_link_port_state(COMM_PORT_CAN3, &generation) ||
	    generation != *(const uint32_t *)user) {
		k_mutex_unlock(&can_mutex);
		return -ENETDOWN;
	}
	k_sem_reset(&tx_complete);
	err = can_send(can_dev, &frame, K_NO_WAIT, sent, NULL);
	if (err == 0) {
		err = k_sem_take(&tx_complete, K_MSEC(CONFIG_COMM_CAN_TX_TIMEOUT_MS));
		if (err == 0) {
			err = (int)atomic_get(&tx_result);
		} else {
			err = -ETIMEDOUT;
			comm_link_count(COMM_PORT_CAN3, COMM_LINK_TX_TIMEOUTS);
		}
	}
	if (err != 0) {
		comm_link_count(COMM_PORT_CAN3, COMM_LINK_DRIVER_ERRORS);
		/* bxCAN stop synchronously aborts and completes pending callbacks. */
		stop_for_retry();
	} else {
		comm_link_count(COMM_PORT_CAN3, COMM_LINK_TX_FRAMES);
	}
	k_mutex_unlock(&can_mutex);
	return err;
}

static void tx_entry(void *a, void *b, void *c)
{
	struct comm_message message;
	uint8_t token = 0U;

	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);
	while (true) {
		uint32_t generation;

		if (comm_router_take_tx_tagged(COMM_PORT_CAN3, &message, &generation) == 0) {
			int err = comm_can_fragment(&message, token++, transmit, &generation);

			(void)comm_router_report_tx(COMM_PORT_CAN3, message.length, err);
		} else {
			k_sleep(K_MSEC(5));
		}
	}
}

static void control(uint32_t *last_generation)
{
	uint32_t generation;
	bool enabled = comm_link_port_state(COMM_PORT_CAN3, &generation);
	enum can_state state = CAN_STATE_STOPPED;

	k_mutex_lock(&can_mutex, K_FOREVER);
	if (generation != *last_generation) {
		atomic_inc(&rx_epoch);
		k_msgq_purge(&can_rx_queue);
		comm_can_rx_reset(&reassembly);
	}
	if (!enabled && started) {
		stop_for_retry();
	}
	if (enabled && !started && !quarantined &&
	    (uint64_t)k_uptime_get() >= restart_after) {
		int err = can_start(can_dev);

		if (err == 0 || err == -EALREADY) {
			started = true;
			comm_link_count(COMM_PORT_CAN3, COMM_LINK_RESTARTS);
		} else {
			comm_link_count(COMM_PORT_CAN3, COMM_LINK_DRIVER_ERRORS);
			restart_after = (uint64_t)k_uptime_get() + 250U;
		}
	}
	int err = can_get_state(can_dev, &state, NULL);

	if (err != 0 || (state == CAN_STATE_BUS_OFF && previous_state != state)) {
		comm_link_count(COMM_PORT_CAN3, COMM_LINK_DRIVER_ERRORS);
	}
	previous_state = state;
	bool ready = enabled && started && err == 0 && state != CAN_STATE_BUS_OFF &&
		     state != CAN_STATE_STOPPED;

	(void)comm_router_set_ready(COMM_PORT_CAN3, ready);
	(void)comm_link_port_state(COMM_PORT_CAN3, last_generation);
	if (generation != *last_generation) {
		atomic_inc(&rx_epoch);
		k_msgq_purge(&can_rx_queue);
		comm_can_rx_reset(&reassembly);
	}
	if (!ready) {
		comm_can_rx_reset(&reassembly);
	}
	k_mutex_unlock(&can_mutex);
}

static void rx_entry(void *a, void *b, void *c)
{
	struct received_frame item;
	struct comm_message message;
	uint32_t generation = 0U;
	atomic_val_t overflows = 0;
	uint64_t next_control = 0U;

	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);
	while (true) {
		uint64_t now = (uint64_t)k_uptime_get();

		if (now >= next_control) {
			control(&generation);
			next_control = now + 20U;
		}
		atomic_val_t current = atomic_get(&rx_overflows);

		if (current != overflows) {
			overflows = current;
			comm_can_rx_reset(&reassembly);
			k_msgq_purge(&can_rx_queue);
		}
		if (k_msgq_get(&can_rx_queue, &item, K_MSEC(10)) != 0) {
			if (comm_can_rx_expire(&reassembly, (uint64_t)k_uptime_get())) {
				comm_link_count(COMM_PORT_CAN3, COMM_LINK_RX_TIMEOUTS);
				comm_link_count(COMM_PORT_CAN3, COMM_LINK_RX_DROPPED);
			}
			continue;
		}
		if (item.epoch != (uint32_t)atomic_get(&rx_epoch)) {
			continue;
		}
		uint32_t current_generation;

		if (!comm_link_port_state(COMM_PORT_CAN3, &current_generation) ||
		    current_generation != generation) {
			comm_can_rx_reset(&reassembly);
			continue;
		}
		uint8_t sequence = (uint8_t)(item.frame.id & 0xffU);

		if (sequence == 0U) {
			if (comm_can_rx_expire(&reassembly, item.received_ms)) {
				comm_link_count(COMM_PORT_CAN3, COMM_LINK_RX_TIMEOUTS);
				comm_link_count(COMM_PORT_CAN3, COMM_LINK_RX_DROPPED);
			} else if (reassembly.active && reassembly.token != item.frame.data[7]) {
				comm_link_count(COMM_PORT_CAN3, COMM_LINK_RX_DROPPED);
			}
		}
		int err = comm_can_rx_feed(&reassembly, sequence,
					   item.frame.data, item.frame.dlc,
					   item.received_ms, &message);

		if (err == 1) {
			err = comm_router_submit_at_generation(COMM_PORT_CAN3, &message, generation);
			if (err != 0) {
				comm_link_count(COMM_PORT_CAN3, COMM_LINK_RX_DROPPED);
			}
		} else if (err < 0) {
			comm_link_count(COMM_PORT_CAN3, COMM_LINK_RX_DROPPED);
			if (err == -ETIMEDOUT) {
				comm_link_count(COMM_PORT_CAN3, COMM_LINK_RX_TIMEOUTS);
			} else if (err == -EBADMSG) {
				comm_link_count(COMM_PORT_CAN3, COMM_LINK_CRC_ERRORS);
			}
		}
	}
}

int comm_can_link_start(void)
{
	const struct can_filter filter = {.id = COMM_CAN_RX_BASE, .mask = COMM_CAN_ID_MASK};
	int err;

	if (initialized) {
		return -EALREADY;
	}
	if (!device_is_ready(can_dev)) {
		return -ENODEV;
	}
	err = can_set_bitrate(can_dev, 500000U);
	if (err != 0) {
		return err;
	}
	err = can_set_mode(can_dev, IS_ENABLED(CONFIG_COMM_CAN_TEST_LOOPBACK) ?
			   CAN_MODE_LOOPBACK : CAN_MODE_NORMAL);
	if (err != 0) {
		return err;
	}
	err = can_add_rx_filter(can_dev, received, NULL, &filter);
	if (err < 0) {
		return err;
	}
	initialized = true;
	k_tid_t tid = k_thread_create(&rx_thread, can_rx_stack, K_THREAD_STACK_SIZEOF(can_rx_stack),
				     rx_entry, NULL, NULL, NULL, 5, 0, K_NO_WAIT);

	/* Thread name is diagnostic only; failure does not affect adapter operation. */
	(void)k_thread_name_set(tid, "can3_rx");
	tid = k_thread_create(&tx_thread, can_tx_stack, K_THREAD_STACK_SIZEOF(can_tx_stack),
			      tx_entry, NULL, NULL, NULL, 6, 0, K_NO_WAIT);
	(void)k_thread_name_set(tid, "can3_tx");
	LOG_INF("CAN3 adapter enabled: 500 kbit/s, RX 0x4xx, TX 0x5xx");
	return 0;
}
