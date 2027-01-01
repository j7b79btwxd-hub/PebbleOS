/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "auto_lock.h"

#include <stdlib.h>
#include <string.h>

#include <pbl/util/math.h>

uint8_t auto_lock_get_delay_mins(SleepAutoLock choice, uint8_t delay_mins) {
  if (delay_mins == 0) {
    return 0;
  }
  switch (choice) {
    case SleepAutoLockNever:
      return 0;
    case SleepAutoLockLessLikely:
      return PBL_MAX(delay_mins, AUTO_LOCK_SLEEP_MINS);
    default:
      return delay_mins;
  }
}

void auto_lock_note_use(AutoLock *lock) {
  lock->used = true;
}

bool auto_lock_minute(AutoLock *lock) {
  if (!lock->used) {
    return true;
  }
  lock->used = false;
  lock->ref_valid = false;
  lock->idle_mins = 0;
  return false;
}

bool auto_lock_add_position(AutoLock *lock, const int16_t pos[3], uint8_t delay_mins) {
  if (lock->ref_valid) {
    int32_t delta = 0;
    for (int i = 0; i < 3; i++) {
      delta += abs(pos[i] - lock->ref[i]);
    }
    if (delta >= AUTO_LOCK_POSITION_DELTA_MG) {
      memcpy(lock->ref, pos, sizeof(lock->ref));
      lock->idle_mins = 0;
      return false;
    }
  } else {
    memcpy(lock->ref, pos, sizeof(lock->ref));
    lock->ref_valid = true;
  }

  if (lock->idle_mins < UINT8_MAX) {
    lock->idle_mins++;
  }
  return lock->idle_mins >= delay_mins;
}
