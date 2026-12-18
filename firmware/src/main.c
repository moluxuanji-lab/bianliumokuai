/* SPDX-License-Identifier: Apache-2.0 */
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <comm/router.h>
#include <comm/links.h>
#include <comm/usb_link.h>

LOG_MODULE_REGISTER(comm_main, LOG_LEVEL_INF);

static const struct gpio_dt_spec led = GPIO_DT_SPEC_GET(DT_ALIAS(led0), gpios);
static const struct gpio_dt_spec usb_power =
	GPIO_DT_SPEC_GET(DT_PATH(zephyr_user), usb_power_gpios);
static const struct gpio_dt_spec rs485_de =
	GPIO_DT_SPEC_GET(DT_PATH(zephyr_user), rs485_de_gpios);
static const struct gpio_dt_spec usb_oc =
	GPIO_DT_SPEC_GET(DT_PATH(zephyr_user), usb_oc_gpios);

int main(void)
{
	bool fault = false;
	bool led_on = false;
	bool led_ready = gpio_is_ready_dt(&led);

	if (!gpio_is_ready_dt(&usb_power) || !gpio_is_ready_dt(&rs485_de) ||
	    !gpio_is_ready_dt(&usb_oc)) {
		LOG_ERR("Safety GPIO device unavailable");
		fault = true;
	} else if (gpio_pin_configure_dt(&usb_power, GPIO_OUTPUT_INACTIVE) != 0 ||
		   gpio_pin_configure_dt(&rs485_de, GPIO_OUTPUT_INACTIVE) != 0 ||
		   gpio_pin_configure_dt(&usb_oc, GPIO_INPUT) != 0) {
		LOG_ERR("Safety GPIO initialization failed");
		fault = true;
	}
	if (!led_ready || gpio_pin_configure_dt(&led, GPIO_OUTPUT_INACTIVE) != 0) {
		LOG_ERR("D6 initialization failed");
		led_ready = false;
		fault = true;
	}
	if (comm_router_init() != 0) {
		LOG_ERR("Router initialization failed");
		fault = true;
	}
	if (IS_ENABLED(CONFIG_COMM_M1)) {
		int err = comm_udp_link_start();

		if (err != 0) {
			LOG_ERR("UDP adapter unavailable (%d)", err);
		}
		err = comm_can_link_start();
		if (err != 0) {
			LOG_ERR("CAN3 adapter unavailable (%d)", err);
		}
	}
	if (IS_ENABLED(CONFIG_COMM_M2) && !fault) {
		int err = comm_usb_link_start();

		if (err != 0) {
			LOG_ERR("USB adapter unavailable (%d)", err);
		}
	}
	LOG_INF("Bianliu %s: M2 adapters initialized; hardware validation pending", COMM_APP_VERSION);
	LOG_INF("USB VBUS disabled; RS485 DE inactive; D6 indicates degraded mode");
	while (true) {
		if (led_ready) {
			led_on = !led_on;
			if (gpio_pin_set_dt(&led, led_on ? 1 : 0) != 0) {
				LOG_ERR("D6 write failed");
				led_ready = false;
				fault = true;
			}
		}
		k_sleep(K_MSEC(fault ? 125 : 500));
	}
	return 0;
}
