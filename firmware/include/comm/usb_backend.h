/* SPDX-License-Identifier: Apache-2.0 */
#ifndef BIANLIU_COMM_USB_BACKEND_H_
#define BIANLIU_COMM_USB_BACKEND_H_
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum comm_usb_event {
	COMM_USB_CONFIGURED, COMM_USB_OPEN, COMM_USB_CLOSED, COMM_USB_RESET,
	COMM_USB_LOST, COMM_USB_FAULT, COMM_USB_ERROR
};
/* Hardware backend; production implementation uses only native Zephyr APIs. */
int comm_usb_hw_init(void);
int comm_usb_hw_enable(void);
int comm_usb_hw_disable(void);
int comm_usb_hw_power(bool on);
int comm_usb_hw_overcurrent(void);
int comm_usb_hw_send(const uint8_t *bytes, size_t length);
void comm_usb_hw_cancel(void);
/* Nonblocking callbacks from the backend; no parsing or driver waits. */
void comm_usb_link_event(enum comm_usb_event event);
void comm_usb_link_rx(const uint8_t *bytes, size_t length);
void comm_usb_link_accepted(int result);
#endif
