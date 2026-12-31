/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <router.h>
#include <startup.h>

static const struct gpio_dt_spec board_pins[COMM_STARTUP_PIN_COUNT] = {
	[COMM_STARTUP_PIN_USB_POWER] =
		GPIO_DT_SPEC_GET(DT_PATH(zephyr_user), usb_power_gpios),
	[COMM_STARTUP_PIN_RS485_DE] =
		GPIO_DT_SPEC_GET(DT_PATH(zephyr_user), rs485_de_gpios),
	[COMM_STARTUP_PIN_USB_OC] =
		GPIO_DT_SPEC_GET(DT_PATH(zephyr_user), usb_oc_gpios),
	[COMM_STARTUP_PIN_LED] = GPIO_DT_SPEC_GET(DT_ALIAS(led0), gpios),
};

static bool board_gpio_is_ready(void *ctx, enum comm_startup_pin pin)
{
	ARG_UNUSED(ctx);
	return gpio_is_ready_dt(&board_pins[pin]);
}

static int board_gpio_configure(void *ctx, enum comm_startup_pin pin,
				enum comm_startup_pin_config config)
{
	gpio_flags_t flags = config == COMM_STARTUP_CONFIG_INPUT
				     ? GPIO_INPUT
				     : GPIO_OUTPUT_INACTIVE;

	ARG_UNUSED(ctx);
	return gpio_pin_configure_dt(&board_pins[pin], flags);
}

static int board_gpio_set(void *ctx, enum comm_startup_pin pin, bool value)
{
	ARG_UNUSED(ctx);
	return gpio_pin_set_dt(&board_pins[pin], value ? 1 : 0);
}

static int board_router_init(void *ctx)
{
	ARG_UNUSED(ctx);
	return comm_router_init();
}

static const struct comm_startup_io board_io = {
	.is_ready = board_gpio_is_ready,
	.configure = board_gpio_configure,
	.set = board_gpio_set,
	.init_router = board_router_init,
};

int main(void)
{
	struct comm_startup_state state;

	comm_startup_init(&board_io, NULL, &state);
	while (true) {
		uint32_t delay_ms = comm_startup_blink(&board_io, NULL, &state);

		k_sleep(K_MSEC(delay_ms));
	}
}
