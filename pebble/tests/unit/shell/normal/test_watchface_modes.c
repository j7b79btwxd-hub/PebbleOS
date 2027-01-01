/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <string.h>

#include <pbl/wire/wire.h>

#include <pbl_test.h>
#include <pebble/core/event_loop.h>
#include <pebble/process_management/app_manager.h>
#include <pebble/services/device_mode.h>
#include <pebble/services/lock.h>
#include <pebble/shell/normal/watchface.h>
#include <pebble/ui/popup_menu.h>

#define FACE_A 1
#define FACE_B 2
#define FACE_C 3

// Fakes
////////////////////////////////////////////////////////////////

static DeviceMode s_mode;
//! INSTALL_ID_INVALID to follow Normal
static AppInstallId s_faces[DeviceModeCount];
static AppInstallId s_running;
static bool s_watchface_running;
static bool s_locked;
static int s_num_launches;
static const PopupMenuConfig *s_popup;
static int s_num_popups;
static struct pbl_wire_subscriber *s_subscriber;

struct pbl_wire_channel device_mode_chan;

void pbl_wire_subscribe(struct pbl_wire_subscriber *subscriber) {
  s_subscriber = subscriber;
}

DeviceMode device_mode_get(void) {
  return s_mode;
}

const char *mode_settings_get_mode_name(DeviceMode mode) {
  return (mode == DeviceModeTheater) ? "Theater" : "Normal";
}

AppInstallId watchface_get_for_mode(DeviceMode mode) {
  return s_faces[mode];
}

void watchface_set_for_mode(DeviceMode mode, AppInstallId id) {
  s_faces[mode] = id;
}

AppInstallId watchface_get_default_install_id(void) {
  return (s_faces[s_mode] != INSTALL_ID_INVALID) ? s_faces[s_mode] : s_faces[DeviceModeNormal];
}

void watchface_launch_default(const CompositorTransition *animation) {
  s_num_launches++;
  s_running = watchface_get_default_install_id();
}

bool app_manager_is_watchface_running(void) {
  return s_watchface_running;
}

AppInstallId app_manager_get_current_app_id(void) {
  return s_running;
}

bool lock_service_is_locked(void) {
  return s_locked;
}

bool launcher_popups_are_blocked(void) {
  return false;
}

void main_work_call(pbl_work_call_fn_t callback, void *data) {
  callback(data);
}

void popup_menu_push_modal(const char *title, uint16_t num_items, const PopupMenuConfig *config,
                           void *context, ModalPriority priority) {
  pbl_test_assert_eq(num_items, 2);
  s_popup = config;
  s_num_popups++;
}

// Helpers
////////////////////////////////////////////////////////////////

static void prv_answer(uint16_t index) {
  pbl_test_assert(s_popup->select(index, nullptr));
  s_popup->closed(nullptr);
  s_popup = nullptr;
}

static void prv_change_mode(DeviceMode mode) {
  s_mode = mode;
  s_subscriber->fn(nullptr, nullptr);
}

PBL_TEST_SETUP(watchface_modes) {
  s_mode = DeviceModeNormal;
  for (DeviceMode mode = 0; mode < DeviceModeCount; mode++) {
    s_faces[mode] = INSTALL_ID_INVALID;
  }
  s_faces[DeviceModeNormal] = FACE_A;
  s_running = FACE_A;
  s_watchface_running = true;
  s_locked = false;
  s_num_launches = 0;
  s_num_popups = 0;
  s_popup = nullptr;
  watchface_modes_init();
}

PBL_TEST_TEARDOWN(watchface_modes) {
  if (s_popup) {
    s_popup->closed(nullptr);
  }
}

// Tests
////////////////////////////////////////////////////////////////

PBL_TEST(watchface_modes, normal_does_not_ask_if_all_follow_it) {
  watchface_handle_picked(FACE_B);
  pbl_test_assert_eq(s_num_popups, 0);
  pbl_test_assert_eq(s_faces[DeviceModeNormal], FACE_B);
}

PBL_TEST(watchface_modes, normal_only) {
  s_faces[DeviceModeSleep] = FACE_C;
  watchface_handle_picked(FACE_B);
  pbl_test_assert_eq(s_num_popups, 1);
  pbl_test_assert_str_eq(s_popup->get_label(1, nullptr), "Only Normal");
  prv_answer(1);
  pbl_test_assert_eq(s_faces[DeviceModeNormal], FACE_B);
  pbl_test_assert_eq(s_faces[DeviceModeSleep], FACE_C);
}

PBL_TEST(watchface_modes, normal_for_all) {
  s_faces[DeviceModeSleep] = FACE_C;
  watchface_handle_picked(FACE_B);
  prv_answer(0);
  pbl_test_assert_eq(s_faces[DeviceModeNormal], FACE_B);
  pbl_test_assert_eq(s_faces[DeviceModeSleep], INSTALL_ID_INVALID);
}

PBL_TEST(watchface_modes, another_mode_always_asks) {
  s_mode = DeviceModeTheater;
  watchface_handle_picked(FACE_B);
  pbl_test_assert_eq(s_num_popups, 1);
  pbl_test_assert_str_eq(s_popup->get_label(1, nullptr), "Only Theater");
  prv_answer(1);
  pbl_test_assert_eq(s_faces[DeviceModeNormal], FACE_A);
  pbl_test_assert_eq(s_faces[DeviceModeTheater], FACE_B);

  watchface_handle_picked(FACE_C);
  prv_answer(0);
  pbl_test_assert_eq(s_faces[DeviceModeNormal], FACE_C);
  pbl_test_assert_eq(s_faces[DeviceModeTheater], INSTALL_ID_INVALID);
}

PBL_TEST(watchface_modes, same_watchface_does_not_ask) {
  s_mode = DeviceModeTheater;
  watchface_handle_picked(FACE_A);
  pbl_test_assert_eq(s_num_popups, 0);
  pbl_test_assert_eq(s_faces[DeviceModeTheater], INSTALL_ID_INVALID);
}

PBL_TEST(watchface_modes, open_question_is_about_the_last_pick) {
  s_mode = DeviceModeTheater;
  watchface_handle_picked(FACE_B);
  watchface_handle_picked(FACE_C);
  pbl_test_assert_eq(s_num_popups, 1);
  prv_answer(0);
  pbl_test_assert_eq(s_faces[DeviceModeNormal], FACE_C);
}

PBL_TEST(watchface_modes, locked_only_changes_the_current_mode) {
  s_mode = DeviceModeTheater;
  s_locked = true;
  watchface_handle_picked(FACE_B);
  pbl_test_assert_eq(s_num_popups, 0);
  pbl_test_assert_eq(s_faces[DeviceModeTheater], FACE_B);
  pbl_test_assert_eq(s_faces[DeviceModeNormal], FACE_A);
}

PBL_TEST(watchface_modes, follows_the_mode) {
  s_faces[DeviceModeSleep] = FACE_B;
  prv_change_mode(DeviceModeTheater);
  pbl_test_assert_eq(s_num_launches, 0);
  prv_change_mode(DeviceModeSleep);
  pbl_test_assert_eq(s_running, FACE_B);
  prv_change_mode(DeviceModeNormal);
  pbl_test_assert_eq(s_running, FACE_A);
  pbl_test_assert_eq(s_num_launches, 2);
}

PBL_TEST(watchface_modes, does_not_leave_an_app) {
  s_faces[DeviceModeSleep] = FACE_B;
  s_watchface_running = false;
  prv_change_mode(DeviceModeSleep);
  pbl_test_assert_eq(s_num_launches, 0);
}

PBL_TEST(watchface_modes, ignores_other_settings) {
  // A watchface that something else started stays
  s_running = FACE_C;
  s_subscriber->fn(nullptr, nullptr);
  pbl_test_assert_eq(s_num_launches, 0);
}
