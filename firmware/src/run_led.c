/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <errno.h>
#include <zephyr/drivers/led.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <run_led.h>

LOG_MODULE_REGISTER(run_led, LOG_LEVEL_INF);

#define RUN_LED_RUNNING_HALF_PERIOD_MS 500U
#define RUN_LED_FAULT_HALF_PERIOD_MS 125U

static const struct led_dt_spec led = LED_DT_SPEC_GET(DT_ALIAS(led0));
static struct k_spinlock state_lock;
K_MUTEX_DEFINE(run_led_mode_lock);
static enum run_led_mode current_mode = RUN_LED_OFF;
static bool initialized;
static bool led_is_on;

static uint32_t half_period_ms(enum run_led_mode mode)
{
	switch (mode) {
	case RUN_LED_RUNNING:
		return RUN_LED_RUNNING_HALF_PERIOD_MS;
	case RUN_LED_FAULT:
		return RUN_LED_FAULT_HALF_PERIOD_MS;
	default:
		return 0U;
	}
}

static void run_led_work_handler(struct k_work *work)
{
	struct k_work_delayable *delayable = k_work_delayable_from_work(work);
	k_spinlock_key_t key = k_spin_lock(&state_lock);
	enum run_led_mode mode = current_mode;
	bool next_on = !led_is_on;

	k_spin_unlock(&state_lock, key);
	if (mode == RUN_LED_OFF) {
		return;
	}

	int err = next_on ? led_on_dt(&led) : led_off_dt(&led);

	if (err != 0) {
		LOG_ERR("D6 %s failed (%d)", next_on ? "on" : "off", err);
		key = k_spin_lock(&state_lock);
		current_mode = RUN_LED_OFF;
		led_is_on = false;
		k_spin_unlock(&state_lock, key);
		return;
	}

	key = k_spin_lock(&state_lock);
	led_is_on = next_on;
	mode = current_mode;
	k_spin_unlock(&state_lock, key);

	if (mode != RUN_LED_OFF) {
		(void)k_work_reschedule(delayable, K_MSEC(half_period_ms(mode)));
	}
}

K_WORK_DELAYABLE_DEFINE(run_led_work, run_led_work_handler);

int run_led_init(void)
{
	int err = k_mutex_lock(&run_led_mode_lock, K_FOREVER);

	if (err != 0) {
		return err;
	}
	k_spinlock_key_t key = k_spin_lock(&state_lock);

	if (initialized) {
		k_spin_unlock(&state_lock, key);
		err = -EALREADY;
		goto out;
	}
	k_spin_unlock(&state_lock, key);

	if (!led_is_ready_dt(&led)) {
		err = -ENODEV;
		goto out;
	}

	err = led_off_dt(&led);

	if (err != 0) {
		goto out;
	}
	key = k_spin_lock(&state_lock);
	current_mode = RUN_LED_OFF;
	led_is_on = false;
	initialized = true;
	k_spin_unlock(&state_lock, key);
out:
	(void)k_mutex_unlock(&run_led_mode_lock);
	return err;
}

int run_led_set_mode(enum run_led_mode mode)
{
	if (mode != RUN_LED_OFF && mode != RUN_LED_RUNNING && mode != RUN_LED_FAULT) {
		return -EINVAL;
	}

	int err = k_mutex_lock(&run_led_mode_lock, K_FOREVER);

	if (err != 0) {
		return err;
	}
	k_spinlock_key_t key = k_spin_lock(&state_lock);
	bool ready = initialized;
	bool already_active =
		ready && mode != RUN_LED_OFF && current_mode == mode;

	k_spin_unlock(&state_lock, key);
	if (!ready) {
		err = -EACCES;
		goto out;
	}
	if (already_active) {
		err = 0;
		goto out;
	}

	key = k_spin_lock(&state_lock);
	current_mode = RUN_LED_OFF;
	k_spin_unlock(&state_lock, key);

	struct k_work_sync sync;

	(void)k_work_cancel_delayable_sync(&run_led_work, &sync);

	if (mode == RUN_LED_OFF) {
		err = led_off_dt(&led);

		key = k_spin_lock(&state_lock);
		current_mode = RUN_LED_OFF;
		led_is_on = false;
		k_spin_unlock(&state_lock, key);
		goto out;
	}

	err = led_on_dt(&led);

	if (err != 0) {
		key = k_spin_lock(&state_lock);
		current_mode = RUN_LED_OFF;
		led_is_on = false;
		k_spin_unlock(&state_lock, key);
		goto out;
	}

	key = k_spin_lock(&state_lock);
	current_mode = mode;
	led_is_on = true;
	k_spin_unlock(&state_lock, key);
	(void)k_work_reschedule(&run_led_work, K_MSEC(half_period_ms(mode)));
out:
	(void)k_mutex_unlock(&run_led_mode_lock);
	return err;
}

#if defined(CONFIG_ZTEST)
void run_led_test_reset(void)
{
	struct k_work_sync sync;
	int err = k_mutex_lock(&run_led_mode_lock, K_FOREVER);

	if (err != 0) {
		return;
	}
	k_spinlock_key_t key = k_spin_lock(&state_lock);

	current_mode = RUN_LED_OFF;
	initialized = false;
	k_spin_unlock(&state_lock, key);
	(void)k_work_cancel_delayable_sync(&run_led_work, &sync);
	key = k_spin_lock(&state_lock);
	led_is_on = false;
	k_spin_unlock(&state_lock, key);
	(void)k_mutex_unlock(&run_led_mode_lock);
}
#endif
