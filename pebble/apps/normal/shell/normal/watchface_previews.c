/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "watchface_previews_private.h"

#include <string.h>

#include <pbl/kernel/mutex.h>
#include <pbl/kernel/time.h>
#include <pbl/kernel/timezone.h>
#include <pbl/kernel/work.h>
#include <pbl/logging/logging.h>
#include <pbl/util/math.h>
#include <pbl/util/units.h>

#include <pebble/applib/tick_timer_service_private.h>
#include <pebble/core/event_loop.h>
#include <pebble/core/low_power.h>
#include <pebble/graphics/draw/gtypes.h>
#include <pebble/popups/timeline/peek.h>
#include <pebble/process_management/app_install_manager.h>
#include <pebble/process_management/app_manager.h>
#include <pebble/process_management/process_manager.h>
#include <pebble/process_management/watchface_previews.h>
#include <pebble/services/clock.h>
#include <pebble/services/compositor/compositor.h>
#include <pebble/shell/prefs.h>

//! The first picture is soon, as the user may go on to the next watchface
#define FIRST_DELAY_MS 1500
//! By then the watchface has its data, e.g. the weather
#define LATER_DELAY_MS (30 * 1000)
//! Something else was on the screen, or the watchface is slow to start. Doubles each time.
#define RETRY_DELAY_MIN_MS (3 * 1000)
#define RETRY_DELAY_MAX_MS (2 * 60 * 1000)
//! While the user waits for the pictures
#define GENERATE_RETRY_DELAY_MS 1000
//! For the watchface to draw the posed time, also with an animation
#define SETTLE_MS 400
//! A frame that takes longer does not come
#define DRAW_MS 2500
//! It takes the real time back
#define END_MS 1000
//! Then not again before the next start of the watchface
#define MAX_FAILURES          3
#define MAX_GENERATE_FAILURES 2

//! The settings of the watchface may have changed since
#define MAX_AGE_S PBL_SEC_PER_DAY

//! The usual time in pictures of watches
#define POSE_HOUR   10
#define POSE_MINUTE 10
#define POSE_SECOND 30

typedef enum {
  StepNone,
  StepCheck,   //!< Is a picture needed?
  StepPose,    //!< Take one
  StepSettle,  //!< The watchface draws the posed time
  StepWrite,   //!< Its frame is in the framebuffer, and goes to storage
  StepRestore, //!< It gets the real time back
} Step;

// Main task, except for s_written and s_cancelled
static Step s_step;
static AppInstallId s_id;
typedef struct {
  Uuid uuid;
  WatchfacePreviewInfo info;
} Picture;
static Picture s_picture;
//! The watchface was asked for the frame of the picture
static bool s_frame_requested;
//! Pictures that were not drawn or not written since the watchface started
static uint8_t s_failures;
static uint32_t s_retry_delay_ms;
//! What is being written, as another watchface can start meanwhile
static Picture s_written;
static bool s_cancelled;
//! Held to read the framebuffer, or to cancel that
static PBL_MUTEX_DEFINE(s_lock);

static void prv_run_step(struct pbl_work *work);
static PBL_DELAYED_WORK_DEFINE(s_step_work, prv_run_step);

static void prv_next(Step step, uint32_t delay_ms) {
  s_step = step;
  pbl_delayed_work_reschedule(&main_workq, &s_step_work, PBL_MSEC(delay_ms));
}

static void prv_stop(void) {
  s_step = StepNone;
  pbl_delayed_work_cancel(&s_step_work);
}

static bool prv_is_posing(void) {
  return s_step == StepSettle || s_step == StepWrite;
}

bool watchface_previews_mute_app(void) {
  return prv_is_posing() || s_step == StepRestore || watchface_previews_is_generating();
}

/////////////////////
// Writing, on the system work queue

static bool prv_get_row(int16_t y, uint8_t *row) {
  pbl_mutex_lock(&s_lock, PBL_FOREVER);
  const bool valid = !s_cancelled;
  if (valid) {
    const GBitmap framebuffer = compositor_get_framebuffer_as_bitmap();
    const GBitmapDataRowInfo info = gbitmap_get_data_row_info(&framebuffer, (uint16_t)y);
    memset(row, GColorBlackARGB8, WATCHFACE_PREVIEW_W);
    memcpy(&row[info.min_x], &info.data[info.min_x], (size_t)(info.max_x - info.min_x + 1));
  }
  pbl_mutex_unlock(&s_lock);
  return valid;
}

static void prv_written(void *data);

static void prv_write([[maybe_unused]] struct pbl_work *work) {
  const bool written = watchface_preview_write(&s_written.uuid, &s_written.info, prv_get_row);
  main_work_call(prv_written, (void *)(uintptr_t)written);
}
static PBL_WORK_DEFINE(s_write_work, prv_write);

static void prv_cancel_write(void) {
  pbl_mutex_lock(&s_lock, PBL_FOREVER);
  s_cancelled = true;
  pbl_mutex_unlock(&s_lock);
}

/////////////////////
// Posing

//! Give the real time back, and show it
static void prv_end_pose(void) {
  clock_set_app_pose(0);
  process_manager_call(PebbleTask_App, tick_timer_service_pose, nullptr);
  compositor_release_app();
  prv_next(StepRestore, END_MS);
}

//! The picture was taken, or not
static void prv_end(bool success) {
  if (!success) {
    s_failures++;
  }
  if (!watchface_previews_is_generating()) {
    prv_end_pose();
    return;
  }
  if (!success && s_failures < MAX_GENERATE_FAILURES) {
    // E.g. a screenshot delayed the frame
    compositor_release_app();
    prv_next(StepPose, GENERATE_RETRY_DELAY_MS);
    return;
  }
  // The next watchface starts at once
  prv_stop();
  clock_set_app_pose(0);
  compositor_release_app();
  watchface_previews_generated(success);
}

static void prv_written(void *data) {
  // Otherwise it was cancelled, and another watchface may be running
  if (s_step == StepWrite && !s_cancelled) {
    if (!data) {
      PBL_LOG_DBG("No preview was written");
    }
    prv_end(data != nullptr);
  }
}

static void prv_frame_composed(void) {
  s_step = StepWrite;
  s_written = s_picture;
  pbl_delayed_work_cancel(&s_step_work);
  pbl_work_submit(&pbl_sys_workq, &s_write_work);
}

static time_t prv_get_pose(time_t now) {
  struct pbl_tm tm;
  pbl_localtime_r(&now, &tm);
  return now + (POSE_HOUR - tm.tm_hour) * PBL_SEC_PER_HOUR +
         (POSE_MINUTE - tm.tm_min) * PBL_SEC_PER_MIN + (POSE_SECOND - tm.tm_sec);
}

static bool prv_can_pose(void) {
  return app_manager_get_current_app_id() == s_id && !low_power_is_active() &&
         timeline_peek_get_origin_y() >= PBL_DISPLAY_HEIGHT &&
         !pbl_work_is_pending(&s_write_work) && !pbl_work_is_running(&s_write_work) &&
         watchface_previews_can_take() && compositor_hold_app(watchface_previews_is_generating());
}

static void prv_pose(void) {
  if (!prv_can_pose()) {
    if (watchface_previews_is_generating()) {
      prv_next(StepPose, GENERATE_RETRY_DELAY_MS);
      return;
    }
    prv_next(StepCheck, s_retry_delay_ms);
    s_retry_delay_ms = PBL_MIN(2 * s_retry_delay_ms, RETRY_DELAY_MAX_MS);
    return;
  }
  s_cancelled = false;
  s_frame_requested = false;
  s_picture.info.taken_at = pbl_realtime();
  clock_set_app_pose(prv_get_pose(s_picture.info.taken_at));
  prv_next(StepSettle, SETTLE_MS);
  process_manager_call(PebbleTask_App, tick_timer_service_pose, (void *)true);
}

/////////////////////
// Steps

static void prv_check(void) {
  if (s_failures >= MAX_FAILURES) {
    s_step = StepNone;
    return;
  }
  const WatchfaceMenuStyle style = shell_prefs_get_watchface_menu_style();
  if (style == WatchfaceMenuStyleList) {
    s_step = StepNone;
    return;
  }
  s_picture.info.is_half = (style == WatchfaceMenuStyleSmall);
  WatchfacePreviewInfo info;
  if (!watchface_preview_get_info(&s_picture.uuid, &info) ||
      info.is_half != s_picture.info.is_half) {
    s_picture.info.is_early = (s_failures == 0);
    if (s_failures == 0) {
      prv_pose();
    } else {
      prv_next(StepPose, LATER_DELAY_MS);
    }
    return;
  }
  s_picture.info.is_early = false;
  const time_t age = pbl_realtime() - info.taken_at;
  // The clock can also have been set back
  if (info.is_early || age < 0 || age > MAX_AGE_S) {
    prv_next(StepPose, LATER_DELAY_MS);
  } else {
    s_step = StepNone;
  }
}

static void prv_run_step([[maybe_unused]] struct pbl_work *work) {
  switch (s_step) {
    case StepCheck:
      prv_check();
      break;
    case StepPose:
      prv_pose();
      break;
    case StepSettle:
      // The second time here, it did not draw
      if (!s_frame_requested && compositor_compose_held_app(prv_frame_composed)) {
        s_frame_requested = true;
        prv_next(StepSettle, DRAW_MS);
      } else {
        prv_end(false);
      }
      break;
    case StepRestore:
      // Once more if the picture was an early one
      prv_check();
      break;
    case StepNone:
    case StepWrite:
      break;
  }
}

void watchface_previews_app_started(AppInstallId id, bool crashed) {
  if (!watchface_previews_generate_app_started(id, crashed)) {
    clock_set_app_pose(0);
    return;
  }
  AppInstallEntry entry;
  if (id == INSTALL_ID_INVALID || !app_install_get_entry_for_install_id(id, &entry) ||
      !app_install_entry_is_watchface(&entry) || app_install_entry_is_hidden(&entry)) {
    return;
  }
  s_id = id;
  s_picture.uuid = entry.uuid;
  s_failures = 0;
  s_retry_delay_ms = RETRY_DELAY_MIN_MS;
  prv_next(StepCheck, FIRST_DELAY_MS);
}

void watchface_previews_app_closing(void) {
  if (prv_is_posing()) {
    prv_cancel_write();
  }
  prv_stop();
  // A watchface that is covered may only look at the time once, when it starts
  clock_set_app_pose(watchface_previews_can_take_next() ? prv_get_pose(pbl_realtime()) : 0);
}

void watchface_previews_hold_lost(void) {
  if (prv_is_posing()) {
    prv_cancel_write();
    clock_set_app_pose(0);
    process_manager_call(PebbleTask_App, tick_timer_service_pose, nullptr);
    prv_next(StepRestore, END_MS);
  }
}

static void prv_delete_all([[maybe_unused]] void *data) {
  while (watchface_preview_delete_oldest(UINT32_MAX) > 0) {
  }
}

void watchface_previews_style_changed(void) {
  pbl_sys_work_call(prv_delete_all, nullptr);
}

void watchface_previews_forget(const Uuid *uuid) {
  watchface_preview_delete(uuid);
}

uint32_t watchface_previews_free_up_space(uint32_t bytes) {
  return watchface_previews_is_generating() ? 0 : watchface_preview_delete_oldest(bytes);
}
