/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <zephyr/drivers/gpio.h>
#include <router.h>
#include <run_led.h>
#include <startup.h>
#if defined(CONFIG_COMM_ETH_CAN3)
#include <links.h>
#endif

static const struct gpio_dt_spec board_pins[COMM_STARTUP_PIN_COUNT] = {
	[COMM_STARTUP_PIN_USB_POWER] =
		GPIO_DT_SPEC_GET(DT_PATH(zephyr_user), usb_power_gpios),
	[COMM_STARTUP_PIN_RS485_DE] =
		GPIO_DT_SPEC_GET(DT_PATH(zephyr_user), rs485_de_gpios),
	[COMM_STARTUP_PIN_USB_OC] =
		GPIO_DT_SPEC_GET(DT_PATH(zephyr_user), usb_oc_gpios),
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

static int board_router_init(void *ctx)
{
	ARG_UNUSED(ctx);
	return comm_router_init();
}

static int board_led_init(void *ctx)
{
	ARG_UNUSED(ctx);
	return run_led_init();
}

static int board_led_set_mode(void *ctx, enum comm_startup_led_mode mode)
{
	ARG_UNUSED(ctx);
	return run_led_set_mode(mode == COMM_STARTUP_LED_FAULT
					? RUN_LED_FAULT
					: RUN_LED_RUNNING);
}

#if defined(CONFIG_COMM_ETH_CAN3)
static int board_udp_start(void *ctx)
{
	ARG_UNUSED(ctx);
	return comm_udp_link_start();
}

static int board_can3_start(void *ctx)
{
	ARG_UNUSED(ctx);
	return comm_can_link_start();
}
#endif

static const struct comm_startup_io board_io = {
	.is_ready = board_gpio_is_ready,
	.configure = board_gpio_configure,
	.init_router = board_router_init,
	.led_init = board_led_init,
	.led_set_mode = board_led_set_mode,
#if defined(CONFIG_COMM_ETH_CAN3)
	.start_udp = board_udp_start,
	.start_can3 = board_can3_start,
#endif
};

int main(void)
{
	struct comm_startup_state state;

	comm_startup_init(&board_io, NULL, &state);
	return 0;
}
