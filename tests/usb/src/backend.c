/* SPDX-License-Identifier: Apache-2.0 */
/* Test-only device backend: does not emulate USB enumeration or bus timing. */
#include <errno.h>
#include <string.h>
#include <comm/message.h>
#include <comm/usb_backend.h>
#include <zephyr/sys/atomic.h>

uint8_t usb_test_wire[COMM_MAX_WIRE_SIZE];
size_t usb_test_length;
atomic_t usb_test_power, usb_test_oc, usb_test_hold, usb_test_error;
int comm_usb_hw_init(void) { return 0; }
int comm_usb_hw_enable(void) { return 0; }
int comm_usb_hw_disable(void) { return 0; }
int comm_usb_hw_overcurrent(void) { return atomic_get(&usb_test_oc); }
int comm_usb_hw_power(bool on) { atomic_set(&usb_test_power, on); return 0; }
void comm_usb_hw_cancel(void) { }
int comm_usb_hw_send(const uint8_t *bytes, size_t length)
{
	if (atomic_get(&usb_test_error)) { return -EIO; }
	memcpy(usb_test_wire, bytes, length); usb_test_length = length;
	if (!atomic_get(&usb_test_hold)) { comm_usb_link_accepted(0); }
	return 0;
}
