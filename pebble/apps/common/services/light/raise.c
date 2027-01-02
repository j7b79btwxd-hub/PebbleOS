/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "raise_core.h"

#include <pbl/kernel/work.h>
#include <pbl/logging/logging.h>
#include <pbl/util/trig.h>

#include <pebble/services/accel_manager.h>
#include <pebble/services/awake.h>
#include <pebble/services/device_mode.h>
#include <pebble/services/light.h>
#include <pebble/services/tick_timer.h>
#include <pebble/shell/prefs.h>

PBL_LOG_MODULE_DECLARE(service_light, CONFIG_SERVICE_LIGHT_LOG_LEVEL);

// The accelerometer wakes us on a movement by itself, so nothing runs while the watch is still.
// Then the position is read a few times, to tell a raise from any other movement, and from there
// on slowly for as long as the watch is held up. All of it runs on the system work queue.

//! Lets the accelerometer settle after a reading, which could look like a movement
#define WATCH_DELAY_MS 200

static void prv_read(struct pbl_work *work);
static void prv_watch(struct pbl_work *work);
static PBL_DELAYED_WORK_DEFINE(s_read_work, prv_read);
static PBL_DELAYED_WORK_DEFINE(s_watch_work, prv_watch);
static RaiseState s_state;
//! The light is on for a raise, until the watch is lowered
static bool s_holding;
static RaiseLimits s_limits;
//! For the motion test
static RaiseInfo s_info;

static bool prv_is_enabled(void) {
  return backlight_is_enabled() && backlight_get_wake_gesture() == BacklightWakeGestureRaise &&
         device_mode_wakes_on_motion();
}

static int16_t prv_sin_mg(uint8_t degrees) {
  return (int16_t)(sin_lookup(PBL_DEG_TO_TRIGANGLE(degrees)) * 1000 / TRIG_MAX_RATIO);
}

static void prv_read_in(uint32_t delay_ms) {
  pbl_delayed_work_reschedule(&pbl_sys_workq, &s_read_work, PBL_MSEC(delay_ms));
}

static void prv_watch_soon(void) {
  pbl_delayed_work_reschedule(&pbl_sys_workq, &s_watch_work, PBL_MSEC(WATCH_DELAY_MS));
}

static void prv_watch(struct pbl_work *work) {
  // Readings under way call this again once they are done
  const RaiseTuning tuning = backlight_get_raise_tuning();
  s_limits = (RaiseLimits){
    .tilt_min = prv_sin_mg(tuning.tilt_min),
    .side_max = prv_sin_mg(tuning.side_max),
    .max_hold_reads =
        (uint16_t)(device_mode_get_raise_time_ms(device_mode_get()) / RAISE_HOLD_INTERVAL_MS),
  };
  accel_manager_set_movement_threshold(tuning.trigger * RAISE_TRIGGER_STEP_MM_S2);
  if (!s_holding && !pbl_delayed_work_is_pending(&s_read_work)) {
    accel_manager_watch_movement(AccelMovementWatcher_Light, prv_is_enabled());
  }
}

static void prv_release(void) {
  s_holding = false;
  if (s_state.in_view) {
    light_end_raise();
  } else {
    light_set_raised(false);
    tick_timer_set_out_of_view();
  }
  prv_watch_soon();
}

static void prv_read(struct pbl_work *work) {
  AccelData data;
  const bool valid = (accel_manager_peek(&data) == 0);

  if (s_holding) {
    // The light may also have been turned off, e.g. in the settings
    if (valid && light_is_on() && raise_hold(&s_state, &s_limits, data.x, data.y, data.z)) {
      prv_read_in(RAISE_HOLD_INTERVAL_MS);
    } else {
      prv_release();
    }
    return;
  }

  switch (valid ? raise_add(&s_state, &s_limits, data.x, data.y, data.z) : RaiseNone) {
    case RaiseWaiting:
      prv_read_in(raise_get_interval_ms(&s_state));
      break;
    case RaiseSeen:
      PBL_LOG_DBG("Raised after %d readings", s_state.reads);
      s_info.raises++;
      // Also when it is too bright for the light
      tick_timer_set_in_view();
      // The settings may have changed during the readings
      s_info.light_blocked = !(prv_is_enabled() && light_set_raised(true));
      if (!s_info.light_blocked) {
        s_holding = true;
        prv_read_in(RAISE_HOLD_INTERVAL_MS);
      } else {
        prv_watch_soon();
      }
      break;
    case RaiseNone:
      if (valid && s_state.in_view) {
        tick_timer_set_in_view();
      } else if (valid) {
        tick_timer_set_out_of_view();
        awake_set_raised(false);
      }
      prv_watch_soon();
      break;
  }
}

static void prv_start(struct pbl_work *work) {
  // Readings under way see where this movement ends
  if (s_holding || pbl_delayed_work_is_pending(&s_read_work)) {
    return;
  }
  raise_start(&s_state);
  prv_read_in(raise_get_interval_ms(&s_state));
}

static PBL_WORK_DEFINE(s_start_work, prv_start);

void light_handle_movement(void) {
  // It may have been for the lock
  if (!prv_is_enabled()) {
    return;
  }
  s_info.movements++;
  pbl_work_submit(&pbl_sys_workq, &s_start_work);
}

void light_handle_motion(void) {
  s_info.shakes++;
  light_motion_wake();
  if (prv_is_enabled()) {
    pbl_work_submit(&pbl_sys_workq, &s_start_work);
  }
}

void light_update_wake_gesture(void) {
  prv_watch_soon();
}

RaiseInfo light_get_raise_info(void) {
  RaiseInfo info = s_info;
  info.enabled = prv_is_enabled();
  info.holding = s_holding;
  info.in_view = s_state.in_view;
  return info;
}
