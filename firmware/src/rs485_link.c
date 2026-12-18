/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/atomic.h>
#include <comm/links.h>
#include <comm/rs485_backend.h>
#include <comm/rs485_link.h>
#include <comm/rs485_transport.h>

LOG_MODULE_REGISTER(comm_rs485, LOG_LEVEL_INF);
#define ADU_TX_TIMEOUT_MS 200
#define RETRY_DELAY_MS 250
struct received_adu {
	uint8_t bytes[COMM_RS485_MAX_ADU];
	uint16_t length;
	uint32_t generation;
	int64_t received_ms;
};
K_MSGQ_DEFINE(rs485_rx_queue, sizeof(struct received_adu), 4, 4);
K_MUTEX_DEFINE(rs485_control);
K_THREAD_STACK_DEFINE(rs485_stack, 4096);
static struct k_thread rs485_thread;
static struct comm_rs485_rx reassembly;
static uint8_t tx_adu[COMM_RS485_MAX_ADU];
static atomic_t accepting, rx_generation, rx_invalid, completion, fatal_error;
static bool started, backend_active, quarantined, tx_active, tx_waiting, cancelling;
static uint32_t observed_generation, tx_generation;
static uint8_t token, tx_token, tx_sequence, tx_count;
static uint16_t tx_payload_length;
static int64_t resume_after, message_deadline, adu_deadline;

int comm_rs485_link_rx_adu(const uint8_t *adu, size_t length)
{
	if (adu == NULL || length > COMM_RS485_MAX_ADU) {
		comm_link_count(COMM_PORT_RS485, COMM_LINK_RX_DROPPED);
		atomic_set(&rx_invalid, 1);
		return adu == NULL ? -EINVAL : -EMSGSIZE;
	}
	struct received_adu item = {
		.length = length, .generation = (uint32_t)atomic_get(&rx_generation),
		.received_ms = k_uptime_get(),
	};

	if (!atomic_get(&accepting)) {
		comm_link_count(COMM_PORT_RS485, COMM_LINK_FILTERED);
		return -ENETDOWN;
	}
	memcpy(item.bytes, adu, length);
	if (k_msgq_put(&rs485_rx_queue, &item, K_NO_WAIT) != 0) {
		comm_link_count(COMM_PORT_RS485, COMM_LINK_RX_DROPPED);
		atomic_set(&rx_invalid, 1);
		return -ENOSPC;
	}
	return 0;
}

void comm_rs485_link_complete(int result)
{
	atomic_set(&completion, result == 0 ? 1 : result);
}

void comm_rs485_link_rx_error(int error)
{
	comm_link_count(COMM_PORT_RS485, COMM_LINK_RX_DROPPED);
	if (error == -EIO) {
		comm_link_count(COMM_PORT_RS485, COMM_LINK_DRIVER_ERRORS);
	}
	atomic_set(&rx_invalid, 1);
}

void comm_rs485_link_fault(void)
{
	atomic_set(&fatal_error, 1);
}

static void finish_tx(int result)
{
	(void)comm_router_report_tx(COMM_PORT_RS485, tx_payload_length, result);
	tx_active = false;
	tx_waiting = false;
	cancelling = false;
}

static void invalidate(void)
{
	atomic_clear(&accepting);
	(void)comm_router_set_ready(COMM_PORT_RS485, false);
	(void)comm_rs485_hw_set_enabled(false);
	backend_active = false;
	k_msgq_purge(&rs485_rx_queue);
	if (reassembly.active) {
		comm_link_count(COMM_PORT_RS485, COMM_LINK_RX_DROPPED);
	}
	comm_rs485_rx_reset(&reassembly);
	if (tx_active) {
		if (tx_waiting) {
			cancelling = true;
			comm_rs485_hw_cancel();
		} else {
			finish_tx(-ECANCELED);
		}
	}
	(void)comm_link_port_state(COMM_PORT_RS485, &observed_generation);
	resume_after = k_uptime_get() + RETRY_DELAY_MS;
}

static void quarantine(void)
{
	if (!quarantined) {
		LOG_ERR("RS485 quarantined; DE inactive; system reset required");
	}
	quarantined = true;
	comm_rs485_hw_cancel();
	invalidate();
}

static void receive(void)
{
	struct received_adu item;
	const struct comm_message *message;

	if (atomic_set(&rx_invalid, 0)) {
		comm_rs485_rx_reset(&reassembly);
		k_msgq_purge(&rs485_rx_queue);
	}
	for (unsigned int n = 0U; n < 4U; n++) {
		if (atomic_get(&rx_invalid)) {
			comm_rs485_rx_reset(&reassembly);
			k_msgq_purge(&rs485_rx_queue);
			break;
		}
		if (k_msgq_get(&rs485_rx_queue, &item, K_NO_WAIT) != 0) {
			break;
		}
		if (item.generation != observed_generation || !atomic_get(&accepting)) {
			comm_rs485_rx_reset(&reassembly);
			continue;
		}
		comm_link_count(COMM_PORT_RS485, COMM_LINK_RX_FRAMES);
		if (comm_rs485_rx_expire(&reassembly, item.received_ms)) {
			comm_link_count(COMM_PORT_RS485, COMM_LINK_RX_TIMEOUTS);
			comm_link_count(COMM_PORT_RS485, COMM_LINK_RX_DROPPED);
		}
		bool replaced = reassembly.active && item.length >= COMM_RS485_ADU_OVERHEAD &&
			item.bytes[0] == CONFIG_COMM_RS485_BOARD_ADDR &&
			item.bytes[1] == COMM_RS485_FUNCTION && item.bytes[2] != reassembly.token &&
			item.bytes[7] == 0U && item.bytes[8] == 0U;
		int err = comm_rs485_rx_feed(&reassembly, item.bytes, item.length,
			CONFIG_COMM_RS485_BOARD_ADDR, item.received_ms, &message);

		if (replaced && err >= 0) {
			comm_link_count(COMM_PORT_RS485, COMM_LINK_RX_DROPPED);
		}

		if (err == 1) {
			if (atomic_get(&rx_invalid)) {
				comm_rs485_rx_reset(&reassembly);
				k_msgq_purge(&rs485_rx_queue);
				break;
			}
			if (comm_router_submit_at_generation(COMM_PORT_RS485, message,
						    observed_generation) != 0) {
				comm_link_count(COMM_PORT_RS485, COMM_LINK_RX_DROPPED);
			}
		} else if (err == -ENOMSG) {
			comm_link_count(COMM_PORT_RS485, COMM_LINK_FILTERED);
		} else if (err < 0) {
			comm_link_count(COMM_PORT_RS485, COMM_LINK_RX_DROPPED);
			if (err == -EBADMSG) {
				comm_link_count(COMM_PORT_RS485, COMM_LINK_CRC_ERRORS);
			}
		}
	}
	if (k_msgq_num_used_get(&rs485_rx_queue) == 0U &&
	    comm_rs485_rx_expire(&reassembly, k_uptime_get())) {
		comm_link_count(COMM_PORT_RS485, COMM_LINK_RX_TIMEOUTS);
		comm_link_count(COMM_PORT_RS485, COMM_LINK_RX_DROPPED);
	}
}

static void service(struct comm_message *tx_message)
{
	uint32_t generation;
	bool enabled = comm_link_port_state(COMM_PORT_RS485, &generation);

	comm_rs485_hw_poll();
	if (atomic_set(&fatal_error, 0) && !quarantined) {
		comm_link_count(COMM_PORT_RS485, COMM_LINK_DRIVER_ERRORS);
		if (tx_active) {
			finish_tx(-EIO);
		}
		quarantine();
	}
	if (generation != observed_generation || (!enabled && backend_active)) {
		invalidate();
	}
	if (tx_waiting) {
		int result = (int)atomic_set(&completion, 0);

		if (result != 0) {
			tx_waiting = false;
			if (cancelling || result != 1) {
				int err = result == 1 ? -ECANCELED : result;

				finish_tx(err);
				if (err != -ECANCELED) {
					comm_link_count(COMM_PORT_RS485, COMM_LINK_DRIVER_ERRORS);
					quarantine();
				}
			} else {
				comm_link_count(COMM_PORT_RS485, COMM_LINK_TX_FRAMES);
				if (++tx_sequence == tx_count) {
					finish_tx(0);
				}
			}
		} else if (k_uptime_get() >= adu_deadline) {
			comm_link_count(COMM_PORT_RS485, COMM_LINK_TX_TIMEOUTS);
			finish_tx(-ETIMEDOUT);
			quarantine();
		}
	}
	if (quarantined) {
		return;
	}
	if (enabled && !backend_active && !tx_waiting && k_uptime_get() >= resume_after) {
		int err = comm_rs485_hw_set_enabled(true);

		if (err == 0) {
			backend_active = true;
			atomic_set(&rx_generation, observed_generation);
			atomic_set(&accepting, 1);
			(void)comm_router_set_ready(COMM_PORT_RS485, true);
			comm_link_count(COMM_PORT_RS485, COMM_LINK_RESTARTS);
		} else {
			comm_link_count(COMM_PORT_RS485, COMM_LINK_DRIVER_ERRORS);
			quarantine();
			return;
		}
	}
	if (!enabled || !backend_active) {
		return;
	}
	receive();
	if (!tx_active && !reassembly.active && comm_router_take_tx_tagged(COMM_PORT_RS485, tx_message,
						    &tx_generation) == 0) {
		tx_active = true;
		tx_sequence = 0U;
		tx_count = comm_rs485_fragment_count(tx_message->length);
		tx_payload_length = tx_message->length;
		tx_token = token++;
		message_deadline = k_uptime_get() + COMM_RS485_REASSEMBLY_MS;
	}
	if (tx_active && !tx_waiting) {
		if (tx_generation != observed_generation) {
			finish_tx(-ECANCELED);
		} else if (k_uptime_get() >= message_deadline) {
			comm_link_count(COMM_PORT_RS485, COMM_LINK_TX_TIMEOUTS);
			finish_tx(-ETIMEDOUT);
		} else if (!reassembly.active && comm_rs485_hw_idle()) {
			size_t length;
			int err = comm_rs485_encode_fragment(tx_message, CONFIG_COMM_RS485_PEER_ADDR,
				tx_token, tx_sequence, tx_adu, sizeof(tx_adu), &length);

			atomic_clear(&completion);
			if (err == 0) {
				err = comm_rs485_hw_send(tx_adu, length);
			}
			if (err == 0) {
				tx_waiting = true;
				adu_deadline = k_uptime_get() + ADU_TX_TIMEOUT_MS;
			} else if (err != -EAGAIN) {
				comm_link_count(COMM_PORT_RS485, COMM_LINK_DRIVER_ERRORS);
				finish_tx(err);
				quarantine();
			}
		}
	}
}

static void worker(void *a, void *b, void *c)
{
	struct comm_message tx_message;

	ARG_UNUSED(a); ARG_UNUSED(b); ARG_UNUSED(c);
	while (true) {
		k_mutex_lock(&rs485_control, K_FOREVER);
		service(&tx_message);
		k_mutex_unlock(&rs485_control);
		k_msleep(1);
	}
}

int comm_rs485_link_start(void)
{
	if (started) {
		return -EALREADY;
	}
	int err = comm_rs485_hw_init();

	if (err != 0) {
		return err;
	}
	(void)comm_link_port_state(COMM_PORT_RS485, &observed_generation);
	comm_rs485_rx_reset(&reassembly);
	started = true;
	k_thread_create(&rs485_thread, rs485_stack, K_THREAD_STACK_SIZEOF(rs485_stack),
			worker, NULL, NULL, NULL, 5, 0, K_NO_WAIT);
	k_thread_name_set(&rs485_thread, "rs485");
	return 0;
}

void comm_rs485_get_status(struct comm_rs485_status *status)
{
	k_mutex_lock(&rs485_control, K_FOREVER);
	*status = (struct comm_rs485_status){.started = started,
		.ready = backend_active && !quarantined, .tx_active = tx_active,
		.quarantined = quarantined};
	k_mutex_unlock(&rs485_control);
}

#if defined(CONFIG_ZTEST)
void comm_rs485_test_reset(void)
{
	k_mutex_lock(&rs485_control, K_FOREVER);
	comm_rs485_hw_cancel();
	(void)comm_rs485_hw_set_enabled(false);
	(void)comm_router_set_ready(COMM_PORT_RS485, false);
	(void)comm_link_port_state(COMM_PORT_RS485, &observed_generation);
	backend_active = false; quarantined = false; tx_active = false;
	tx_waiting = false; cancelling = false; resume_after = 0;
	atomic_clear(&accepting); atomic_clear(&completion); atomic_clear(&rx_invalid);
	atomic_clear(&fatal_error);
	comm_rs485_rx_reset(&reassembly); k_msgq_purge(&rs485_rx_queue);
	k_mutex_unlock(&rs485_control);
}
#endif
