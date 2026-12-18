/* SPDX-License-Identifier: Apache-2.0 */
/* Test-only device backend. No UART, RS485 bus, electrical timing or real TC. */
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <comm/rs485_backend.h>
#include <comm/rs485_transport.h>

struct rs485_test_adu {
	uint8_t bytes[COMM_RS485_MAX_ADU];
	uint16_t length;
	int64_t sent_ms;
	int64_t previous_tc_ms;
};
K_MSGQ_DEFINE(rs485_test_captured, sizeof(struct rs485_test_adu), 32, 4);
atomic_t rs485_test_hold, rs485_test_busy, rs485_test_error;
atomic_t rs485_test_enabled, rs485_test_de, rs485_test_tc_count, rs485_test_cancels;
static struct k_spinlock hardware_lock;
static bool active, cancel_pending;
static int64_t complete_after, idle_after, last_tc;

void rs485_test_backend_reset(void)
{
	k_spinlock_key_t key = k_spin_lock(&hardware_lock);

	active = false;
	cancel_pending = false;
	complete_after = 0;
	idle_after = 0;
	last_tc = 0;
	atomic_clear(&rs485_test_hold);
	atomic_clear(&rs485_test_busy);
	atomic_clear(&rs485_test_error);
	atomic_clear(&rs485_test_enabled);
	atomic_clear(&rs485_test_de);
	atomic_clear(&rs485_test_tc_count);
	atomic_clear(&rs485_test_cancels);
	k_spin_unlock(&hardware_lock, key);
	k_msgq_purge(&rs485_test_captured);
}

int comm_rs485_hw_init(void)
{
	rs485_test_backend_reset();
	return 0;
}

int comm_rs485_hw_set_enabled(bool enabled)
{
	atomic_set(&rs485_test_enabled, enabled);
	if (!enabled) {
		atomic_clear(&rs485_test_de);
	}
	return 0;
}

static void complete_locked(int64_t now)
{
	active = false;
	cancel_pending = false;
	last_tc = now;
	idle_after = now + 3;
	atomic_clear(&rs485_test_de);
	atomic_inc(&rs485_test_tc_count);
}

bool rs485_test_complete(int result)
{
	k_spinlock_key_t key = k_spin_lock(&hardware_lock);
	bool pending = active;

	if (pending) {
		complete_locked(k_uptime_get());
	}
	k_spin_unlock(&hardware_lock, key);
	if (pending) {
		comm_rs485_link_complete(result);
	}
	return pending;
}

void comm_rs485_hw_poll(void)
{
	int64_t now = k_uptime_get();
	k_spinlock_key_t key = k_spin_lock(&hardware_lock);
	bool cancelled = cancel_pending && now >= complete_after;
	bool completed = active && !atomic_get(&rs485_test_hold) && now >= complete_after;

	if (cancelled || completed) {
		complete_locked(now);
	}
	k_spin_unlock(&hardware_lock, key);
	if (cancelled || completed) {
		comm_rs485_link_complete(cancelled ? -ECANCELED : 0);
	}
}

bool comm_rs485_hw_idle(void)
{
	k_spinlock_key_t key = k_spin_lock(&hardware_lock);
	bool idle = atomic_get(&rs485_test_enabled) && !atomic_get(&rs485_test_busy) &&
		    !active && !cancel_pending && k_uptime_get() >= idle_after;

	k_spin_unlock(&hardware_lock, key);
	return idle;
}

int comm_rs485_hw_send(const uint8_t *adu, size_t length)
{
	int error = (int)atomic_get(&rs485_test_error);

	if (error != 0) {
		return error;
	}
	if (adu == NULL || length > COMM_RS485_MAX_ADU) {
		return -EINVAL;
	}
	if (!comm_rs485_hw_idle()) {
		return -EAGAIN;
	}
	struct rs485_test_adu captured = {.length = length, .sent_ms = k_uptime_get()};
	k_spinlock_key_t key = k_spin_lock(&hardware_lock);

	captured.previous_tc_ms = last_tc;
	memcpy(captured.bytes, adu, length);
	active = true;
	complete_after = captured.sent_ms + 2;
	atomic_set(&rs485_test_de, 1);
	k_spin_unlock(&hardware_lock, key);
	if (k_msgq_put(&rs485_test_captured, &captured, K_NO_WAIT) != 0) {
		return -ENOSPC;
	}
	return 0;
}

void comm_rs485_hw_cancel(void)
{
	k_spinlock_key_t key = k_spin_lock(&hardware_lock);

	atomic_inc(&rs485_test_cancels);
	atomic_clear(&rs485_test_de);
	if (active) {
		active = false;
		cancel_pending = true;
		complete_after = k_uptime_get() + 1;
	}
	k_spin_unlock(&hardware_lock, key);
}
