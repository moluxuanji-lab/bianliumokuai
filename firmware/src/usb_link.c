/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/logging/log.h>
#include <comm/links.h>
#include <comm/stream.h>
#include <comm/usb_backend.h>
#include <comm/usb_link.h>

LOG_MODULE_REGISTER(comm_usb, LOG_LEVEL_INF);

enum { CONFIGURED, DTR, OVERCURRENT, QUARANTINED, HAD_SESSION, ACCEPTING };
struct rx_chunk {
	uint8_t bytes[64];
	uint16_t length;
	uint32_t generation;
	int64_t timestamp;
};
K_MSGQ_DEFINE(usb_rx_queue, sizeof(struct rx_chunk), 32, 4);
K_MUTEX_DEFINE(control_lock);
K_THREAD_STACK_DEFINE(usb_stack, 5120);
static struct k_thread usb_thread;
static atomic_t state, rx_generation, completion;
static bool started, powered, controller_on, busy, quarantine_logged;
static uint32_t session_generation;
static int64_t deadline;
static struct comm_stream stream;
static struct comm_message tx_message;
static uint8_t tx_wire[COMM_MAX_WIRE_SIZE];

static void quarantine(void)
{
	atomic_set_bit(&state, QUARANTINED);
	atomic_clear_bit(&state, ACCEPTING);
	(void)comm_router_set_ready(COMM_PORT_USB, false);
}

void comm_usb_link_event(enum comm_usb_event event)
{
	switch (event) {
	case COMM_USB_CONFIGURED:
		atomic_set_bit(&state, CONFIGURED);
		atomic_set_bit(&state, HAD_SESSION);
		break;
	case COMM_USB_OPEN:
		atomic_set_bit(&state, DTR);
		break;
	case COMM_USB_CLOSED:
		if (atomic_test_and_clear_bit(&state, DTR)) {
			quarantine();
		}
		break;
	case COMM_USB_RESET:
		atomic_clear_bit(&state, CONFIGURED);
		atomic_clear_bit(&state, DTR);
		if (atomic_test_bit(&state, HAD_SESSION)) {
			quarantine();
		}
		break;
	case COMM_USB_FAULT:
		atomic_set_bit(&state, OVERCURRENT);
		__fallthrough;
	case COMM_USB_LOST:
	case COMM_USB_ERROR:
		quarantine();
		break;
	}
}

void comm_usb_link_rx(const uint8_t *bytes, size_t length)
{
	while (length != 0U) {
		struct rx_chunk chunk = {
			.length = MIN(length, 64U),
			.generation = (uint32_t)atomic_get(&rx_generation),
			.timestamp = k_uptime_get(),
		};

		if (!atomic_test_bit(&state, ACCEPTING) || atomic_test_bit(&state, QUARANTINED)) {
			comm_link_count(COMM_PORT_USB, COMM_LINK_FILTERED);
			return;
		}
		memcpy(chunk.bytes, bytes, chunk.length);
		if (k_msgq_put(&usb_rx_queue, &chunk, K_NO_WAIT) != 0) {
			comm_link_count(COMM_PORT_USB, COMM_LINK_RX_DROPPED);
			/* Unknown number of bytes lost: never join two message tails. */
			quarantine();
			return;
		}
		bytes += chunk.length;
		length -= chunk.length;
	}
}

void comm_usb_link_accepted(int result)
{
	atomic_set(&completion, result == 0 ? 1 : result);
}

static int submit(const struct comm_message *message, void *user)
{
	uint32_t *generation = user;

	comm_link_count(COMM_PORT_USB, COMM_LINK_RX_FRAMES);
	return comm_router_submit_at_generation(COMM_PORT_USB, message, *generation);
}

static void finish_tx(int result)
{
	(void)comm_router_report_tx(COMM_PORT_USB, tx_message.length, result);
	comm_link_count(COMM_PORT_USB, result == 0 ? COMM_LINK_TX_FRAMES :
			COMM_LINK_DRIVER_ERRORS);
	busy = false;
}

static void stop_session(void)
{
	atomic_clear_bit(&state, ACCEPTING);
	(void)comm_router_set_ready(COMM_PORT_USB, false);
	comm_usb_hw_cancel();
	if (busy) {
		finish_tx(-ECANCELED);
	}
	if (controller_on) {
		if (comm_usb_hw_disable() != 0) {
			comm_link_count(COMM_PORT_USB, COMM_LINK_DRIVER_ERRORS);
		}
		controller_on = false;
	}
	if (comm_usb_hw_power(false) != 0) {
		comm_link_count(COMM_PORT_USB, COMM_LINK_DRIVER_ERRORS);
	}
	powered = false;
	atomic_clear_bit(&state, CONFIGURED);
	atomic_clear_bit(&state, DTR);
	k_msgq_purge(&usb_rx_queue);
	comm_stream_reset(&stream);
}

static void service(void)
{
	uint32_t generation;
	bool enabled = comm_link_port_state(COMM_PORT_USB, &generation);
	int oc = comm_usb_hw_overcurrent();

	if (oc != 0) {
		comm_usb_link_event(oc > 0 ? COMM_USB_FAULT : COMM_USB_ERROR);
	}
	if (powered && (!enabled || generation != session_generation)) {
		quarantine();
	}
	if (atomic_test_bit(&state, QUARANTINED)) {
		if (!quarantine_logged) {
			LOG_ERR("USB quarantined (overcurrent=%u); system reset required",
				atomic_test_bit(&state, OVERCURRENT));
			quarantine_logged = true;
		}
		if (powered || controller_on || busy) {
			stop_session();
		}
		return;
	}
	bool ready = powered && enabled && atomic_test_bit(&state, CONFIGURED) &&
		     atomic_test_bit(&state, DTR) && !atomic_test_bit(&state, QUARANTINED);

	(void)comm_router_set_ready(COMM_PORT_USB, ready);
	atomic_set(&rx_generation, generation);
	atomic_set_bit_to(&state, ACCEPTING, ready);
	if (!ready) {
		return;
	}
	struct rx_chunk chunk;
	uint32_t old_crc = stream.crc_errors;
	uint32_t old_invalid = stream.invalid;
	uint32_t old_timeout = stream.timeouts;
	uint32_t old_rejected = stream.rejected;

	/* Bounded work per iteration so RX cannot starve TX/control. */
	for (unsigned int i = 0U; i < 8U; i++) {
		if (k_msgq_get(&usb_rx_queue, &chunk, K_NO_WAIT) != 0) {
			break;
		}
		if (chunk.generation != generation ||
		    !atomic_test_bit(&state, ACCEPTING) || atomic_test_bit(&state, QUARANTINED)) {
			comm_stream_reset(&stream);
			continue;
		}
		(void)comm_stream_feed(&stream, chunk.bytes, chunk.length, chunk.timestamp,
				       submit, &generation);
	}
	/* Do not expire ahead of bytes already received within the deadline. */
	if (k_msgq_num_used_get(&usb_rx_queue) == 0U) {
		comm_stream_expire(&stream, k_uptime_get());
	}
	while (old_crc++ < stream.crc_errors) {
		comm_link_count(COMM_PORT_USB, COMM_LINK_CRC_ERRORS);
	}
	while (old_timeout++ < stream.timeouts) {
		comm_link_count(COMM_PORT_USB, COMM_LINK_RX_TIMEOUTS);
	}
	if (old_invalid != stream.invalid || old_rejected != stream.rejected) {
		comm_link_count(COMM_PORT_USB, COMM_LINK_RX_DROPPED);
	}
	if (busy) {
		int result = (int)atomic_set(&completion, 0);

		if (result != 0) {
			finish_tx(result == 1 ? 0 : result);
		} else if (k_uptime_get() >= deadline) {
			comm_link_count(COMM_PORT_USB, COMM_LINK_TX_TIMEOUTS);
			finish_tx(-ETIMEDOUT);
			quarantine();
		}
	}
	if (!busy && atomic_test_bit(&state, ACCEPTING) && !atomic_test_bit(&state, QUARANTINED) &&
	    comm_router_take_tx_tagged(COMM_PORT_USB, &tx_message, &generation) == 0) {
		size_t length;
		int err = comm_message_encode(&tx_message, tx_wire, sizeof(tx_wire), &length);

		atomic_clear(&completion);
		busy = true;
		deadline = k_uptime_get() + COMM_STREAM_TIMEOUT_MS;
		if (generation != session_generation || !atomic_test_bit(&state, ACCEPTING) ||
		    atomic_test_bit(&state, QUARANTINED)) {
			err = -ECANCELED;
		} else if (err == 0) {
			err = comm_usb_hw_send(tx_wire, length);
		}
		if (err != 0) {
			finish_tx(err);
			quarantine();
		}
	}
}

static void worker(void *a, void *b, void *c)
{
	ARG_UNUSED(a); ARG_UNUSED(b); ARG_UNUSED(c);
	while (true) {
		k_mutex_lock(&control_lock, K_FOREVER);
		service();
		k_mutex_unlock(&control_lock);
		k_sleep(K_MSEC(5));
	}
}

int comm_usb_link_start(void)
{
	if (started) {
		return -EALREADY;
	}
	int err = comm_usb_hw_init();

	if (err != 0) {
		return err;
	}
	comm_stream_init(&stream);
	(void)comm_router_set_ready(COMM_PORT_USB, false);
	started = true;
	k_thread_create(&usb_thread, usb_stack, K_THREAD_STACK_SIZEOF(usb_stack),
			worker, NULL, NULL, NULL, 5, 0, K_NO_WAIT);
	k_thread_name_set(&usb_thread, "comm_usb");
	return 0;
}

int comm_usb_power_set(bool on)
{
	int err = 0;

	if (!started) {
		return -ENODEV;
	}
	k_mutex_lock(&control_lock, K_FOREVER);
	if (!on) {
		if (powered || controller_on) {
			quarantine();
			stop_session();
		}
	} else if (powered) {
		err = -EALREADY;
	} else if (atomic_test_bit(&state, QUARANTINED) ||
		   atomic_test_bit(&state, OVERCURRENT)) {
		err = -EACCES;
	} else if (!comm_link_port_state(COMM_PORT_USB, &session_generation)) {
		err = -EACCES;
	} else if (comm_usb_hw_overcurrent() != 0) {
		comm_usb_link_event(COMM_USB_FAULT);
		err = -EIO;
	} else {
		err = comm_usb_hw_power(true);
		if (err == 0) {
			powered = true;
			err = comm_usb_hw_enable();
			controller_on = err == 0;
		}
		if (err != 0) {
			quarantine();
			stop_session();
		}
	}
	k_mutex_unlock(&control_lock);
	return err;
}

int comm_usb_fault_reset(void)
{
	/* Native CDC FIFO cannot be flushed publicly: restart MCU before reusing it. */
	return -ENOTSUP;
}

void comm_usb_get_status(struct comm_usb_status *s)
{
	k_mutex_lock(&control_lock, K_FOREVER);
	s->powered = powered;
	s->configured = atomic_test_bit(&state, CONFIGURED);
	s->dtr = atomic_test_bit(&state, DTR);
	s->overcurrent = atomic_test_bit(&state, OVERCURRENT);
	s->quarantined = atomic_test_bit(&state, QUARANTINED);
	k_mutex_unlock(&control_lock);
}

#if defined(CONFIG_ZTEST)
void comm_usb_test_reset(void)
{
	k_mutex_lock(&control_lock, K_FOREVER);
	stop_session();
	atomic_clear(&state);
	atomic_clear(&completion);
	comm_stream_init(&stream);
	quarantine_logged = false;
	k_mutex_unlock(&control_lock);
}
#endif
