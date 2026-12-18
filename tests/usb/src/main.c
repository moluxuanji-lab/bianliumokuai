/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <string.h>
#include <zephyr/ztest.h>
#include <zephyr/sys/atomic.h>
#include <comm/router.h>
#include <comm/links.h>
#include <comm/usb_link.h>
#include <comm/usb_backend.h>

extern uint8_t usb_test_wire[];
extern size_t usb_test_length;
extern void comm_router_test_reset(bool run);
extern atomic_t usb_test_power, usb_test_oc, usb_test_hold, usb_test_error;
static uint8_t wire[COMM_MAX_WIRE_SIZE], flood[4096];
static size_t wire_length;
static struct comm_message message, received;

static bool ready(void)
{
	struct comm_router_snapshot s;
	zassert_ok(comm_router_get_snapshot(&s)); return s.ports[COMM_PORT_USB].ready;
}
static struct comm_usb_status status(void)
{
	struct comm_usb_status s; comm_usb_get_status(&s); return s;
}
static void *setup(void)
{
	zassert_ok(comm_router_init()); zassert_ok(comm_usb_link_start()); return NULL;
}
static void before(void *fixture)
{
	ARG_UNUSED(fixture);
	atomic_clear(&usb_test_oc); atomic_clear(&usb_test_hold); atomic_clear(&usb_test_error);
	comm_usb_test_reset(); comm_router_test_reset(true);
	zassert_ok(comm_router_set_ready(COMM_PORT_USB, false));
	usb_test_length = 0U;
	memset(&message, 0, sizeof(message)); message.id = 0x1234; message.length = 1024;
	for (size_t i = 0U; i < message.length; i++) { message.payload[i] = (uint8_t)i; }
	zassert_ok(comm_message_encode(&message, wire, sizeof(wire), &wire_length));
}
static void connect(void)
{
	zassert_ok(comm_usb_power_set(true));
	comm_usb_link_event(COMM_USB_CONFIGURED); comm_usb_link_event(COMM_USB_OPEN);
	for (int i = 0; i < 100 && !ready(); i++) { k_msleep(2); }
	zassert_true(ready());
}
static void settle(void) { k_msleep(50); }
static void expect_quarantined(void)
{
	settle(); zassert_false(ready()); zassert_true(status().quarantined);
	zassert_false(atomic_get(&usb_test_power));
	zassert_equal(comm_usb_power_set(true), -EACCES);
}

ZTEST(usb, test_usb_default_power_off)
{
	settle(); zassert_false(status().powered); zassert_false(ready());
	zassert_false(atomic_get(&usb_test_power));
	comm_usb_link_rx(wire, wire_length); settle();
	zassert_equal(comm_router_take_tx(COMM_PORT_ETH, &received), -EAGAIN);
}
ZTEST(usb, test_usb_needs_configuration_and_dtr)
{
	zassert_ok(comm_usb_power_set(true)); settle(); zassert_false(ready());
	comm_usb_link_event(COMM_USB_CONFIGURED); settle(); zassert_false(ready());
	comm_usb_link_event(COMM_USB_OPEN); settle(); zassert_true(ready());
}
ZTEST(usb, test_usb_rx_fanout_and_isolation)
{
	connect(); comm_usb_link_rx(wire, wire_length); settle();
	for (enum comm_port p = COMM_PORT_ETH; p <= COMM_PORT_RS485; p++) {
		zassert_ok(comm_router_take_tx(p, &received));
		zassert_equal(received.id, message.id); zassert_equal(received.length, 1024U);
		zassert_mem_equal(received.payload, message.payload, 1024);
	}
	zassert_equal(comm_router_take_tx(COMM_PORT_CAN3, &received), -EAGAIN);
}
ZTEST(usb, test_usb_tx_driver_acceptance)
{
	connect(); zassert_ok(comm_router_submit(COMM_PORT_ETH, &message)); settle();
	zassert_equal(usb_test_length, wire_length); zassert_mem_equal(usb_test_wire, wire, wire_length);
	struct comm_router_snapshot s; zassert_ok(comm_router_get_snapshot(&s));
	zassert_equal(s.ports[COMM_PORT_USB].stats.tx_enqueued, 1U);
	zassert_equal(s.ports[COMM_PORT_USB].stats.tx_messages, 1U);
	zassert_ok(comm_router_take_tx(COMM_PORT_CAN3, &received));
}
ZTEST(usb, test_usb_split_and_coalesced_rx)
{
	connect();
	for (size_t i = 0U; i < wire_length; i += 61U) {
		comm_usb_link_rx(wire + i, MIN(61U, wire_length - i));
	}
	settle(); zassert_ok(comm_router_take_tx(COMM_PORT_ETH, &received));
	message.length = 1U; zassert_ok(comm_message_encode(&message, wire, sizeof(wire), &wire_length));
	memcpy(flood, wire, wire_length); memcpy(flood + wire_length, wire, wire_length);
	comm_usb_link_rx(flood, 2U * wire_length); settle();
	zassert_ok(comm_router_take_tx(COMM_PORT_ETH, &received));
	zassert_ok(comm_router_take_tx(COMM_PORT_ETH, &received));
}
ZTEST(usb, test_usb_tx_timeout_isolates_can3)
{
	connect(); atomic_set(&usb_test_hold, 1);
	zassert_ok(comm_router_submit(COMM_PORT_ETH, &message)); k_msleep(260);
	expect_quarantined();
	struct comm_router_snapshot s; zassert_ok(comm_router_get_snapshot(&s));
	zassert_equal(s.ports[COMM_PORT_USB].stats.tx_errors, 1U);
	zassert_equal(s.ports[COMM_PORT_USB].stats.tx_messages, 0U);
	zassert_ok(comm_router_take_tx(COMM_PORT_CAN3, &received));
	zassert_ok(comm_router_submit(COMM_PORT_ETH, &message)); settle();
	zassert_ok(comm_router_take_tx(COMM_PORT_CAN3, &received));
}
ZTEST(usb, test_usb_send_failure)
{
	connect(); atomic_set(&usb_test_error, 1);
	zassert_ok(comm_router_submit(COMM_PORT_ETH, &message)); expect_quarantined();
	zassert_ok(comm_router_take_tx(COMM_PORT_CAN3, &received));
}
ZTEST(usb, test_usb_overcurrent_latches)
{
	connect(); atomic_set(&usb_test_oc, 1);
	/* Model the backend's immediate GPIO cut, then deferred stack shutdown. */
	comm_usb_hw_power(false); comm_usb_link_event(COMM_USB_FAULT);
	zassert_false(atomic_get(&usb_test_power)); expect_quarantined();
	atomic_clear(&usb_test_oc); settle(); zassert_true(status().overcurrent);
	zassert_equal(comm_usb_fault_reset(), -ENOTSUP);
}
ZTEST(usb, test_usb_preexisting_overcurrent_blocks_enable)
{
	atomic_set(&usb_test_oc, 1); zassert_equal(comm_usb_power_set(true), -EIO);
	expect_quarantined();
}
ZTEST(usb, test_usb_disable_reenable_invalidates_session)
{
	connect(); atomic_set(&usb_test_hold, 1);
	for (int i = 0; i < 3; i++) {
		message.id = 0x1234U + i;
		zassert_ok(comm_router_submit(COMM_PORT_ETH, &message));
	}
	settle();
	zassert_ok(comm_router_set_enabled(COMM_PORT_USB, false));
	zassert_ok(comm_router_set_enabled(COMM_PORT_USB, true)); expect_quarantined();
	struct comm_router_snapshot s; zassert_ok(comm_router_get_snapshot(&s));
	zassert_equal(s.ports[COMM_PORT_USB].stats.tx_messages, 0U);
	zassert_equal(s.ports[COMM_PORT_USB].stats.tx_errors, 1U);
	zassert_equal(s.ports[COMM_PORT_USB].stats.tx_purged, 2U);
	for (int i = 0; i < 3; i++) {
		zassert_ok(comm_router_take_tx(COMM_PORT_CAN3, &received));
		zassert_equal(received.id, 0x1234U + i);
	}
}
ZTEST(usb, test_usb_disconnect_and_dtr_close)
{
	connect(); comm_usb_link_event(COMM_USB_CLOSED); expect_quarantined();
}
ZTEST(usb, test_usb_initial_reset_allowed_later_reset_quarantines)
{
	zassert_ok(comm_usb_power_set(true)); comm_usb_link_event(COMM_USB_RESET); settle();
	zassert_false(status().quarantined);
	comm_usb_link_event(COMM_USB_CONFIGURED); comm_usb_link_event(COMM_USB_OPEN); settle();
	zassert_true(ready()); comm_usb_link_event(COMM_USB_RESET); expect_quarantined();
}
ZTEST(usb, test_usb_rx_overflow_quarantines)
{
	connect(); memset(flood, 0xff, sizeof(flood));
	comm_usb_link_rx(flood, sizeof(flood)); expect_quarantined();
}
ZTEST(usb, test_usb_crc_and_partial_timeout_recovery)
{
	connect(); struct comm_link_snapshot start, end;
	zassert_ok(comm_link_snapshot(COMM_PORT_USB, &start));
	wire[9] ^= 1; comm_usb_link_rx(wire, wire_length); k_msleep(230);
	wire[9] ^= 1; comm_usb_link_rx(wire, 8); k_msleep(230);
	comm_usb_link_rx(wire, wire_length); settle();
	zassert_ok(comm_router_take_tx(COMM_PORT_ETH, &received));
	zassert_ok(comm_link_snapshot(COMM_PORT_USB, &end));
	zassert_true(end.counters[COMM_LINK_CRC_ERRORS] > start.counters[COMM_LINK_CRC_ERRORS]);
	zassert_true(end.counters[COMM_LINK_RX_TIMEOUTS] > start.counters[COMM_LINK_RX_TIMEOUTS]);
	zassert_true(ready());
}
ZTEST_SUITE(usb, NULL, setup, before, NULL, NULL);
