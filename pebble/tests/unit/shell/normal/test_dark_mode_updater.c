/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <string.h>

#include <pbl/kernel/time.h>
#include <pbl/wire/wire.h>

#include <apps/normal/shell/normal/dark_mode_updater.h>
#include <pbl_test.h>
#include <pebble/services/device_mode.h>
#include <pebble/shell/prefs.h>
#include <pebble/shell/system_theme.h>

// Fakes
////////////////////////////////////////////////////////////////
#include <fake_rtc.h>
#include <fake_work.h>

static DeviceMode s_device_mode;
static DarkMode s_dark_modes[DeviceModeCount];
static DarkModeSchedule s_schedules[DeviceModeCount];

DeviceMode device_mode_get(void) {
  return s_device_mode;
}

DarkMode device_mode_get_dark_mode(DeviceMode mode) {
  return s_dark_modes[mode];
}

void device_mode_get_dark_mode_schedule(DeviceMode mode, DarkModeSchedule *schedule_out) {
  *schedule_out = s_schedules[mode];
}

static bool s_theme_dark;

void system_theme_set_dark_mode(bool dark_mode) {
  s_theme_dark = dark_mode;
}

static int s_num_events;

struct pbl_wire_channel dark_mode_chan;
struct pbl_wire_channel device_mode_chan;

static struct pbl_wire_subscriber *s_subscriber;

void pbl_wire_subscribe(struct pbl_wire_subscriber *subscriber) {
  pbl_test_assert_ptr_eq(subscriber->chan, &device_mode_chan);
  s_subscriber = subscriber;
}

void pbl_wire_publish(struct pbl_wire_channel *subscribers, void *data) {
  pbl_test_assert_ptr_eq(subscribers, &dark_mode_chan);
  s_num_events++;
}

// Helpers
////////////////////////////////////////////////////////////////

static void prv_set_time(int hour, int minute) {
  pbl_realtime_set((hour * 60 + minute) * 60);
}

static bool prv_follows_minutes(void) {
  for (size_t i = 0; i < PBL_ARRAY_SIZE(s_fake_wallclock_started); i++) {
    const struct pbl_wallclock_work *w = s_fake_wallclock_started[i];
    if (w != nullptr && w->unit_ms == 60000U && w->every == 1U) {
      return true;
    }
  }
  return false;
}

static void prv_fire_minute(int hour, int minute) {
  prv_set_time(hour, minute);
  fake_wallclock_work_advance(60, 1);
}

static bool prv_is_active(int from_hour, int from_minute, int to_hour, int to_minute, int hour,
                          int minute) {
  const DarkModeSchedule schedule = {
    .from_hour = from_hour,
    .from_minute = from_minute,
    .to_hour = to_hour,
    .to_minute = to_minute,
  };
  return dark_mode_schedule_is_active(&schedule, hour * 60 + minute);
}

// Setup
////////////////////////////////////////////////////////////////

PBL_TEST_SETUP(dark_mode_updater) {
  fake_rtc_init(0, 0);
  s_device_mode = DeviceModeNormal;
  memset(s_dark_modes, 0, sizeof(s_dark_modes));
  for (DeviceMode mode = 0; mode < DeviceModeCount; mode++) {
    s_schedules[mode] = (DarkModeSchedule){.from_hour = 19, .from_minute = 0, .to_hour = 7};
  }
  s_theme_dark = false;
  s_num_events = 0;
}

PBL_TEST_TEARDOWN(dark_mode_updater) {
  fake_wallclock_work_cleanup();
}

// Tests
////////////////////////////////////////////////////////////////

PBL_TEST(dark_mode_updater, schedule_within_day) {
  pbl_test_assert(!prv_is_active(9, 30, 17, 0, 9, 29));
  pbl_test_assert(prv_is_active(9, 30, 17, 0, 9, 30));
  pbl_test_assert(prv_is_active(9, 30, 17, 0, 16, 59));
  pbl_test_assert(!prv_is_active(9, 30, 17, 0, 17, 0));
  pbl_test_assert(!prv_is_active(9, 30, 17, 0, 23, 59));
}

PBL_TEST(dark_mode_updater, schedule_wraps_past_midnight) {
  pbl_test_assert(!prv_is_active(19, 0, 7, 0, 18, 59));
  pbl_test_assert(prv_is_active(19, 0, 7, 0, 19, 0));
  pbl_test_assert(prv_is_active(19, 0, 7, 0, 23, 59));
  pbl_test_assert(prv_is_active(19, 0, 7, 0, 0, 0));
  pbl_test_assert(prv_is_active(19, 0, 7, 0, 6, 59));
  pbl_test_assert(!prv_is_active(19, 0, 7, 0, 7, 0));
  pbl_test_assert(!prv_is_active(19, 0, 7, 0, 12, 0));
}

PBL_TEST(dark_mode_updater, schedule_ends_at_midnight) {
  pbl_test_assert(prv_is_active(22, 0, 0, 0, 23, 59));
  pbl_test_assert(!prv_is_active(22, 0, 0, 0, 0, 0));
  pbl_test_assert(prv_is_active(0, 0, 6, 0, 0, 0));
  pbl_test_assert(!prv_is_active(0, 0, 6, 0, 23, 59));
}

PBL_TEST(dark_mode_updater, schedule_start_equals_end_is_empty) {
  for (int minute = 0; minute < 24 * 60; minute++) {
    pbl_test_assert(!prv_is_active(8, 15, 8, 15, minute / 60, minute % 60));
  }
}

PBL_TEST(dark_mode_updater, off_and_on) {
  dark_mode_updater_init();
  pbl_test_assert(!s_theme_dark);
  pbl_test_assert(!prv_follows_minutes());

  s_dark_modes[DeviceModeNormal] = DarkModeOn;
  dark_mode_updater_prefs_changed();
  pbl_test_assert(s_theme_dark);
  pbl_test_assert_eq(s_num_events, 1);
  // Nothing to follow outside of Scheduled mode
  pbl_test_assert(!prv_follows_minutes());

  // No event when the effective mode stays the same
  dark_mode_updater_prefs_changed();
  pbl_test_assert_eq(s_num_events, 1);

  s_dark_modes[DeviceModeNormal] = DarkModeOff;
  dark_mode_updater_prefs_changed();
  pbl_test_assert(!s_theme_dark);
  pbl_test_assert_eq(s_num_events, 2);
}

PBL_TEST(dark_mode_updater, init_does_not_announce) {
  s_dark_modes[DeviceModeNormal] = DarkModeOn;
  dark_mode_updater_init();
  pbl_test_assert(s_theme_dark);
  pbl_test_assert_eq(s_num_events, 0);
}

PBL_TEST(dark_mode_updater, schedule_follows_minute_tick) {
  prv_set_time(18, 58);
  s_dark_modes[DeviceModeNormal] = DarkModeScheduled;
  dark_mode_updater_init();
  pbl_test_assert(!s_theme_dark);
  pbl_test_assert(prv_follows_minutes());

  prv_fire_minute(18, 59);
  pbl_test_assert(!s_theme_dark);
  pbl_test_assert_eq(s_num_events, 0);

  prv_fire_minute(19, 0);
  pbl_test_assert(s_theme_dark);
  pbl_test_assert_eq(s_num_events, 1);

  prv_fire_minute(19, 1);
  pbl_test_assert_eq(s_num_events, 1);

  prv_fire_minute(7, 0);
  pbl_test_assert(!s_theme_dark);
  pbl_test_assert_eq(s_num_events, 2);

  // Leaving Scheduled mode stops following the clock
  s_dark_modes[DeviceModeNormal] = DarkModeOff;
  dark_mode_updater_prefs_changed();
  pbl_test_assert(!prv_follows_minutes());
  pbl_test_assert_eq(s_num_events, 2);
}

PBL_TEST(dark_mode_updater, schedule_change_applies_right_away) {
  prv_set_time(12, 0);
  s_dark_modes[DeviceModeNormal] = DarkModeScheduled;
  dark_mode_updater_init();
  pbl_test_assert(!s_theme_dark);

  s_schedules[DeviceModeNormal] =
      (DarkModeSchedule){.from_hour = 11, .from_minute = 30, .to_hour = 13};
  dark_mode_updater_prefs_changed();
  pbl_test_assert(s_theme_dark);
  pbl_test_assert_eq(s_num_events, 1);
}

PBL_TEST(dark_mode_updater, follows_the_device_mode) {
  prv_set_time(12, 0);
  s_dark_modes[DeviceModeSleep] = DarkModeOn;
  s_dark_modes[DeviceModeTheater] = DarkModeScheduled;
  dark_mode_updater_init();
  pbl_test_assert(!s_theme_dark);

  s_device_mode = DeviceModeSleep;
  s_subscriber->fn(nullptr, nullptr);
  pbl_test_assert(s_theme_dark);
  pbl_test_assert_eq(s_num_events, 1);
  pbl_test_assert(!prv_follows_minutes());

  // The clock is only followed in the mode with the schedule
  s_device_mode = DeviceModeTheater;
  s_subscriber->fn(nullptr, nullptr);
  pbl_test_assert(!s_theme_dark);
  pbl_test_assert(prv_follows_minutes());

  s_device_mode = DeviceModeNormal;
  s_subscriber->fn(nullptr, nullptr);
  pbl_test_assert(!s_theme_dark);
  pbl_test_assert(!prv_follows_minutes());
}

PBL_TEST(dark_mode_updater, each_mode_has_its_schedule) {
  prv_set_time(12, 0);
  s_dark_modes[DeviceModeNormal] = DarkModeScheduled;
  s_dark_modes[DeviceModeQuiet] = DarkModeScheduled;
  s_schedules[DeviceModeQuiet] = (DarkModeSchedule){.from_hour = 11, .to_hour = 13};
  dark_mode_updater_init();
  pbl_test_assert(!s_theme_dark);

  s_device_mode = DeviceModeQuiet;
  s_subscriber->fn(nullptr, nullptr);
  pbl_test_assert(s_theme_dark);

  prv_fire_minute(13, 0);
  pbl_test_assert(!s_theme_dark);
}
