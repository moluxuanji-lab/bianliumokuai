/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef BIANLIU_COMM_STARTUP_H_
#define BIANLIU_COMM_STARTUP_H_

#include <stdbool.h>
#include <stdint.h>

enum comm_startup_pin {
	COMM_STARTUP_PIN_USB_POWER,
	COMM_STARTUP_PIN_RS485_DE,
	COMM_STARTUP_PIN_USB_OC,
	COMM_STARTUP_PIN_LED,
	COMM_STARTUP_PIN_COUNT,
};

enum comm_startup_pin_config {
	COMM_STARTUP_CONFIG_OUTPUT_INACTIVE,
	COMM_STARTUP_CONFIG_INPUT,
};

struct comm_startup_io {
	bool (*is_ready)(void *ctx, enum comm_startup_pin pin);
	int (*configure)(void *ctx, enum comm_startup_pin pin,
			 enum comm_startup_pin_config config);
	int (*set)(void *ctx, enum comm_startup_pin pin, bool value);
	int (*init_router)(void *ctx);
};

struct comm_startup_state {
	bool fault;
	bool led_ready;
	bool led_on;
	bool router_ready;
};

void comm_startup_init(const struct comm_startup_io *io, void *ctx,
		       struct comm_startup_state *state);
uint32_t comm_startup_blink(const struct comm_startup_io *io, void *ctx,
			    struct comm_startup_state *state);

#endif /* BIANLIU_COMM_STARTUP_H_ */
