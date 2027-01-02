/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef BIANLIU_COMM_RUN_LED_H_
#define BIANLIU_COMM_RUN_LED_H_

enum run_led_mode {
	RUN_LED_OFF,
	RUN_LED_RUNNING,
	RUN_LED_FAULT,
};

/** Initialize D6 once from thread context; the LED is left off. */
int run_led_init(void);

/** Set D6 mode from thread context; running and fault modes have 50% duty. */
int run_led_set_mode(enum run_led_mode mode);

#endif /* BIANLIU_COMM_RUN_LED_H_ */
