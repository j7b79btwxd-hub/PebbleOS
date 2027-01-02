/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/kernel/time.h>
#include <pbl/kernel/work.h>
#include <pbl/util/units.h>

#include <apps/normal/shell/normal/update_reminder.h>
#include <pbl_test.h>
#include <pebble/core/event_loop.h>
#include <pebble/popups/update_reminder_ui.h>
#include <pebble/process_management/app_manager.h>
#include <pebble/services/device_mode.h>
#include <pebble/services/light.h>
#include <pebble/services/lock.h>
#include <pebble/shell/prefs.h>
#include <pebble/system/version.h>
#include <pebble/ui/modals/modal_manager.h>

// Fakes
////////////////////////////////////////////////////////////////

#define FIRMWARE 1800000000
#define START    (FIRMWARE + 1000)

const FirmwareMetadata TINTIN_METADATA = {.version_timestamp = FIRMWARE};

static UpdateReminderPlan s_plan;
static bool s_enabled;
static time_t s_now;
static int s_num_shown;
static int s_days;
static bool s_on_watchface;
static bool s_light;
static bool s_locked;
static DeviceMode s_mode;
static ModalProperty s_modals;
static pbl_work_fn_t s_poll;

time_t pbl_realtime(void) {
  return s_now;
}

UpdateReminderPlan shell_prefs_get_update_reminder_plan(void) {
  return s_plan;
}

void shell_prefs_set_update_reminder_plan(const UpdateReminderPlan *plan) {
  s_plan = *plan;
}

bool shell_prefs_get_update_reminder(void) {
  return s_enabled;
}

void update_reminder_ui_show(int days) {
  s_days = days;
  s_num_shown++;
}

bool app_manager_is_watchface_running(void) {
  return s_on_watchface;
}

bool modal_manager_get_enabled(void) {
  return true;
}

ModalProperty modal_manager_get_properties(void) {
  return s_modals;
}

bool launcher_popups_are_blocked(void) {
  return false;
}

bool light_is_on(void) {
  return s_light;
}

bool lock_service_is_locked(void) {
  return s_locked;
}

DeviceMode device_mode_get(void) {
  return s_mode;
}

void main_work_call(pbl_work_call_fn_t fn, void *data) {
  fn(data);
}

void pbl_wallclock_work_init(struct pbl_wallclock_work *w, pbl_work_fn_t fn) {
  s_poll = fn;
}

void pbl_wallclock_work_start(struct pbl_workq *q, struct pbl_wallclock_work *w, uint32_t unit_s,
                              uint32_t every) {
}

struct pbl_workq pbl_sys_workq_high;

// Tests
////////////////////////////////////////////////////////////////

//! @return Popups shown at that time
static int prv_shown_at(time_t now) {
  const int before = s_num_shown;
  s_now = now;
  s_poll(nullptr);
  return s_num_shown - before;
}

PBL_TEST_SETUP(update_reminder) {
  s_plan = (UpdateReminderPlan){};
  s_enabled = true;
  s_on_watchface = true;
  s_light = false;
  s_locked = false;
  s_mode = DeviceModeNormal;
  s_modals = ModalPropertyDefault;
  s_num_shown = 0;
  s_now = START;
  update_reminder_init();
}

PBL_TEST(update_reminder, intervals) {
  const int days[] = {7, 14, 28, 42, 56};
  time_t last = START;
  for (size_t i = 0; i < sizeof(days) / sizeof(days[0]); i++) {
    const time_t due = START + days[i] * PBL_SEC_PER_DAY;
    pbl_test_assert_eq(prv_shown_at(last + 1), 0);
    pbl_test_assert_eq(prv_shown_at(due - 1), 0);
    pbl_test_assert_eq(prv_shown_at(due), 1);
    pbl_test_assert_eq(s_days, days[i]);
    last = due;
  }
}

PBL_TEST(update_reminder, restart_keeps_the_plan) {
  s_now = START + 3 * PBL_SEC_PER_DAY;
  update_reminder_init();
  pbl_test_assert_eq(prv_shown_at(START + 7 * PBL_SEC_PER_DAY), 1);
}

PBL_TEST(update_reminder, new_firmware_starts_again) {
  pbl_test_assert_eq(prv_shown_at(START + 7 * PBL_SEC_PER_DAY), 1);
  // As the plan of another firmware
  s_plan.firmware--;
  const time_t install = START + 13 * PBL_SEC_PER_DAY;
  pbl_test_assert_eq(prv_shown_at(install), 0);
  pbl_test_assert_eq(prv_shown_at(install + 7 * PBL_SEC_PER_DAY - 1), 0);
  pbl_test_assert_eq(prv_shown_at(install + 7 * PBL_SEC_PER_DAY), 1);
  pbl_test_assert_eq(prv_shown_at(install + 14 * PBL_SEC_PER_DAY), 1);
}

PBL_TEST(update_reminder, waits_for_a_good_moment) {
  const time_t due = START + 7 * PBL_SEC_PER_DAY;
  s_on_watchface = false;
  pbl_test_assert_eq(prv_shown_at(due), 0);
  s_on_watchface = true;
  s_modals = ModalProperty_Exists;
  pbl_test_assert_eq(prv_shown_at(due + 300), 0);
  s_modals = ModalPropertyDefault;
  s_light = true;
  pbl_test_assert_eq(prv_shown_at(due + 600), 0);
  s_light = false;
  s_locked = true;
  pbl_test_assert_eq(prv_shown_at(due + 1200), 0);
  s_locked = false;
  s_mode = DeviceModeSleep;
  pbl_test_assert_eq(prv_shown_at(due + 1800), 0);
  s_mode = DeviceModeTheater;
  pbl_test_assert_eq(prv_shown_at(due + 2400), 0);
  s_mode = DeviceModeQuiet;
  pbl_test_assert_eq(prv_shown_at(due + 3000), 1);
  // The next one is 7 days after this one
  pbl_test_assert_eq(prv_shown_at(due + 2999 + 7 * PBL_SEC_PER_DAY), 0);
  pbl_test_assert_eq(prv_shown_at(due + 3000 + 7 * PBL_SEC_PER_DAY), 1);
}

PBL_TEST(update_reminder, off) {
  s_enabled = false;
  pbl_test_assert_eq(prv_shown_at(START + 7 * PBL_SEC_PER_DAY), 0);
  s_enabled = true;
  pbl_test_assert_eq(prv_shown_at(START + 8 * PBL_SEC_PER_DAY), 0);
  pbl_test_assert_eq(prv_shown_at(START + 14 * PBL_SEC_PER_DAY), 1);
}

PBL_TEST(update_reminder, wrong_clock) {
  // Not set after a restart
  pbl_test_assert_eq(prv_shown_at(0), 0);
  pbl_test_assert_eq(s_plan.next, START + 7 * PBL_SEC_PER_DAY);
  // Set to a year ahead at the install, then corrected
  s_plan = (UpdateReminderPlan){};
  pbl_test_assert_eq(prv_shown_at(START + 365 * PBL_SEC_PER_DAY), 0);
  pbl_test_assert_eq(prv_shown_at(START), 0);
  pbl_test_assert_eq(prv_shown_at(START + 7 * PBL_SEC_PER_DAY), 1);
}
