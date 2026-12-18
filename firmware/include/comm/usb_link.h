/* SPDX-License-Identifier: Apache-2.0 */
#ifndef BIANLIU_COMM_USB_LINK_H_
#define BIANLIU_COMM_USB_LINK_H_
#include <stdbool.h>

struct comm_usb_status {
	bool powered, configured, dtr, overcurrent, quarantined;
};
int comm_usb_link_start(void);
int comm_usb_power_set(bool on);
int comm_usb_fault_reset(void);
void comm_usb_get_status(struct comm_usb_status *status);
#if defined(CONFIG_ZTEST)
void comm_usb_test_reset(void);
#endif
#endif
