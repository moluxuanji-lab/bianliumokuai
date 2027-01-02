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
	state->udp_started = false;
	state->can3_started = false;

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

	if (!state->fault && state->router_ready) {
		if (io->start_udp != NULL) {
			int err = io->start_udp(ctx);

			if (err == 0) {
				state->udp_started = true;
			} else {
				LOG_ERR("UDP adapter unavailable (%d)", err);
			}
		}
		if (io->start_can3 != NULL) {
			int err = io->start_can3(ctx);

			if (err == 0) {
				state->can3_started = true;
			} else {
				LOG_ERR("CAN3 adapter unavailable (%d)", err);
			}
		}
	}

	if (!state->led_ready) {
		LOG_ERR("Bianliu %s: initialization fault; D6 unavailable", COMM_APP_VERSION);
	} else if (state->fault) {
		LOG_ERR("Bianliu %s: initialization fault; D6 blinks at 4 Hz", COMM_APP_VERSION);
	} else if (io->start_udp == NULL && io->start_can3 == NULL) {
		LOG_INF("Bianliu %s: ready; physical communication links disabled",
			COMM_APP_VERSION);
		LOG_INF("USB VBUS disabled; RS485 DE inactive; D6 running blink at 1 Hz");
	} else {
		const char *eth_state = io->start_udp == NULL ? "disabled"
					: (state->udp_started ? "up" : "unavailable");
		const char *can3_state = io->start_can3 == NULL ? "disabled"
					 : (state->can3_started ? "up" : "unavailable");

		LOG_INF("Bianliu %s: ready; eth=%s can3=%s", COMM_APP_VERSION,
			eth_state, can3_state);
		LOG_INF("USB VBUS disabled; RS485 DE inactive; D6 running blink at 1 Hz");
	}
}
