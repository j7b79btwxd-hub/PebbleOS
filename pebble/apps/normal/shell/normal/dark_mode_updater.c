/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "dark_mode_updater.h"

#include <pbl/kernel/work.h>
#include <pbl/util/units.h>

#include <pebble/services/clock.h>
#include <pebble/services/device_mode.h>
#include <pebble/shell/prefs.h>
#include <pebble/shell/system_theme.h>

//! Last state announced to dark_mode_chan
static bool s_is_dark;

static struct pbl_wallclock_work s_minute_timer;

bool dark_mode_schedule_is_active(const DarkModeSchedule *schedule, int minute_of_day) {
  const int start = schedule->from_hour * PBL_MIN_PER_HOUR + schedule->from_minute;
  const int end = schedule->to_hour * PBL_MIN_PER_HOUR + schedule->to_minute;
  // Measure from the start so a window that wraps past midnight needs no special case
  const int since_start = (minute_of_day - start + PBL_MIN_PER_DAY) % PBL_MIN_PER_DAY;
  const int length = (end - start + PBL_MIN_PER_DAY) % PBL_MIN_PER_DAY;
  return since_start < length;
}

static bool prv_is_dark(void) {
  const DeviceMode mode = device_mode_get();
  switch (device_mode_get_dark_mode(mode)) {
    case DarkModeOn:
      return true;
    case DarkModeScheduled: {
      DarkModeSchedule schedule;
      device_mode_get_dark_mode_schedule(mode, &schedule);
      struct pbl_tm now;
      clock_get_time_tm(&now);
      return dark_mode_schedule_is_active(&schedule, now.tm_hour * PBL_MIN_PER_HOUR + now.tm_min);
    }
    default:
      return false;
  }
}

static void prv_update(void) {
  const bool is_dark = prv_is_dark();
  if (is_dark == s_is_dark) {
    return;
  }
  s_is_dark = is_dark;
  system_theme_set_dark_mode(is_dark);
  pbl_wire_publish(&dark_mode_chan, nullptr);
}

static void prv_minute_callback(struct pbl_work *work) {
  prv_update();
}

void dark_mode_updater_prefs_changed(void) {
  prv_update();
  // The schedule has minute resolution, so follow the wall clock's minute
  if (device_mode_get_dark_mode(device_mode_get()) == DarkModeScheduled) {
    pbl_wallclock_work_start(&pbl_sys_workq_high, &s_minute_timer, PBL_SEC_PER_MIN, 1);
  } else {
    pbl_wallclock_work_stop(&s_minute_timer);
  }
}

static void prv_device_mode_changed(void *data, void *context) {
  dark_mode_updater_prefs_changed();
}

static struct pbl_wire_subscriber s_device_mode_subscriber = {
  .chan = &device_mode_chan,
  .fn = prv_device_mode_changed,
};

void dark_mode_updater_init(void) {
  pbl_wallclock_work_init(&s_minute_timer, prv_minute_callback);
  s_is_dark = prv_is_dark();
  system_theme_set_dark_mode(s_is_dark);
  pbl_wire_subscribe(&s_device_mode_subscriber);
  dark_mode_updater_prefs_changed();
}
