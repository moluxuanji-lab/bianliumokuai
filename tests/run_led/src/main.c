/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <errno.h>
#include <zephyr/drivers/led/led_fake.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/ztest.h>
#include <run_led.h>

DEFINE_FFF_GLOBALS;

void run_led_test_reset(void);

#define MAX_EVENTS 32U
#define EVENT_TOLERANCE_MS 5

enum led_event {
	LED_EVENT_ON,
	LED_EVENT_OFF,
};

static int64_t event_time_ms[MAX_EVENTS];
static uint8_t event_kind[MAX_EVENTS];
static atomic_t event_count = ATOMIC_INIT(0);
static atomic_t event_overflow = ATOMIC_INIT(0);
static int on_result;
static int off_result;

static size_t recorded_events(void)
{
	return (size_t)atomic_get(&event_count);
}

static void record_event(enum led_event kind)
{
	size_t index = recorded_events();

	if (index < MAX_EVENTS) {
		event_kind[index] = kind;
		event_time_ms[index] = k_uptime_get();
		atomic_inc(&event_count);
	} else {
		atomic_set(&event_overflow, 1);
	}
}

static int record_on(const struct device *dev, uint32_t led)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(led);
	record_event(LED_EVENT_ON);
	return on_result;
}

static int record_off(const struct device *dev, uint32_t led)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(led);
	record_event(LED_EVENT_OFF);
	return off_result;
}

static void reset_recorder(void)
{
	atomic_set(&event_count, 0);
	atomic_set(&event_overflow, 0);
	on_result = 0;
	off_result = 0;
	RESET_FAKE(fake_led_on);
	RESET_FAKE(fake_led_off);
	fake_led_on_fake.custom_fake = record_on;
	fake_led_off_fake.custom_fake = record_off;
}

static void before_each(void *fixture)
{
	ARG_UNUSED(fixture);
	run_led_test_reset();
	reset_recorder();
}

static void after_each(void *fixture)
{
	ARG_UNUSED(fixture);
	run_led_test_reset();
}

static void wait_for_events(size_t expected)
{
	int64_t deadline = k_uptime_get() + 2000;

	while (recorded_events() < expected && k_uptime_get() < deadline) {
		k_sleep(K_MSEC(1));
	}
	zassert_false(atomic_get(&event_overflow));
	zassert_equal(recorded_events(), expected);
}

static void assert_event(size_t index, enum led_event expected)
{
	zassert_true(index < recorded_events());
	zassert_equal(event_kind[index], expected);
}

static void assert_event_delta(size_t earlier, size_t later, int64_t expected_ms)
{
	int64_t actual_ms;

	zassert_true(earlier < recorded_events() && later < recorded_events());
	actual_ms = event_time_ms[later] - event_time_ms[earlier];
	zassert_true(actual_ms >= expected_ms &&
		     actual_ms <= expected_ms + EVENT_TOLERANCE_MS,
		     "expected %lld ms, got %lld ms",
		     (long long)expected_ms, (long long)actual_ms);
}

ZTEST(run_led, test_uninitialized_and_invalid_mode)
{
	zassert_equal(run_led_set_mode(RUN_LED_RUNNING), -EACCES);
	zassert_equal(run_led_set_mode((enum run_led_mode)99), -EINVAL);
	zassert_equal(recorded_events(), 0U);
}

ZTEST(run_led, test_init_failure_and_idempotence)
{
	off_result = -EIO;
	zassert_equal(run_led_init(), -EIO);
	zassert_equal(run_led_set_mode(RUN_LED_RUNNING), -EACCES);
	zassert_equal(fake_led_off_fake.call_count, 1U);

	off_result = 0;
	zassert_ok(run_led_init());
	zassert_equal(run_led_init(), -EALREADY);
	zassert_equal(fake_led_off_fake.call_count, 2U);
	zassert_equal(fake_led_on_fake.call_count, 0U);
	zassert_equal(recorded_events(), 2U);
	assert_event(0U, LED_EVENT_OFF);
	assert_event(1U, LED_EVENT_OFF);
}

ZTEST(run_led, test_running_cadence_and_repeated_update)
{
	zassert_ok(run_led_init());
	zassert_ok(run_led_set_mode(RUN_LED_RUNNING));
	zassert_equal(recorded_events(), 2U);

	k_sleep(K_MSEC(300));
	zassert_ok(run_led_set_mode(RUN_LED_RUNNING));
	zassert_equal(recorded_events(), 2U);
	wait_for_events(3U);
	assert_event(2U, LED_EVENT_OFF);
	assert_event_delta(1U, 2U, 500);

	k_sleep(K_MSEC(300));
	zassert_ok(run_led_set_mode(RUN_LED_RUNNING));
	zassert_equal(recorded_events(), 3U);
	wait_for_events(4U);
	assert_event(3U, LED_EVENT_ON);
	assert_event_delta(2U, 3U, 500);

	zassert_ok(run_led_set_mode(RUN_LED_OFF));
	zassert_equal(recorded_events(), 5U);
	assert_event(4U, LED_EVENT_OFF);
}

ZTEST(run_led, test_fault_cadence_and_repeated_update)
{
	zassert_ok(run_led_init());
	zassert_ok(run_led_set_mode(RUN_LED_FAULT));

	k_sleep(K_MSEC(80));
	zassert_ok(run_led_set_mode(RUN_LED_FAULT));
	wait_for_events(3U);
	assert_event(2U, LED_EVENT_OFF);
	assert_event_delta(1U, 2U, 125);

	k_sleep(K_MSEC(80));
	zassert_ok(run_led_set_mode(RUN_LED_FAULT));
	wait_for_events(4U);
	assert_event(3U, LED_EVENT_ON);
	assert_event_delta(2U, 3U, 125);

	zassert_ok(run_led_set_mode(RUN_LED_OFF));
}

ZTEST(run_led, test_mode_switch_and_off_cancel_old_schedule)
{
	zassert_ok(run_led_init());
	zassert_ok(run_led_set_mode(RUN_LED_RUNNING));

	k_sleep(K_MSEC(300));
	zassert_ok(run_led_set_mode(RUN_LED_FAULT));
	zassert_equal(recorded_events(), 3U);
	assert_event(1U, LED_EVENT_ON);
	assert_event(2U, LED_EVENT_ON);

	wait_for_events(4U);
	assert_event(3U, LED_EVENT_OFF);
	assert_event_delta(2U, 3U, 125);

	k_sleep(K_MSEC(100));
	zassert_equal(recorded_events(), 4U);
	zassert_ok(run_led_set_mode(RUN_LED_OFF));
	zassert_equal(recorded_events(), 5U);
	assert_event(4U, LED_EVENT_OFF);

	k_sleep(K_MSEC(600));
	zassert_equal(recorded_events(), 5U);
}

ZTEST(run_led, test_driver_errors_and_retries)
{
	zassert_ok(run_led_init());

	on_result = -EIO;
	zassert_equal(run_led_set_mode(RUN_LED_RUNNING), -EIO);
	zassert_equal(run_led_set_mode(RUN_LED_RUNNING), -EIO);
	zassert_equal(recorded_events(), 3U);

	on_result = 0;
	zassert_ok(run_led_set_mode(RUN_LED_RUNNING));
	zassert_equal(recorded_events(), 4U);

	off_result = -EIO;
	wait_for_events(5U);
	assert_event(4U, LED_EVENT_OFF);
	k_sleep(K_MSEC(600));
	zassert_equal(recorded_events(), 5U);

	off_result = 0;
	zassert_ok(run_led_set_mode(RUN_LED_RUNNING));
	zassert_equal(recorded_events(), 6U);
	assert_event(5U, LED_EVENT_ON);

	off_result = -EIO;
	zassert_equal(run_led_set_mode(RUN_LED_OFF), -EIO);
	zassert_equal(recorded_events(), 7U);
	assert_event(6U, LED_EVENT_OFF);

	off_result = 0;
	zassert_ok(run_led_set_mode(RUN_LED_OFF));
	zassert_equal(recorded_events(), 8U);
	assert_event(7U, LED_EVENT_OFF);
}

ZTEST(run_led, test_on_failure_during_work_tick)
{
	zassert_ok(run_led_init());
	zassert_ok(run_led_set_mode(RUN_LED_RUNNING));
	wait_for_events(3U);
	assert_event(2U, LED_EVENT_OFF);

	on_result = -EIO;
	wait_for_events(4U);
	assert_event(3U, LED_EVENT_ON);
	k_sleep(K_MSEC(600));
	zassert_equal(recorded_events(), 4U);

	on_result = 0;
	zassert_ok(run_led_set_mode(RUN_LED_RUNNING));
	assert_event(4U, LED_EVENT_ON);
	zassert_ok(run_led_set_mode(RUN_LED_OFF));
	assert_event(5U, LED_EVENT_OFF);
}

ZTEST(run_led, test_on_failure_during_mode_switch)
{
	zassert_ok(run_led_init());
	zassert_ok(run_led_set_mode(RUN_LED_RUNNING));

	on_result = -EIO;
	zassert_equal(run_led_set_mode(RUN_LED_FAULT), -EIO);
	assert_event(2U, LED_EVENT_ON);
	k_sleep(K_MSEC(200));
	zassert_equal(recorded_events(), 3U);

	on_result = 0;
	zassert_ok(run_led_set_mode(RUN_LED_RUNNING));
	zassert_ok(run_led_set_mode(RUN_LED_OFF));
	zassert_equal(recorded_events(), 5U);
}

ZTEST_SUITE(run_led, NULL, NULL, before_each, after_each, NULL);
