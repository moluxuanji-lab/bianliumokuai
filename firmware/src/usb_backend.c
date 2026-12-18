/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <string.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/usb/usbd.h>
#include <zephyr/sys/atomic.h>
#include <comm/message.h>
#include <comm/usb_backend.h>

static const struct device *const serial = DEVICE_DT_GET(DT_NODELABEL(comm_usb_uart));
static const struct gpio_dt_spec power =
	GPIO_DT_SPEC_GET(DT_PATH(zephyr_user), usb_power_gpios);
static const struct gpio_dt_spec oc =
	GPIO_DT_SPEC_GET(DT_PATH(zephyr_user), usb_oc_gpios);
static struct gpio_callback oc_callback;
static struct k_spinlock tx_lock;
static uint8_t tx_buffer[COMM_MAX_WIRE_SIZE];
static size_t tx_length, tx_offset;
static atomic_t blocked, opened;

/* Lab-only placeholder IDs. Replace with assigned VID/PID before deployment. */
USBD_DEVICE_DEFINE(comm_usbd, DEVICE_DT_GET(DT_NODELABEL(zephyr_udc0)),
		   CONFIG_COMM_USB_VID, CONFIG_COMM_USB_PID);
USBD_DESC_LANG_DEFINE(comm_lang);
USBD_DESC_MANUFACTURER_DEFINE(comm_manufacturer, "Bianliu development");
USBD_DESC_PRODUCT_DEFINE(comm_product, "Bianliu M2 business CDC");
USBD_DESC_CONFIG_DEFINE(comm_config_desc, "Self-powered business interface");
USBD_CONFIGURATION_DEFINE(comm_config, USB_SCD_SELF_POWERED, 0, &comm_config_desc);

static void lose(enum comm_usb_event event)
{
	atomic_set(&blocked, 1);
	comm_usb_link_event(event);
}

static void overcurrent(const struct device *dev, struct gpio_callback *cb, uint32_t pins)
{
	ARG_UNUSED(dev); ARG_UNUSED(cb); ARG_UNUSED(pins);
	/* STM32 on-chip GPIO: cut output before deferring USB stack operations. */
	(void)gpio_pin_set_dt(&power, 0);
	lose(COMM_USB_FAULT);
}

static void message_callback(struct usbd_context *ctx, const struct usbd_msg *message)
{
	ARG_UNUSED(ctx);
	switch (message->type) {
	case USBD_MSG_CONFIGURATION:
		if (message->status != 0) {
			comm_usb_link_event(COMM_USB_CONFIGURED);
		} else {
			lose(COMM_USB_LOST);
		}
		break;
	case USBD_MSG_CDC_ACM_CONTROL_LINE_STATE: {
		uint32_t dtr = 0U;

		if (uart_line_ctrl_get(serial, UART_LINE_CTRL_DTR, &dtr) != 0) {
			lose(COMM_USB_ERROR);
		} else if (dtr != 0U) {
			atomic_set(&opened, 1);
			comm_usb_link_event(COMM_USB_OPEN);
		} else if (atomic_set(&opened, 0) != 0) {
			lose(COMM_USB_CLOSED);
		}
		break;
	}
	case USBD_MSG_RESET:
		comm_usb_link_event(COMM_USB_RESET);
		break;
	case USBD_MSG_SUSPEND:
	case USBD_MSG_VBUS_REMOVED:
		lose(COMM_USB_LOST);
		break;
	case USBD_MSG_UDC_ERROR:
	case USBD_MSG_STACK_ERROR:
		lose(COMM_USB_ERROR);
		break;
	default:
		break;
	}
}

static void interrupt_handler(const struct device *dev, void *user)
{
	uint8_t bytes[64];

	ARG_UNUSED(user);
	(void)uart_irq_update(dev);
	if (uart_irq_rx_ready(dev)) {
		int n;

		do {
			n = uart_fifo_read(dev, bytes, sizeof(bytes));
			if (n > 0) {
				comm_usb_link_rx(bytes, n);
			}
		} while (n == sizeof(bytes));
	}
	if (uart_irq_tx_ready(dev)) {
		bool done = false;
		k_spinlock_key_t key = k_spin_lock(&tx_lock);

		if (!atomic_get(&blocked) && tx_offset < tx_length) {
			int n = uart_fifo_fill(dev, tx_buffer + tx_offset,
					      MIN(tx_length - tx_offset, 64U));

			if (n > 0) {
				tx_offset += n;
			}
			done = tx_offset == tx_length;
		}
		bool inactive = tx_offset == tx_length || atomic_get(&blocked);

		k_spin_unlock(&tx_lock, key);
		if (inactive) {
			uart_irq_tx_disable(dev);
		}
		if (done) {
			comm_usb_link_accepted(0);
		}
	}
}

int comm_usb_hw_init(void)
{
	if (!device_is_ready(serial) || !gpio_is_ready_dt(&power) || !gpio_is_ready_dt(&oc)) {
		return -ENODEV;
	}
	int err = gpio_pin_configure_dt(&power, GPIO_OUTPUT_INACTIVE);

	if (err == 0) { err = gpio_pin_configure_dt(&oc, GPIO_INPUT); }
	if (err == 0) {
		gpio_init_callback(&oc_callback, overcurrent, BIT(oc.pin));
		err = gpio_add_callback(oc.port, &oc_callback);
	}
	if (err == 0) { err = gpio_pin_interrupt_configure_dt(&oc, GPIO_INT_EDGE_TO_ACTIVE); }
	if (err == 0) { err = uart_irq_callback_user_data_set(serial, interrupt_handler, NULL); }
	if (err == 0) { err = usbd_add_descriptor(&comm_usbd, &comm_lang); }
	if (err == 0) { err = usbd_add_descriptor(&comm_usbd, &comm_manufacturer); }
	if (err == 0) { err = usbd_add_descriptor(&comm_usbd, &comm_product); }
	if (err == 0) { err = usbd_add_configuration(&comm_usbd, USBD_SPEED_FS, &comm_config); }
	if (err == 0) { err = usbd_register_class(&comm_usbd, "cdc_acm_0", USBD_SPEED_FS, 1); }
	if (err == 0) { err = usbd_device_set_code_triple(&comm_usbd, USBD_SPEED_FS,
						     USB_BCC_MISCELLANEOUS, 0x02, 0x01); }
	if (err == 0) { usbd_self_powered(&comm_usbd, true); }
	if (err == 0) { err = usbd_msg_register_cb(&comm_usbd, message_callback); }
	if (err == 0) { err = usbd_init(&comm_usbd); }
	return err;
}

int comm_usb_hw_power(bool on)
{
	unsigned int key = irq_lock();
	int err = 0;

	if (on && (atomic_get(&blocked) || gpio_pin_get_dt(&oc) != 0)) {
		err = -EACCES;
	} else {
		err = gpio_pin_set_dt(&power, on ? 1 : 0);
		if (on && gpio_pin_get_dt(&oc) != 0) {
			(void)gpio_pin_set_dt(&power, 0);
			err = -EIO;
		}
	}
	irq_unlock(key);
	return err;
}

int comm_usb_hw_overcurrent(void) { return gpio_pin_get_dt(&oc); }
int comm_usb_hw_enable(void)
{
	if (atomic_get(&blocked)) { return -EACCES; }
	int err = usbd_enable(&comm_usbd);

	if (err == 0) { uart_irq_rx_enable(serial); }
	return err;
}
int comm_usb_hw_disable(void)
{
	atomic_set(&blocked, 1);
	uart_irq_rx_disable(serial);
	return usbd_disable(&comm_usbd);
}
void comm_usb_hw_cancel(void)
{
	uart_irq_tx_disable(serial);
	k_spinlock_key_t key = k_spin_lock(&tx_lock);

	tx_length = 0U;
	tx_offset = 0U;
	k_spin_unlock(&tx_lock, key);
}
int comm_usb_hw_send(const uint8_t *bytes, size_t length)
{
	if (length > sizeof(tx_buffer) || atomic_get(&blocked)) { return -EIO; }
	k_spinlock_key_t key = k_spin_lock(&tx_lock);

	memcpy(tx_buffer, bytes, length);
	tx_length = length;
	tx_offset = 0U;
	k_spin_unlock(&tx_lock, key);
	uart_irq_tx_enable(serial);
	return 0;
}
