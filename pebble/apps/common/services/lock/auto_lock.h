/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

/* Decides when the watch looks unworn. No firmware dependencies. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <pebble/shell/prefs.h>

//! Change of position between two readings that counts as a movement, in mg over the 3 axes
#define AUTO_LOCK_POSITION_DELTA_MG 50

typedef struct {
  int16_t ref[3]; //!< Position the next readings are compared with, in mg
  bool ref_valid;
  uint8_t idle_mins;
  volatile bool used; //!< Used or moved since the last minute, set from any task
} AutoLock;

//! Shortest delay with SleepAutoLockLessLikely. Even with the smallest movements, a sleeper stays
//! still for up to half an hour many times a night.
#define AUTO_LOCK_SLEEP_MINS 30

//! @param choice What the user chose for Sleep mode, or SleepAutoLockNormal in another mode
//! @param delay_mins Delay of the other modes, 0 for never. Sleep mode is never stricter.
//! @return Minutes without use before the watch locks, 0 for never
uint8_t auto_lock_get_delay_mins(SleepAutoLock choice, uint8_t delay_mins);

//! The watch was used or moved.
void auto_lock_note_use(AutoLock *lock);

//! Call every minute.
//! @return True if the position has to be read, for auto_lock_add_position().
bool auto_lock_minute(AutoLock *lock);

//! Adds a position for a minute without use.
//! @return True once the watch has been still for `delay_mins`.
bool auto_lock_add_position(AutoLock *lock, const int16_t pos[3], uint8_t delay_mins);
