/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <zephyr/logging/log.h>
#include <router.h>
#include <startup.h>

LOG_MODULE_REGISTER(comm_main);

void comm_startup_init(const struct comm_startup_io *io, void *ctx,
		       struct comm_startup_state *state)
{
	state->fault = false;
	state->led_ready = false;
	state->router_ready = false;

	if (!io->is_ready(ctx, COMM_STARTUP_PIN_USB_POWER) ||
	    !io->is_ready(ctx, COMM_STARTUP_PIN_RS485_DE) ||
	    !io->is_ready(ctx, COMM_STARTUP_PIN_USB_OC)) {
		LOG_ERR("Safety GPIO device unavailable");
		state->fault = true;
	} else if (io->configure(ctx, COMM_STARTUP_PIN_USB_POWER,
				 COMM_STARTUP_CONFIG_OUTPUT_INACTIVE) != 0 ||
		   io->configure(ctx, COMM_STARTUP_PIN_RS485_DE,
				 COMM_STARTUP_CONFIG_OUTPUT_INACTIVE) != 0 ||
		   io->configure(ctx, COMM_STARTUP_PIN_USB_OC, COMM_STARTUP_CONFIG_INPUT) != 0) {
		LOG_ERR("Safety GPIO initialization failed");
		state->fault = true;
	}
	int led_err = io->led_init(ctx);

	if (led_err != 0) {
		LOG_ERR("D6 initialization failed (%d)", led_err);
		state->fault = true;
	} else {
		state->led_ready = true;
	}
	if (io->init_router(ctx) != 0) {
		LOG_ERR("Router initialization failed");
		state->fault = true;
	} else {
		state->router_ready = true;
	}
	if (state->led_ready) {
		led_err = io->led_set_mode(ctx, state->fault
						       ? COMM_STARTUP_LED_FAULT
						       : COMM_STARTUP_LED_RUNNING);
		if (led_err != 0) {
			LOG_ERR("D6 mode setup failed (%d)", led_err);
			state->led_ready = false;
			state->fault = true;
		}
	}

	if (!state->led_ready) {
		LOG_ERR("Bianliu %s: initialization fault; D6 unavailable", COMM_APP_VERSION);
	} else if (state->fault) {
		LOG_ERR("Bianliu %s: initialization fault; D6 blinks at 4 Hz", COMM_APP_VERSION);
	} else {
		LOG_INF("Bianliu %s: ready; physical communication links disabled",
			COMM_APP_VERSION);
		LOG_INF("USB VBUS disabled; RS485 DE inactive; D6 running blink at 1 Hz");
	}
}
