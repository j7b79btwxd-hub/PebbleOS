/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/kernel/time.h>
#include <pbl/util/bits.h>
#include <pbl/util/uuid.h>

#include <pebble/apps/system_app_ids.h>
#include <pebble/popups/timeline/peek.h>
#include <pebble/process_management/app_manager.h>
#include <pebble/process_management/pebble_process_md.h>
#include <pebble/shell/normal/double_press.h>
#include <pebble/shell/normal/quick_launch.h>
#include <pebble/shell/normal/watchface.h>
#include <pebble/ui/modals/modal_manager.h>

//! A longer press is a hold
#define PRESS_MAX_MS 400
//! Longest time from the release of the first press to the second one
#define GAP_MAX_MS 300

typedef enum {
  FirstPressNone,
  FirstPressWatchface,
  FirstPressApp,
} FirstPress;

static FirstPress s_first;
//! App that ran at the first press
static Uuid s_first_app;
//! The first press only deletes something in the app
static bool s_first_deletes;
static uint64_t s_pressed_at;
static uint8_t s_buttons_down;
static ButtonId s_last_button = NUM_BUTTONS;
static uint64_t s_last_released_at;
//! Button of a second press that is still held, or NUM_BUTTONS
static ButtonId s_consumed = NUM_BUTTONS;

static bool prv_modal_focused(void) {
  return modal_manager_get_enabled() && !(modal_manager_get_properties() & ModalProperty_Unfocused);
}

static bool prv_peek_visible(void) {
  TimelineItemId peek_id;
  timeline_peek_get_item_id(&peek_id);
  return !uuid_is_invalid(&peek_id);
}

static bool prv_app_is_closing(void) {
  return app_manager_get_task_context()->closing_state != ProcessRunState_Running;
}

static bool prv_first_app_closed(void) {
  return prv_app_is_closing() || !uuid_equal(&app_manager_get_current_app_md()->uuid, &s_first_app);
}

//! What a press starts, if it is the first of two
static FirstPress prv_get_first_press(ButtonId button) {
  if (prv_modal_focused() || prv_app_is_closing()) {
    return FirstPressNone;
  }
  if (app_manager_is_watchface_running()) {
    // Back only dismisses the peek
    return (button == BUTTON_ID_BACK && prv_peek_visible()) ? FirstPressNone : FirstPressWatchface;
  }
  if (button != BUTTON_ID_BACK) {
    return FirstPressNone;
  }
  // Back goes between the launcher and the control center, which are not visible apps
  const ProcessVisibility visibility = app_manager_get_current_app_md()->visibility;
  const bool visible =
      visibility != ProcessVisibilityHidden && visibility != ProcessVisibilityQuickLaunch;
  if (!visible && !quick_launch_double_back_in_apps_is_enabled()) {
    return FirstPressNone;
  }
  return FirstPressApp;
}

//! @return False if there is nothing to open, so the press is a normal one
static bool prv_launch(FirstPress first, ButtonId button) {
  if (prv_modal_focused() || !quick_launch_double_click_is_enabled(button)) {
    return false;
  }
  const AppInstallId app_id = quick_launch_double_click_get_app(button);
  if (first == FirstPressWatchface) {
    return watchface_quick_launch(app_id, button);
  }
  if (quick_launch_double_back_in_apps_is_enabled()) {
    if (s_first_deletes) {
      return false;
    }
    if (app_id != APP_ID_QUICK_LAUNCH_LAST_APP) {
      return watchface_quick_launch(app_id, button);
    }
  } else if (app_id != APP_ID_QUICK_LAUNCH_LAST_APP || !prv_first_app_closed()) {
    // The first Back may only have left a page of the app
    return false;
  }
  return watchface_launch_last_app(&s_first_app);
}

static bool prv_handle_down(ButtonId button) {
  const uint64_t now = pbl_uptime_ms();
  const bool alone = (s_buttons_down == 0);
  const bool follows = alone && button == s_last_button && now - s_last_released_at <= GAP_MAX_MS;
  const FirstPress first = s_first;
  s_buttons_down |= PBL_BIT(button);
  s_pressed_at = now;
  s_first = FirstPressNone;

  if (follows) {
    // Not the start of another double press, so that going back quickly opens nothing
    if (first != FirstPressNone && prv_launch(first, button)) {
      s_consumed = button;
      return true;
    }
  } else if (alone) {
    s_first = prv_get_first_press(button);
    s_first_app = app_manager_get_current_app_md()->uuid;
    s_first_deletes = app_manager_get_task_context()->back_deletes;
  }
  return false;
}

static bool prv_handle_up(ButtonId button) {
  const uint64_t now = pbl_uptime_ms();
  s_buttons_down &= ~PBL_BIT(button);
  s_last_button = button;
  s_last_released_at = now;
  if (now - s_pressed_at >= PRESS_MAX_MS) {
    s_first = FirstPressNone;
  }
  if (button != s_consumed) {
    return false;
  }
  s_consumed = NUM_BUTTONS;
  return true;
}

bool double_press_handle_button(ButtonId button, bool down) {
  return down ? prv_handle_down(button) : prv_handle_up(button);
}
