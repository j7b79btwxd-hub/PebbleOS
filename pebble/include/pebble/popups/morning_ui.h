/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#include <pebble/services/activity/activity.h>

//! A sleep that ended. A nap is described as a sleep session, too.
typedef struct {
  time_t start_utc;
  time_t end_utc;
  uint16_t total_min;
  uint16_t latency_min; //!< time to fall asleep, 0 if unknown
  bool is_nap;
  uint16_t num_sessions;
  ActivitySession sessions[ACTIVITY_MAX_ACTIVITY_SESSIONS_COUNT];
} SleepSummary;

//! Show a sleep that ended, without light or vibration, and without details while locked. Replaces
//! the one on screen.
//! @param summary Allocated with pbl_malloc(), and freed here
void morning_ui_show(SleepSummary *summary);

//! Hide the details of the sleep, as the watch locked
void morning_ui_handle_lock(void);

//! Close the screen, as the user fell asleep again
void morning_ui_hide(void);
