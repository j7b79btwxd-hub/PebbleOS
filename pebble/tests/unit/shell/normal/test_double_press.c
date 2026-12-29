/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <fff.h>
#include <pbl_test.h>
#include <pebble/apps/system_app_ids.h>
#include <pebble/popups/timeline/peek.h>
#include <pebble/process_management/app_manager.h>
#include <pebble/process_management/pebble_process_md.h>
#include <pebble/shell/normal/double_press.h>
#include <pebble/shell/normal/quick_launch.h>
#include <pebble/shell/normal/watchface.h>
#include <pebble/ui/modals/modal_manager.h>

DEFINE_FFF_GLOBALS;

FAKE_VALUE_FUNC(bool, app_manager_is_watchface_running);
FAKE_VALUE_FUNC(bool, modal_manager_get_enabled);
FAKE_VALUE_FUNC(ModalProperty, modal_manager_get_properties);
FAKE_VALUE_FUNC(bool, watchface_quick_launch, AppInstallId, ButtonId);
FAKE_VALUE_FUNC(bool, watchface_launch_last_app, const Uuid *);

#define SOME_APP ((AppInstallId)42)

static uint64_t s_now_ms;
static bool s_peek;
static bool s_in_apps;
static AppInstallId s_double[NUM_BUTTONS];
static PebbleProcessMd s_md;
static ProcessContext s_context;

uint64_t pbl_uptime_ms(void) {
  return s_now_ms;
}

void timeline_peek_get_item_id(TimelineItemId *item_id_out) {
  *item_id_out = s_peek ? (Uuid){.byte15 = 9} : UUID_INVALID;
}

bool quick_launch_double_click_is_enabled(ButtonId button) {
  return s_double[button] != INSTALL_ID_INVALID;
}

AppInstallId quick_launch_double_click_get_app(ButtonId button) {
  return s_double[button];
}

bool quick_launch_double_back_in_apps_is_enabled(void) {
  return s_in_apps;
}

const PebbleProcessMd *app_manager_get_current_app_md(void) {
  return &s_md;
}

ProcessContext *app_manager_get_task_context(void) {
  return &s_context;
}

//! @return True if the press was consumed, and its release too
static bool prv_press(ButtonId button, uint32_t gap_ms, uint32_t hold_ms) {
  s_now_ms += gap_ms;
  const bool down = double_press_handle_button(button, true);
  s_now_ms += hold_ms;
  pbl_test_assert_eq(double_press_handle_button(button, false), down);
  return down;
}

static void prv_run_app(uint8_t app, ProcessVisibility visibility) {
  app_manager_is_watchface_running_fake.return_val = false;
  s_md = (PebbleProcessMd){.uuid = {.byte15 = app}, .visibility = visibility};
}

PBL_TEST_SETUP(double_press) {
  RESET_FAKE(app_manager_is_watchface_running);
  RESET_FAKE(modal_manager_get_enabled);
  RESET_FAKE(modal_manager_get_properties);
  RESET_FAKE(watchface_quick_launch);
  RESET_FAKE(watchface_launch_last_app);
  app_manager_is_watchface_running_fake.return_val = true;
  watchface_quick_launch_fake.return_val = true;
  watchface_launch_last_app_fake.return_val = true;
  s_now_ms += 100000;
  s_peek = false;
  s_in_apps = false;
  s_md = (PebbleProcessMd){.uuid = {.byte15 = 1}};
  s_context = (ProcessContext){.closing_state = ProcessRunState_Running};
  for (ButtonId button = 0; button < NUM_BUTTONS; button++) {
    s_double[button] = INSTALL_ID_INVALID;
  }
  s_double[BUTTON_ID_BACK] = APP_ID_QUICK_LAUNCH_LAST_APP;
}

PBL_TEST(double_press, on_watchface) {
  pbl_test_assert(!prv_press(BUTTON_ID_BACK, 0, 80));
  // The launcher opens meanwhile
  prv_run_app(2, ProcessVisibilityHidden);
  pbl_test_assert(prv_press(BUTTON_ID_BACK, 150, 80));
  pbl_test_assert_eq(watchface_quick_launch_fake.call_count, 1);
  pbl_test_assert_eq(watchface_quick_launch_fake.arg0_val, APP_ID_QUICK_LAUNCH_LAST_APP);
  pbl_test_assert_eq(watchface_quick_launch_fake.arg1_val, BUTTON_ID_BACK);
  // A third press is a normal one
  pbl_test_assert(!prv_press(BUTTON_ID_BACK, 150, 80));
}

PBL_TEST(double_press, every_button_has_its_own) {
  s_double[BUTTON_ID_UP] = SOME_APP;
  pbl_test_assert(!prv_press(BUTTON_ID_UP, 0, 80));
  pbl_test_assert(prv_press(BUTTON_ID_UP, 100, 80));
  pbl_test_assert_eq(watchface_quick_launch_fake.arg0_val, SOME_APP);

  pbl_test_assert(!prv_press(BUTTON_ID_DOWN, 1000, 80));
  pbl_test_assert(!prv_press(BUTTON_ID_DOWN, 100, 80));
  pbl_test_assert_eq(watchface_quick_launch_fake.call_count, 1);
}

PBL_TEST(double_press, not_a_double_press) {
  // Too slow
  prv_press(BUTTON_ID_BACK, 0, 80);
  pbl_test_assert(!prv_press(BUTTON_ID_BACK, 301, 80));
  // After a hold
  prv_press(BUTTON_ID_BACK, 1000, 400);
  pbl_test_assert(!prv_press(BUTTON_ID_BACK, 100, 80));
  // Two buttons
  prv_press(BUTTON_ID_UP, 1000, 80);
  pbl_test_assert(!prv_press(BUTTON_ID_BACK, 100, 80));
  // A combination
  s_now_ms += 1000;
  double_press_handle_button(BUTTON_ID_BACK, true);
  double_press_handle_button(BUTTON_ID_UP, true);
  double_press_handle_button(BUTTON_ID_UP, false);
  double_press_handle_button(BUTTON_ID_BACK, false);
  pbl_test_assert(!prv_press(BUTTON_ID_BACK, 100, 80));
  pbl_test_assert_eq(watchface_quick_launch_fake.call_count, 0);
}

PBL_TEST(double_press, nothing_to_open_is_a_normal_press) {
  watchface_quick_launch_fake.return_val = false;
  prv_press(BUTTON_ID_BACK, 0, 80);
  pbl_test_assert(!prv_press(BUTTON_ID_BACK, 100, 80));
}

PBL_TEST(double_press, back_dismisses_the_peek) {
  s_peek = true;
  prv_press(BUTTON_ID_BACK, 0, 80);
  s_peek = false;
  pbl_test_assert(!prv_press(BUTTON_ID_BACK, 100, 80));
}

PBL_TEST(double_press, not_over_a_modal) {
  modal_manager_get_enabled_fake.return_val = true;
  prv_press(BUTTON_ID_BACK, 0, 80);
  pbl_test_assert(!prv_press(BUTTON_ID_BACK, 100, 80));
  // One that opens between the presses
  modal_manager_get_enabled_fake.return_val = false;
  prv_press(BUTTON_ID_BACK, 1000, 80);
  modal_manager_get_enabled_fake.return_val = true;
  pbl_test_assert(!prv_press(BUTTON_ID_BACK, 100, 80));
  pbl_test_assert_eq(watchface_quick_launch_fake.call_count, 0);
}

static Uuid s_except;

static bool prv_capture_except(const Uuid *except) {
  s_except = *except;
  return true;
}

PBL_TEST(double_press, back_that_closes_an_app) {
  watchface_launch_last_app_fake.custom_fake = prv_capture_except;
  prv_run_app(5, ProcessVisibilityShown);
  prv_press(BUTTON_ID_BACK, 0, 80);
  prv_run_app(2, ProcessVisibilityHidden);
  pbl_test_assert(prv_press(BUTTON_ID_BACK, 100, 80));
  pbl_test_assert_eq(s_except.byte15, 5);

  // Still closing at the second press
  prv_run_app(5, ProcessVisibilityShown);
  prv_press(BUTTON_ID_BACK, 1000, 80);
  s_context.closing_state = ProcessRunState_GracefullyClosing;
  pbl_test_assert(prv_press(BUTTON_ID_BACK, 100, 80));
  pbl_test_assert_eq(watchface_launch_last_app_fake.call_count, 2);
}

PBL_TEST(double_press, inside_an_app) {
  prv_run_app(5, ProcessVisibilityShown);
  // Leaves a page, then goes back quickly until the app closes
  prv_press(BUTTON_ID_BACK, 0, 80);
  pbl_test_assert(!prv_press(BUTTON_ID_BACK, 100, 80));
  prv_run_app(2, ProcessVisibilityHidden);
  pbl_test_assert(!prv_press(BUTTON_ID_BACK, 100, 80));

  // Other buttons, and other actions, are for the watchface
  prv_run_app(5, ProcessVisibilityShown);
  s_double[BUTTON_ID_UP] = SOME_APP;
  prv_press(BUTTON_ID_UP, 1000, 80);
  pbl_test_assert(!prv_press(BUTTON_ID_UP, 100, 80));
  s_double[BUTTON_ID_BACK] = SOME_APP;
  prv_press(BUTTON_ID_BACK, 1000, 80);
  prv_run_app(2, ProcessVisibilityHidden);
  pbl_test_assert(!prv_press(BUTTON_ID_BACK, 100, 80));

  // Back in the launcher opens the control center
  s_double[BUTTON_ID_BACK] = APP_ID_QUICK_LAUNCH_LAST_APP;
  prv_press(BUTTON_ID_BACK, 1000, 80);
  prv_run_app(3, ProcessVisibilityQuickLaunch);
  pbl_test_assert(!prv_press(BUTTON_ID_BACK, 100, 80));
  pbl_test_assert_eq(watchface_launch_last_app_fake.call_count, 0);
}

PBL_TEST(double_press, in_every_app) {
  s_in_apps = true;
  watchface_launch_last_app_fake.custom_fake = prv_capture_except;
  // The app uses Back itself, so it stays open
  prv_run_app(5, ProcessVisibilityShown);
  pbl_test_assert(!prv_press(BUTTON_ID_BACK, 0, 80));
  pbl_test_assert(prv_press(BUTTON_ID_BACK, 100, 80));
  pbl_test_assert_eq(s_except.byte15, 5);

  // From the launcher
  prv_run_app(2, ProcessVisibilityHidden);
  prv_press(BUTTON_ID_BACK, 1000, 80);
  prv_run_app(3, ProcessVisibilityQuickLaunch);
  pbl_test_assert(prv_press(BUTTON_ID_BACK, 100, 80));
  pbl_test_assert_eq(watchface_launch_last_app_fake.call_count, 2);

  // Another action
  s_double[BUTTON_ID_BACK] = SOME_APP;
  prv_press(BUTTON_ID_BACK, 1000, 80);
  pbl_test_assert(prv_press(BUTTON_ID_BACK, 100, 80));
  pbl_test_assert_eq(watchface_quick_launch_fake.arg0_val, SOME_APP);

  // Other buttons stay with the app
  s_double[BUTTON_ID_UP] = SOME_APP;
  prv_press(BUTTON_ID_UP, 1000, 80);
  pbl_test_assert(!prv_press(BUTTON_ID_UP, 100, 80));

  // Back deletes what was entered
  s_context.back_deletes = true;
  prv_press(BUTTON_ID_BACK, 1000, 80);
  pbl_test_assert(!prv_press(BUTTON_ID_BACK, 100, 80));
}
