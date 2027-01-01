/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <zephyr/logging/log.h>
#include <router.h>
#include <startup.h>

LOG_MODULE_REGISTER(comm_main);

void comm_startup_init(const struct comm_startup_io *io, void *ctx,
		       struct comm_startup_state *state)
{
	state->fault = false;
	state->led_ready = io->is_ready(ctx, COMM_STARTUP_PIN_LED);
	state->led_on = false;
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
	if (!state->led_ready ||
	    io->configure(ctx, COMM_STARTUP_PIN_LED,
			  COMM_STARTUP_CONFIG_OUTPUT_INACTIVE) != 0) {
		LOG_ERR("D6 initialization failed");
		state->led_ready = false;
		state->fault = true;
	}
	if (io->init_router(ctx) != 0) {
		LOG_ERR("Router initialization failed");
		state->fault = true;
	} else {
		state->router_ready = true;
	}

	if (!state->led_ready) {
		LOG_ERR("Bianliu %s: initialization fault; D6 unavailable", COMM_APP_VERSION);
	} else if (state->fault) {
		LOG_ERR("Bianliu %s: initialization fault; D6 blinks at 4 Hz", COMM_APP_VERSION);
	} else {
		LOG_INF("Bianliu %s: ready; physical communication links disabled",
			COMM_APP_VERSION);
		LOG_INF("USB VBUS disabled; RS485 DE inactive; D6 indicates degraded mode");
	}
}

uint32_t comm_startup_blink(const struct comm_startup_io *io, void *ctx,
			    struct comm_startup_state *state)
{
	if (state->led_ready) {
		state->led_on = !state->led_on;
		if (io->set(ctx, COMM_STARTUP_PIN_LED, state->led_on) != 0) {
			LOG_ERR("D6 write failed");
			state->led_ready = false;
			state->fault = true;
		}
	}
	return state->fault ? 125U : 500U;
}
