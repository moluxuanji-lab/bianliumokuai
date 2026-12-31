/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef BIANLIU_COMM_ROUTER_TEST_H_
#define BIANLIU_COMM_ROUTER_TEST_H_

#ifdef CONFIG_ZTEST
#include <stdbool.h>

/* Test-only hooks: only the test image can pause the consumer thread, reset all
 * port state and create ready mock ports. They are absent from product images.
 */

/** Suspend the router thread, clear every queue and counter, and mark all ports ready. */
void comm_router_test_reset(bool run);

/** Resume the router thread after a comm_router_test_reset(false). */
void comm_router_test_resume(void);

#endif /* CONFIG_ZTEST */

#endif /* BIANLIU_COMM_ROUTER_TEST_H_ */
