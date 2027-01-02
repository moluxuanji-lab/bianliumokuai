/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log_backend.h>
#include <zephyr/logging/log_backend_std.h>
#include <zephyr/logging/log_output.h>
#include <zephyr/shell/shell.h>
#include <zephyr/shell/shell_dummy.h>
#include <zephyr/ztest.h>
#include <startup.h>

static char captured_log[2048];
static size_t captured_log_len;
static uint8_t capture_scratch[32];

static int capture_chars(uint8_t *data, size_t length, void *ctx)
{
	size_t available;
	size_t copy;

	ARG_UNUSED(ctx);
	available = sizeof(captured_log) - 1U - captured_log_len;
	copy = MIN(length, available);
	memcpy(captured_log + captured_log_len, data, copy);
	captured_log_len += copy;
	captured_log[captured_log_len] = '\0';
	return (int)length;
}

LOG_OUTPUT_DEFINE(capture_output, capture_chars, capture_scratch, sizeof(capture_scratch));

static void capture_process(const struct log_backend *const backend,
			    union log_msg_generic *msg)
{
	log_format_func_t formatter = log_format_func_t_get(LOG_OUTPUT_TEXT);

	ARG_UNUSED(backend);
	formatter(&capture_output, &msg->log, log_backend_std_get_flags());
}

static void capture_panic(const struct log_backend *const backend)
{
	ARG_UNUSED(backend);
	log_backend_std_panic(&capture_output);
}

static const struct log_backend_api capture_api = {
	.process = capture_process,
	.panic = capture_panic,
};

LOG_BACKEND_DEFINE(capture_log_backend, capture_api, true);

struct fake_io {
	bool ready[COMM_STARTUP_PIN_COUNT];
	unsigned int ready_calls[COMM_STARTUP_PIN_COUNT];
	int configure_result[COMM_STARTUP_PIN_COUNT];
	bool configure_called[COMM_STARTUP_PIN_COUNT];
	enum comm_startup_pin_config configure_mode[COMM_STARTUP_PIN_COUNT];
	unsigned int configure_calls;
	int router_result;
	unsigned int router_calls;
	int led_init_result;
	unsigned int led_init_calls;
	int led_set_mode_result;
	unsigned int led_set_mode_calls;
	enum comm_startup_led_mode led_mode;
	int start_udp_result;
	unsigned int start_udp_calls;
	int start_can3_result;
	unsigned int start_can3_calls;
};

static struct fake_io fake;
static const struct shell *shell;

static bool fake_is_ready(void *ctx, enum comm_startup_pin pin)
{
	struct fake_io *io = ctx;

	io->ready_calls[pin]++;
	return io->ready[pin];
}

static int fake_configure(void *ctx, enum comm_startup_pin pin,
			  enum comm_startup_pin_config config)
{
	struct fake_io *io = ctx;

	io->configure_calls++;
	io->configure_called[pin] = true;
	io->configure_mode[pin] = config;
	return io->configure_result[pin];
}

static int fake_router_init(void *ctx)
{
	struct fake_io *io = ctx;

	io->router_calls++;
	return io->router_result;
}

static int fake_led_init(void *ctx)
{
	struct fake_io *io = ctx;

	io->led_init_calls++;
	return io->led_init_result;
}

static int fake_led_set_mode(void *ctx, enum comm_startup_led_mode mode)
{
	struct fake_io *io = ctx;

	io->led_set_mode_calls++;
	io->led_mode = mode;
	return io->led_set_mode_result;
}

static int fake_start_udp(void *ctx)
{
	struct fake_io *io = ctx;

	io->start_udp_calls++;
	return io->start_udp_result;
}

static int fake_start_can3(void *ctx)
{
	struct fake_io *io = ctx;

	io->start_can3_calls++;
	return io->start_can3_result;
}

static const struct comm_startup_io fake_startup_io = {
	.is_ready = fake_is_ready,
	.configure = fake_configure,
	.init_router = fake_router_init,
	.led_init = fake_led_init,
	.led_set_mode = fake_led_set_mode,
};

static const struct comm_startup_io fake_startup_io_with_links = {
	.is_ready = fake_is_ready,
	.configure = fake_configure,
	.init_router = fake_router_init,
	.led_init = fake_led_init,
	.led_set_mode = fake_led_set_mode,
	.start_udp = fake_start_udp,
	.start_can3 = fake_start_can3,
};

static void fake_reset(void)
{
	memset(&fake, 0, sizeof(fake));
	for (enum comm_startup_pin pin = 0; pin < COMM_STARTUP_PIN_COUNT; pin++) {
		fake.ready[pin] = true;
	}
}

static void capture_reset(void)
{
	captured_log_len = 0U;
	captured_log[0] = '\0';
}

static void assert_log_contains(const char *expected)
{
	zassert_not_null(strstr(captured_log, expected),
			 "missing log \"%s\"; captured:\n%s", expected, captured_log);
}

static void assert_log_missing(const char *unexpected)
{
	zassert_is_null(strstr(captured_log, unexpected),
			"unexpected log \"%s\"; captured:\n%s", unexpected, captured_log);
}

static void assert_configured(enum comm_startup_pin pin,
			      enum comm_startup_pin_config config)
{
	zassert_true(fake.configure_called[pin], "pin %d was not configured", pin);
	zassert_equal(fake.configure_mode[pin], config, "pin %d used the wrong mode", pin);
}

static void assert_shell_version_available(void)
{
	size_t size = 0U;
	const char *output;

	shell_backend_dummy_clear_output(shell);
	zassert_ok(shell_execute_cmd(shell, "version"));
	output = shell_backend_dummy_get_output(shell, &size);
	zassert_not_null(output);
	zassert_not_null(strstr(output, "bianliu_comm 0.1.0; protocol=1"),
			 "unexpected version output: %s", output);
}

static void assert_startup_fault_with_led(void)
{
	assert_log_contains("initialization fault; D6 blinks at 4 Hz");
	assert_log_missing("Bianliu 0.1.0: ready");
	assert_log_missing("initialization fault; D6 unavailable");
}

static void assert_safety_gpio_unavailable(enum comm_startup_pin pin)
{
	struct comm_startup_state state;
	unsigned int expected_ready_calls[COMM_STARTUP_PIN_COUNT] = { 0 };

	fake.ready[pin] = false;
	for (enum comm_startup_pin checked = COMM_STARTUP_PIN_USB_POWER;
	     checked <= pin; checked++) {
		expected_ready_calls[checked] = 1U;
	}

	comm_startup_init(&fake_startup_io, &fake, &state);
	zassert_true(state.fault, "pin %d fault was not recorded", pin);
	zassert_true(state.led_ready, "D6 should remain available");
	zassert_true(state.router_ready, "router should still initialize");
	zassert_mem_equal(fake.ready_calls, expected_ready_calls,
			  sizeof(expected_ready_calls));
	zassert_equal(fake.configure_calls, 0U,
		      "safety GPIO configuration should be skipped");
	zassert_equal(fake.led_init_calls, 1U);
	zassert_equal(fake.led_set_mode_calls, 1U);
	zassert_equal(fake.led_mode, COMM_STARTUP_LED_FAULT);
	assert_log_contains("Safety GPIO device unavailable");
	assert_startup_fault_with_led();
	assert_shell_version_available();
}

static void assert_safety_gpio_configure_failure(enum comm_startup_pin pin)
{
	struct comm_startup_state state;
	unsigned int expected_configure_calls = (unsigned int)pin + 1U;

	fake.configure_result[pin] = -EIO;
	comm_startup_init(&fake_startup_io, &fake, &state);
	zassert_true(state.fault, "pin %d fault was not recorded", pin);
	zassert_true(state.led_ready, "D6 should remain available");
	zassert_true(state.router_ready, "router should still initialize");
	zassert_equal(fake.configure_calls, expected_configure_calls);
	for (enum comm_startup_pin configured = COMM_STARTUP_PIN_USB_POWER;
	     configured <= pin; configured++) {
		enum comm_startup_pin_config expected_mode =
			configured == COMM_STARTUP_PIN_USB_OC
				? COMM_STARTUP_CONFIG_INPUT
				: COMM_STARTUP_CONFIG_OUTPUT_INACTIVE;

		assert_configured(configured, expected_mode);
	}
	for (enum comm_startup_pin skipped = pin + 1;
	     skipped < COMM_STARTUP_PIN_COUNT; skipped++) {
		zassert_false(fake.configure_called[skipped],
			      "safety pin %d should have been skipped", skipped);
	}
	zassert_equal(fake.led_init_calls, 1U);
	zassert_equal(fake.led_set_mode_calls, 1U);
	zassert_equal(fake.led_mode, COMM_STARTUP_LED_FAULT);
	assert_log_contains("Safety GPIO initialization failed");
	assert_startup_fault_with_led();
	assert_shell_version_available();
}

static void assert_route_unavailable(const char *command)
{
	size_t size = 0U;
	const char *output;
	int err;

	shell_backend_dummy_clear_output(shell);
	err = shell_execute_cmd(shell, command);
	output = shell_backend_dummy_get_output(shell, &size);
	zassert_equal(err, -EACCES, "%s returned %d", command, err);
	zassert_not_null(output);
	zassert_not_null(strstr(output, "Router unavailable (-13)"),
			 "%s output: %s", command, output);
}

static void *suite_setup(void)
{
	shell = shell_backend_dummy_get_ptr();
	zassert_not_null(shell, "missing dummy shell backend");
	WAIT_FOR(shell_ready(shell), 200000, k_msleep(1));
	zassert_true(shell_ready(shell), "dummy shell backend did not become ready");
	return NULL;
}

static void before(void *fixture)
{
	ARG_UNUSED(fixture);
	capture_reset();
	fake_reset();
	shell_backend_dummy_clear_input(shell);
	shell_backend_dummy_clear_output(shell);
}

ZTEST(startup_faults, test_normal_startup_sets_running_mode)
{
	struct comm_startup_state state;

	comm_startup_init(&fake_startup_io, &fake, &state);
	zassert_false(state.fault);
	zassert_true(state.led_ready);
	zassert_true(state.router_ready);
	assert_configured(COMM_STARTUP_PIN_USB_POWER, COMM_STARTUP_CONFIG_OUTPUT_INACTIVE);
	assert_configured(COMM_STARTUP_PIN_RS485_DE, COMM_STARTUP_CONFIG_OUTPUT_INACTIVE);
	assert_configured(COMM_STARTUP_PIN_USB_OC, COMM_STARTUP_CONFIG_INPUT);
	zassert_equal(fake.led_init_calls, 1U);
	zassert_equal(fake.led_set_mode_calls, 1U);
	zassert_equal(fake.led_mode, COMM_STARTUP_LED_RUNNING);
	assert_log_contains("Bianliu 0.1.0: ready; physical communication links disabled");
	assert_log_contains("USB VBUS disabled; RS485 DE inactive; D6 running blink at 1 Hz");
	assert_log_missing("initialization fault");
	zassert_equal(fake.router_calls, 1U);
}

ZTEST(startup_faults, test_safety_gpio_unavailable_blinks_at_four_hz)
{
	assert_safety_gpio_unavailable(COMM_STARTUP_PIN_USB_POWER);
}

ZTEST(startup_faults, test_safety_gpio_rs485_de_unavailable_blinks_at_four_hz)
{
	assert_safety_gpio_unavailable(COMM_STARTUP_PIN_RS485_DE);
}

ZTEST(startup_faults, test_safety_gpio_usb_oc_unavailable_blinks_at_four_hz)
{
	assert_safety_gpio_unavailable(COMM_STARTUP_PIN_USB_OC);
}

ZTEST(startup_faults, test_safety_gpio_usb_power_configure_failure_blinks_at_four_hz)
{
	assert_safety_gpio_configure_failure(COMM_STARTUP_PIN_USB_POWER);
}

ZTEST(startup_faults, test_safety_gpio_rs485_de_configure_failure_blinks_at_four_hz)
{
	assert_safety_gpio_configure_failure(COMM_STARTUP_PIN_RS485_DE);
}

ZTEST(startup_faults, test_safety_gpio_usb_oc_configure_failure_blinks_at_four_hz)
{
	assert_safety_gpio_configure_failure(COMM_STARTUP_PIN_USB_OC);
}

ZTEST(startup_faults, test_d6_init_failure_logs_fault_without_ready)
{
	struct comm_startup_state state;

	fake.led_init_result = -ENODEV;
	comm_startup_init(&fake_startup_io, &fake, &state);
	zassert_true(state.fault);
	zassert_false(state.led_ready);
	zassert_true(state.router_ready);
	zassert_equal(fake.led_init_calls, 1U);
	zassert_equal(fake.led_set_mode_calls, 0U);
	assert_log_contains("D6 initialization failed (-19)");
	assert_log_contains("initialization fault; D6 unavailable");
	assert_log_missing("Bianliu 0.1.0: ready");
	assert_log_missing("D6 blinks at 4 Hz");
	assert_shell_version_available();
}

ZTEST(startup_faults, test_d6_mode_failure_logs_fault_without_ready)
{
	struct comm_startup_state state;

	fake.led_set_mode_result = -EIO;
	comm_startup_init(&fake_startup_io, &fake, &state);
	zassert_true(state.fault);
	zassert_false(state.led_ready);
	zassert_true(state.router_ready);
	zassert_equal(fake.led_init_calls, 1U);
	zassert_equal(fake.led_set_mode_calls, 1U);
	zassert_equal(fake.led_mode, COMM_STARTUP_LED_RUNNING);
	assert_log_contains("D6 mode setup failed (-5)");
	assert_log_contains("initialization fault; D6 unavailable");
	assert_log_missing("Bianliu 0.1.0: ready");
	assert_log_missing("D6 blinks at 4 Hz");
	assert_shell_version_available();
}

ZTEST(startup_faults, test_router_failure_degrades_and_shell_reports_unavailable)
{
	struct comm_startup_state state;

	fake.router_result = -EIO;
	comm_startup_init(&fake_startup_io, &fake, &state);
	zassert_true(state.fault);
	zassert_true(state.led_ready);
	zassert_false(state.router_ready);
	zassert_equal(fake.led_init_calls, 1U);
	zassert_equal(fake.led_set_mode_calls, 1U);
	zassert_equal(fake.led_mode, COMM_STARTUP_LED_FAULT);
	assert_log_contains("Router initialization failed");
	assert_startup_fault_with_led();

	assert_shell_version_available();
	assert_route_unavailable("status");
	assert_route_unavailable("route status");
	assert_route_unavailable("route stats");
	assert_route_unavailable("route enable usb off");
}

ZTEST(startup_faults, test_links_start_successfully_in_running_mode)
{
	struct comm_startup_state state;

	comm_startup_init(&fake_startup_io_with_links, &fake, &state);
	zassert_false(state.fault);
	zassert_true(state.led_ready);
	zassert_true(state.router_ready);
	zassert_true(state.udp_started);
	zassert_true(state.can3_started);
	zassert_equal(fake.start_udp_calls, 1U);
	zassert_equal(fake.start_can3_calls, 1U);
	zassert_equal(fake.led_mode, COMM_STARTUP_LED_RUNNING);
	assert_log_contains("Bianliu 0.1.0: ready; eth=up can3=up");
}

ZTEST(startup_faults, test_udp_adapter_failure_isolates_without_fault_mode)
{
	struct comm_startup_state state;

	fake.start_udp_result = -ENODEV;
	comm_startup_init(&fake_startup_io_with_links, &fake, &state);
	zassert_false(state.fault);
	zassert_false(state.udp_started);
	zassert_true(state.can3_started);
	zassert_equal(fake.start_udp_calls, 1U);
	zassert_equal(fake.start_can3_calls, 1U);
	zassert_equal(fake.led_mode, COMM_STARTUP_LED_RUNNING);
	assert_log_contains("UDP adapter unavailable (-19)");
	assert_log_contains("Bianliu 0.1.0: ready; eth=unavailable can3=up");
}

ZTEST(startup_faults, test_can3_adapter_failure_isolates_without_fault_mode)
{
	struct comm_startup_state state;

	fake.start_can3_result = -EIO;
	comm_startup_init(&fake_startup_io_with_links, &fake, &state);
	zassert_false(state.fault);
	zassert_true(state.udp_started);
	zassert_false(state.can3_started);
	zassert_equal(fake.start_udp_calls, 1U);
	zassert_equal(fake.start_can3_calls, 1U);
	zassert_equal(fake.led_mode, COMM_STARTUP_LED_RUNNING);
	assert_log_contains("CAN3 adapter unavailable (-5)");
	assert_log_contains("Bianliu 0.1.0: ready; eth=up can3=unavailable");
}

ZTEST(startup_faults, test_baseline_fault_skips_link_adapters)
{
	struct comm_startup_state state;

	fake.router_result = -EIO;
	comm_startup_init(&fake_startup_io_with_links, &fake, &state);
	zassert_true(state.fault);
	zassert_false(state.udp_started);
	zassert_false(state.can3_started);
	zassert_equal(fake.start_udp_calls, 0U);
	zassert_equal(fake.start_can3_calls, 0U);
	zassert_equal(fake.led_mode, COMM_STARTUP_LED_FAULT);
	assert_startup_fault_with_led();
}

ZTEST_SUITE(startup_faults, NULL, suite_setup, before, NULL, NULL);
