/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <pebble/services/device_mode.h>

//! Keys in the store of the modes, each with a value for all modes
enum {
  DEVICE_MODE_KEY = 1,
  MODE_SETTINGS_KEY = 2,
  LIGHT_TIMES_KEY = 3,
  DARK_MODES_KEY = 4,
  DARK_HOURS_KEY = 5,
  CURVES_KEY = 6,
  MORE_SETTINGS_KEY = 7,
  LAST_SETTINGS_KEY = 8,
  CALENDAR_MODE_KEY = 9,
  LOW_POWER_KEY = 30,
  //! From here, one for each mode
  CUSTOM_CURVE_KEY = 10,
  SCHEDULE_KEY = 20,
  AUTO_SLEEP_KEY = 31,
  WATCHFACES_KEY = 32,
  RAISE_TIMES_KEY = 33,
};

//! @return False if there is no value of that size
bool device_mode_store_get(uint32_t key, void *value, size_t size);
void device_mode_store_set(uint32_t key, const void *value, size_t size);

//! The period of a schedule started. Quiet that is already on at boot stays on until it ends.
void device_mode_start_scheduled(DeviceMode mode, bool at_boot);
//! @return True if the mode was still on
bool device_mode_end_scheduled(DeviceMode mode);
//! No other schedule goes on: back to Quiet, if a schedule of another mode interrupted it
void device_mode_resume_quiet(void);

void device_mode_schedule_init(void);
