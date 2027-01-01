/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <stdint.h>
#include <stdio.h>

#include <pbl/i18n/i18n.h>

#include <pebble/apps/system/mode_settings.h>
#include <pebble/core/event_loop.h>
#include <pebble/core/low_power.h>
#include <pebble/process_management/app_manager.h>
#include <pebble/services/device_mode.h>
#include <pebble/services/lock.h>
#include <pebble/shell/normal/watchface.h>
#include <pebble/ui/popup_menu.h>

// All of this runs on the main task

/////////////////////
// Question after a watchface is picked

typedef enum {
  AnswerAll,
  AnswerThisMode,
  AnswerCount,
} Answer;

//! What the open question is about
static struct {
  bool is_open;
  DeviceMode mode;
  AppInstallId watchface;
} s_question;

static const char *prv_get_label(uint16_t index, [[maybe_unused]] void *context) {
  static char s_label[40];
  if (index == AnswerAll) {
    return pbl_i18n_noop("All modes");
  }
  char format[24];
  char mode[16];
  pbl_i18n_get_with_buffer("Only %s", format, sizeof(format));
  pbl_i18n_get_with_buffer(mode_settings_get_mode_name(s_question.mode), mode, sizeof(mode));
  snprintf(s_label, sizeof(s_label), format, mode);
  return s_label;
}

static bool prv_select(uint16_t index, [[maybe_unused]] void *context) {
  if (index == AnswerAll) {
    watchface_set_for_mode(DeviceModeNormal, s_question.watchface);
    for (DeviceMode mode = DeviceModeNormal + 1; mode < DeviceModeCount; mode++) {
      watchface_set_for_mode(mode, INSTALL_ID_INVALID);
    }
  }
  // It is already the one of this mode
  return true;
}

static void prv_closed([[maybe_unused]] void *context) {
  s_question.is_open = false;
}

static void prv_ask([[maybe_unused]] void *data) {
  static const PopupMenuConfig s_config = {
    .get_label = prv_get_label,
    .select = prv_select,
    .closed = prv_closed,
  };
  if (s_question.is_open || launcher_popups_are_blocked() || lock_service_is_locked()) {
    return;
  }
  s_question.is_open = true;
  popup_menu_push_modal(pbl_i18n_noop("Set watchface for"), AnswerCount, &s_config, nullptr,
                        ModalPriorityGeneric);
}

static bool prv_is_for_one_mode(DeviceMode current) {
  if (current != DeviceModeNormal) {
    return true;
  }
  for (DeviceMode mode = DeviceModeNormal + 1; mode < DeviceModeCount; mode++) {
    if (watchface_get_for_mode(mode) != INSTALL_ID_INVALID) {
      return true;
    }
  }
  return false;
}

void watchface_handle_picked(AppInstallId id) {
  if (id == watchface_get_default_install_id()) {
    return;
  }
  const DeviceMode mode = device_mode_get();
  watchface_set_for_mode(mode, id);
  if (prv_is_for_one_mode(mode)) {
    s_question.mode = mode;
    s_question.watchface = id;
    // Once the watchface has started
    main_work_call(prv_ask, nullptr);
  }
}

/////////////////////
// Changes of the mode

static DeviceMode s_shown_mode;

static void prv_mode_changed([[maybe_unused]] void *data, [[maybe_unused]] void *context) {
  const DeviceMode mode = device_mode_get();
  if (mode == s_shown_mode) {
    return;
  }
  s_shown_mode = mode;
  // After an app, the watchface of the mode starts anyway
  if (app_manager_is_watchface_running() && !low_power_is_active() &&
      app_manager_get_current_app_id() != watchface_get_default_install_id()) {
    watchface_launch_default(nullptr);
  }
}

static struct pbl_wire_subscriber s_mode_subscriber = {
  .chan = &device_mode_chan,
  .fn = prv_mode_changed,
};

void watchface_modes_init(void) {
  s_shown_mode = device_mode_get();
  pbl_wire_subscribe(&s_mode_subscriber);
}
