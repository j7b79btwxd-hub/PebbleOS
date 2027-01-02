/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <fff.h>
#include <pbl_test.h>
#include <pebble/process_management/app_manager.h>
#include <pebble/services/awake.h>
#include <pebble/services/vibe_pattern.h>
#include <pebble/shell/normal/first_action.h>
#include <pebble/shell/prefs.h>
#include <pebble/ui/modals/modal_manager.h>
#include <shell/system_app_ids.auto.h>

DEFINE_FFF_GLOBALS;

FAKE_VALUE_FUNC(AppInstallId, app_manager_get_current_app_id);
FAKE_VALUE_FUNC(bool, awake_is_seen);
FAKE_VALUE_FUNC(FirstAction, shell_prefs_get_first_action);
FAKE_VALUE_FUNC(ModalPriority, modal_manager_get_focused_priority);
FAKE_VALUE_FUNC(bool, vibe_pattern_enqueue_effect, VibeEffect, uint8_t);
FAKE_VALUE_FUNC(bool, vibe_pattern_enqueue_step, uint32_t, bool);
FAKE_VOID_FUNC(vibe_pattern_trigger_start);

PBL_TEST_SETUP(first_action) {
  RESET_FAKE(app_manager_get_current_app_id);
  RESET_FAKE(awake_is_seen);
  RESET_FAKE(shell_prefs_get_first_action);
  RESET_FAKE(modal_manager_get_focused_priority);
  RESET_FAKE(vibe_pattern_trigger_start);
  shell_prefs_get_first_action_fake.return_val = FirstActionWake;
  modal_manager_get_focused_priority_fake.return_val = ModalPriorityInvalid;
}

PBL_TEST(first_action, interact_blocks_nothing) {
  shell_prefs_get_first_action_fake.return_val = FirstActionInteract;
  pbl_test_assert(!first_action_handle_button(BUTTON_ID_UP, true));
  pbl_test_assert(!first_action_handle_button(BUTTON_ID_UP, false));
  pbl_test_assert(!first_action_handle_touch());
}

PBL_TEST(first_action, blocks_press_and_its_release) {
  pbl_test_assert(first_action_handle_button(BUTTON_ID_UP, true));
  // The press woke the watch, and another button may follow before the release
  awake_is_seen_fake.return_val = true;
  pbl_test_assert(!first_action_handle_button(BUTTON_ID_SELECT, true));
  pbl_test_assert(first_action_handle_button(BUTTON_ID_UP, false));
  pbl_test_assert(!first_action_handle_button(BUTTON_ID_SELECT, false));
  pbl_test_assert(!first_action_handle_button(BUTTON_ID_UP, true));
  pbl_test_assert(!first_action_handle_button(BUTTON_ID_UP, false));
  pbl_test_assert_eq(vibe_pattern_trigger_start_fake.call_count, 0);
}

PBL_TEST(first_action, release_of_normal_press_passes_once_asleep) {
  awake_is_seen_fake.return_val = true;
  pbl_test_assert(!first_action_handle_button(BUTTON_ID_UP, true));
  awake_is_seen_fake.return_val = false;
  pbl_test_assert(!first_action_handle_button(BUTTON_ID_UP, false));
}

PBL_TEST(first_action, vibrates_only_when_blocked) {
  shell_prefs_get_first_action_fake.return_val = FirstActionVibrate;
  pbl_test_assert(first_action_handle_touch());
  pbl_test_assert_eq(vibe_pattern_trigger_start_fake.call_count, 1);
  awake_is_seen_fake.return_val = true;
  pbl_test_assert(!first_action_handle_touch());
  pbl_test_assert_eq(vibe_pattern_trigger_start_fake.call_count, 1);
}

PBL_TEST(first_action, calls_and_alarms_pass) {
  modal_manager_get_focused_priority_fake.return_val = ModalPriorityPhone;
  pbl_test_assert(!first_action_handle_button(BUTTON_ID_UP, true));
  modal_manager_get_focused_priority_fake.return_val = ModalPriorityAlarm;
  pbl_test_assert(!first_action_handle_touch());
  modal_manager_get_focused_priority_fake.return_val = ModalPriorityNotification;
  pbl_test_assert(first_action_handle_touch());
}

PBL_TEST(first_action, music_controls_pass) {
  app_manager_get_current_app_id_fake.return_val = APP_ID_MUSIC;
  pbl_test_assert(!first_action_handle_button(BUTTON_ID_UP, true));
  pbl_test_assert(!first_action_handle_button(BUTTON_ID_UP, false));
  pbl_test_assert(first_action_handle_button(BUTTON_ID_BACK, true));
  pbl_test_assert(first_action_handle_button(BUTTON_ID_BACK, false));
  pbl_test_assert(first_action_handle_touch());
  // A notification over the app takes the buttons
  modal_manager_get_focused_priority_fake.return_val = ModalPriorityNotification;
  pbl_test_assert(first_action_handle_button(BUTTON_ID_UP, true));
}
