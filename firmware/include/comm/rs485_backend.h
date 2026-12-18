/* SPDX-License-Identifier: Apache-2.0 */
#ifndef BIANLIU_RS485_BACKEND_H_
#define BIANLIU_RS485_BACKEND_H_
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

int comm_rs485_hw_init(void);
int comm_rs485_hw_set_enabled(bool enabled);
void comm_rs485_hw_poll(void);
bool comm_rs485_hw_idle(void);
/* Buffer stays valid until completion. Success is reported at physical UART TC. */
int comm_rs485_hw_send(const uint8_t *adu, size_t length);
/* Cut DE now; TC callback drains the last hardware byte before normal rearm. */
void comm_rs485_hw_cancel(void);
int comm_rs485_link_rx_adu(const uint8_t *adu, size_t length);
void comm_rs485_link_complete(int result);
void comm_rs485_link_rx_error(int error);
/* Irrecoverable backend/GPIO fault, including failure while no TX is active. */
void comm_rs485_link_fault(void);
#endif
