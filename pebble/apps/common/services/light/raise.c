/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "raise_core.h"

#include <pbl/kernel/work.h>
#include <pbl/logging/logging.h>

#include <pebble/services/accel_manager.h>
#include <pebble/services/light.h>
#include <pebble/shell/prefs.h>

PBL_LOG_MODULE_DECLARE(service_light, CONFIG_SERVICE_LIGHT_LOG_LEVEL);

// The accelerometer wakes us on a movement by itself, so nothing runs while the watch is still.
// Then the position is read a few times, to tell a raise from any other movement, and from there
// on slowly for as long as the watch is held up.

static void prv_read(struct pbl_work *work);
static PBL_DELAYED_WORK_DEFINE(s_read_work, prv_read);
static RaiseState s_state;
//! The light is on for a raise, until the watch is lowered
static bool s_holding;

static void prv_read_in(uint32_t delay_ms) {
  pbl_delayed_work_reschedule(&pbl_sys_workq, &s_read_work, PBL_MSEC(delay_ms));
}

static void prv_release(void) {
  s_holding = false;
  light_set_raised(false);
}

static void prv_read(struct pbl_work *work) {
  AccelData data;
  const bool valid = (accel_manager_peek(&data) == 0);

  if (s_holding) {
    // The light may also have been turned off, e.g. in the settings
    if (valid && light_is_on() && raise_hold(&s_state, data.x, data.y, data.z)) {
      prv_read_in(RAISE_HOLD_INTERVAL_MS);
    } else {
      prv_release();
    }
    return;
  }

  if (!valid) {
    return;
  }
  switch (raise_add(&s_state, data.x, data.y, data.z)) {
    case RaiseWaiting:
      prv_read_in(raise_get_interval_ms(&s_state));
      break;
    case RaiseSeen:
      PBL_LOG_DBG("Raised after %d readings", s_state.reads);
      if (light_set_raised(true)) {
        s_holding = true;
        prv_read_in(RAISE_HOLD_INTERVAL_MS);
      }
      break;
    case RaiseNone:
      break;
  }
}

static void prv_start(struct pbl_work *work) {
  if (s_holding) {
    // Its readings go on, and see if this movement lowers the watch
    return;
  }
  if (pbl_delayed_work_is_pending(&s_read_work) && !raise_moved_again(&s_state)) {
    return;
  }
  raise_start(&s_state);
  prv_read_in(raise_get_interval_ms(&s_state));
}

static PBL_WORK_DEFINE(s_start_work, prv_start);

void light_handle_motion(void) {
  if (backlight_get_wake_gesture() == BacklightWakeGestureShake) {
    // Any movement strong enough to get here
    light_motion_wake();
    return;
  }
  // On the queue of the readings, so they need no lock
  pbl_work_submit(&pbl_sys_workq, &s_start_work);
}
