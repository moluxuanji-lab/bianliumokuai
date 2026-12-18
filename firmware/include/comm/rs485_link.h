/* SPDX-License-Identifier: Apache-2.0 */
#ifndef BIANLIU_RS485_LINK_H_
#define BIANLIU_RS485_LINK_H_
#include <stdbool.h>
struct comm_rs485_status {
	bool started, ready, tx_active, quarantined;
};
int comm_rs485_link_start(void);
void comm_rs485_get_status(struct comm_rs485_status *status);
#if defined(CONFIG_ZTEST)
void comm_rs485_test_reset(void);
#endif
#endif
