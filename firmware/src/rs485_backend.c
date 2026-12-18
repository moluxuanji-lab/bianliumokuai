/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/kernel.h>
#include <comm/rs485_backend.h>
#include <comm/rtu_framer.h>

static const struct device *const serial = DEVICE_DT_GET(DT_ALIAS(comm_rs485));
static const struct gpio_dt_spec de =
	GPIO_DT_SPEC_GET(DT_PATH(zephyr_user), rs485_de_gpios);
static struct k_spinlock backend_lock;
static struct comm_rtu_framer framer;
static bool receiving, transmitting, aborting;
static const uint8_t *tx_bytes;
static size_t tx_length, tx_offset;
static uint32_t last_cycles, callback_failures;
static uint64_t extended_cycles;

/* Called under backend_lock. Polling every millisecond also unfolds cycle32 wrap. */
static uint64_t now_us(void)
{
	uint32_t cycles = k_cycle_get_32();

	extended_cycles += (uint32_t)(cycles - last_cycles);
	last_cycles = cycles;
	return k_cyc_to_us_floor64(extended_cycles);
}

static int emit(const uint8_t *adu, size_t length, void *user)
{
	ARG_UNUSED(user);
	int err = comm_rs485_link_rx_adu(adu, length);

	if (err != 0) {
		callback_failures++;
	}
	return err;
}

static void report_framer_drops(uint32_t old_drops, uint32_t old_callbacks)
{
	uint32_t drops = (framer.dropped - old_drops) - (callback_failures - old_callbacks);

	while (drops-- != 0U) {
		comm_rs485_link_rx_error(-EILSEQ);
	}
}

static void interrupt_handler(const struct device *dev, void *user)
{
	uint8_t byte;
	bool completed = false;
	int result = 0;

	ARG_UNUSED(user);
	(void)uart_irq_update(dev);
	/* Error-only IRQs are not included in STM32 uart_irq_is_pending(). */
	int errors = uart_err_check(dev);
	k_spinlock_key_t key = k_spin_lock(&backend_lock);
	uint32_t old_drops = framer.dropped;
	uint32_t old_callbacks = callback_failures;

	if (errors > 0 && receiving && !transmitting) {
		comm_rtu_framer_reset(&framer);
		/* Do not let an errored byte or its remaining ADU tail become a new frame. */
		framer.last_us = now_us();
		framer.seen = true;
		framer.discard = true;
		comm_rs485_link_rx_error(-EIO);
	}
	while (uart_irq_rx_ready(dev) && uart_fifo_read(dev, &byte, 1) == 1) {
		uint64_t timestamp = now_us();

		if (receiving && !transmitting) {
			(void)comm_rtu_framer_byte(&framer, byte, timestamp, emit, NULL);
		}
	}
	/* RX/error IRQs can arrive with TXE set while the last byte is still shifting. */
	if (uart_irq_tx_ready(dev) && uart_irq_tx_complete(dev)) {
		if (transmitting && !aborting && tx_offset < tx_length) {
			/* One byte per TC IRQ: keep TC armed after the final fifo_fill. */
			int n = uart_fifo_fill(dev, tx_bytes + tx_offset, 1);

			if (n == 1) {
				tx_offset++;
			} else {
				(void)gpio_pin_set_dt(&de, 0);
				uart_irq_tx_disable(dev);
				transmitting = false;
				tx_bytes = NULL;
				comm_rtu_framer_mark_tx_end(&framer, now_us());
				result = -EIO;
				completed = true;
			}
		} else if (uart_irq_tx_complete(dev)) {
			uart_irq_tx_disable(dev);
			if (transmitting) {
				result = aborting ? -ECANCELED : 0;
				if (gpio_pin_set_dt(&de, 0) != 0) {
					result = -EIO;
				}
				comm_rtu_framer_mark_tx_end(&framer, now_us());
				transmitting = false;
				aborting = false;
				tx_bytes = NULL;
				completed = true;
			}
		}
	}
	report_framer_drops(old_drops, old_callbacks);
	k_spin_unlock(&backend_lock, key);
	if (completed) {
		comm_rs485_link_complete(result);
	}
}

int comm_rs485_hw_init(void)
{
	struct uart_config config = {
		.baudrate = 19200, .parity = UART_CFG_PARITY_NONE,
		.stop_bits = UART_CFG_STOP_BITS_1, .data_bits = UART_CFG_DATA_BITS_8,
		.flow_ctrl = UART_CFG_FLOW_CTRL_NONE,
	};

	if (!device_is_ready(serial) || !gpio_is_ready_dt(&de)) {
		return -ENODEV;
	}
	int err = gpio_pin_configure_dt(&de, GPIO_OUTPUT_INACTIVE);

	if (err == 0) {
		err = uart_configure(serial, &config);
	}
	if (err == 0) {
		err = uart_irq_callback_user_data_set(serial, interrupt_handler, NULL);
	}
	if (err == 0) {
		uart_irq_rx_disable(serial);
		uart_irq_tx_disable(serial);
		uart_irq_err_disable(serial);
		comm_rtu_framer_init(&framer);
		last_cycles = k_cycle_get_32();
		extended_cycles = 0U;
	}
	return err;
}

int comm_rs485_hw_set_enabled(bool enabled)
{
	uint8_t discarded;

	uart_irq_rx_disable(serial);
	uart_irq_err_disable(serial);
	k_spinlock_key_t key = k_spin_lock(&backend_lock);

	receiving = false;
	comm_rtu_framer_reset(&framer);
	if (enabled && transmitting) {
		k_spin_unlock(&backend_lock, key);
		return -EBUSY;
	}
	if (enabled) {
		/* RX IRQ is off: drain a bounded amount of stale hardware input natively. */
		for (unsigned int n = 0U; n < 16U; n++) {
			if (uart_poll_in(serial, &discarded) != 0) {
				break;
			}
		}
		(void)uart_err_check(serial);
		comm_rtu_framer_mark_tx_end(&framer, now_us());
		receiving = true;
	}
	k_spin_unlock(&backend_lock, key);
	if (enabled) {
		uart_irq_err_enable(serial);
		uart_irq_rx_enable(serial);
	}
	return 0;
}

void comm_rs485_hw_poll(void)
{
	k_spinlock_key_t key = k_spin_lock(&backend_lock);
	uint64_t timestamp = now_us();
	uint32_t old_drops = framer.dropped;
	uint32_t old_callbacks = callback_failures;

	if (receiving && !transmitting) {
		(void)comm_rtu_framer_poll(&framer, timestamp, emit, NULL);
	}
	report_framer_drops(old_drops, old_callbacks);
	k_spin_unlock(&backend_lock, key);
}

bool comm_rs485_hw_idle(void)
{
	k_spinlock_key_t key = k_spin_lock(&backend_lock);
	bool idle = receiving && !transmitting && comm_rtu_framer_idle(&framer, now_us());

	k_spin_unlock(&backend_lock, key);
	return idle;
}

int comm_rs485_hw_send(const uint8_t *adu, size_t length)
{
	k_spinlock_key_t key = k_spin_lock(&backend_lock);

	if (!receiving || transmitting || !comm_rtu_framer_idle(&framer, now_us())) {
		k_spin_unlock(&backend_lock, key);
		return -EAGAIN;
	}
	int err = gpio_pin_set_dt(&de, 1);

	if (err == 0) {
		tx_bytes = adu; tx_length = length; tx_offset = 0U;
		transmitting = true; aborting = false;
		comm_rtu_framer_reset(&framer);
	}
	k_spin_unlock(&backend_lock, key);
	if (err == 0) {
		k_busy_wait(CONFIG_COMM_RS485_DE_SETUP_US);
		uart_irq_tx_enable(serial);
	}
	return err;
}

void comm_rs485_hw_cancel(void)
{
	k_spinlock_key_t key = k_spin_lock(&backend_lock);

	if (gpio_pin_set_dt(&de, 0) != 0) {
		comm_rs485_link_fault();
	}
	comm_rtu_framer_reset(&framer);
	if (transmitting) {
		/* Do not load more bytes; leave TC armed to drain the current hardware byte. */
		aborting = true;
	} else {
		uart_irq_tx_disable(serial);
	}
	k_spin_unlock(&backend_lock, key);
}
