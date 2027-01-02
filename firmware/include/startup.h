/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef BIANLIU_COMM_STARTUP_H_
#define BIANLIU_COMM_STARTUP_H_

#include <stdbool.h>
#include <stdint.h>

enum comm_startup_pin {
	COMM_STARTUP_PIN_USB_POWER,
	COMM_STARTUP_PIN_RS485_DE,
	COMM_STARTUP_PIN_USB_OC,
	COMM_STARTUP_PIN_COUNT,
};

enum comm_startup_pin_config {
	COMM_STARTUP_CONFIG_OUTPUT_INACTIVE,
	COMM_STARTUP_CONFIG_INPUT,
};

enum comm_startup_led_mode {
	COMM_STARTUP_LED_RUNNING,
	COMM_STARTUP_LED_FAULT,
};

struct comm_startup_io {
	bool (*is_ready)(void *ctx, enum comm_startup_pin pin);
	int (*configure)(void *ctx, enum comm_startup_pin pin,
			 enum comm_startup_pin_config config);
	int (*init_router)(void *ctx);
	int (*led_init)(void *ctx);
	int (*led_set_mode)(void *ctx, enum comm_startup_led_mode mode);
	int (*start_udp)(void *ctx);
	int (*start_can3)(void *ctx);
};

struct comm_startup_state {
	bool fault;
	bool led_ready;
	bool router_ready;
	bool udp_started;
	bool can3_started;
};

void comm_startup_init(const struct comm_startup_io *io, void *ctx,
		       struct comm_startup_state *state);

#endif /* BIANLIU_COMM_STARTUP_H_ */
