/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef BIANLIU_COMM_LINKS_TEST_H_
#define BIANLIU_COMM_LINKS_TEST_H_

#ifdef CONFIG_ZTEST

/* Test-only hook: drop the next CAN TX completion callback so integration tests
 * can verify completion timeout isolation and recovery. Absent from product images.
 */
void comm_can_link_test_drop_completion(void);

#endif /* CONFIG_ZTEST */

#endif /* BIANLIU_COMM_LINKS_TEST_H_ */
