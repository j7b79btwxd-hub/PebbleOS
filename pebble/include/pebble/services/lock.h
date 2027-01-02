/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <pbl/wire/wire.h>

//! Result of a PIN attempt.
typedef enum {
  LockAttemptOk,
  LockAttemptWrong,
  LockAttemptLockedOut,
  LockAttemptNoPin,
} LockAttemptResult;

#ifdef CONFIG_SERVICE_LOCK

//! Published without data when the watch is locked or unlocked.
PBL_WIRE_CHANNEL_DECLARE(lock_chan);

//! @return True when a PIN is set. The lock is enabled only with a PIN.
bool lock_service_is_pin_set(void);

//! @return True while the watch is locked.
bool lock_service_is_locked(void);

//! Locks the watch. Does nothing when no PIN is set.
void lock_service_lock(void);

//! Sets a new 4-digit PIN ('0'-'9'). Clears any lockout.
//! @return 0 on success, -EINVAL for a bad PIN, -EIO when storage fails.
int lock_service_set_pin(const char pin[4]);

//! Checks a PIN attempt. A right PIN unlocks the watch.
LockAttemptResult lock_service_try_unlock(const char pin[4]);

//! @return Seconds until another attempt is allowed. 0 when allowed now.
uint32_t lock_service_retry_after_s(void);

//! Starts the service: loads the PIN and locks the watch at boot when a PIN is set.
void lock_service_init(void);

#else // !CONFIG_SERVICE_LOCK

static inline bool lock_service_is_pin_set(void) {
  return false;
}
static inline bool lock_service_is_locked(void) {
  return false;
}
static inline void lock_service_lock(void) {
}
static inline int lock_service_set_pin(const char pin[4]) {
  return -1;
}
static inline LockAttemptResult lock_service_try_unlock(const char pin[4]) {
  return LockAttemptNoPin;
}
static inline uint32_t lock_service_retry_after_s(void) {
  return 0;
}

#endif // CONFIG_SERVICE_LOCK
