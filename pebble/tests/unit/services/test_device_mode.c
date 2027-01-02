/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <errno.h>
#include <string.h>

#include <pbl/cron/cron.h>
#include <pbl/kernel/work.h>
#include <pbl/util/size.h>

#include <fake_rtc.h>
#include <pbl_test.h>
#include <pebble/services/accel_manager.h>
#include <pebble/services/activity/activity.h>
#include <pebble/services/activity/workout_service.h>
#include <pebble/services/device_mode.h>
#include <pebble/services/light.h>
#include <pebble/services/notifications/alerts_preferences_private.h>
#include <pebble/services/notifications/do_not_disturb.h>
#include <pebble/services/persist.h>
#include <pebble/services/vibe_pattern.h>
#include <pebble/shell/prefs.h>

#define MAX_KEYS 40

static struct {
  size_t len;
  uint8_t data[64];
} s_store[MAX_KEYS];
static uint32_t s_normal_time_ms;
static DarkMode s_normal_dark_mode;
static DarkModeSchedule s_normal_hours;

void persist_service_client_open(const Uuid *uuid) {
}

int persist_service_get(const Uuid *uuid, uint32_t key, void *val, size_t len) {
  if (s_store[key].len != len) {
    return -ENOENT;
  }
  memcpy(val, s_store[key].data, len);
  return 0;
}

int persist_service_set(const Uuid *uuid, uint32_t key, const void *val, size_t len) {
  s_store[key].len = len;
  memcpy(s_store[key].data, val, len);
  return 0;
}

static BacklightDynamicMode s_dynamic_mode;

BacklightDynamicMode backlight_get_dynamic_mode(void) {
  return s_dynamic_mode;
}

void backlight_set_dynamic_mode(BacklightDynamicMode mode) {
  s_dynamic_mode = mode;
}

uint32_t backlight_get_manual_timeout_ms(void) {
  return s_normal_time_ms;
}

void backlight_set_manual_timeout_ms(uint32_t timeout_ms) {
  s_normal_time_ms = timeout_ms;
}

DarkMode shell_prefs_get_dark_mode(void) {
  return s_normal_dark_mode;
}

void shell_prefs_set_dark_mode(DarkMode mode) {
  s_normal_dark_mode = mode;
}

// Preferences that Normal and Quiet use
static struct {
  bool wake;
  bool light;
  bool touch;
  bool muted;
  uint8_t volume;
  uint8_t vibe_level;
  bool quiet_wake;
  bool quiet_light;
  bool quiet_touch_light;
  bool quiet_mute;
  bool quiet_auto_dismiss;
  DndNotificationMode quiet_show;
  AlertMask quiet_mask;
} s_prefs;

#define PREF(type, get, set, field) \
  type get(void) {                  \
    return s_prefs.field;           \
  }                                 \
  void set(type value) {            \
    s_prefs.field = value;          \
  }

PREF(bool, backlight_is_motion_enabled, backlight_set_motion_enabled, wake)
PREF(bool, alerts_preferences_get_notification_backlight,
     alerts_preferences_set_notification_backlight, light)
PREF(bool, touch_is_globally_enabled, touch_set_globally_enabled, touch)
PREF(bool, alerts_preferences_get_speaker_muted, alerts_preferences_set_speaker_muted, muted)
PREF(uint8_t, alerts_preferences_get_speaker_volume, alerts_preferences_set_speaker_volume, volume)
PREF(uint8_t, shell_prefs_get_vibe_level, shell_prefs_set_vibe_level, vibe_level)
PREF(bool, alerts_preferences_dnd_get_motion_backlight, alerts_preferences_dnd_set_motion_backlight,
     quiet_wake)
PREF(bool, alerts_preferences_dnd_get_notification_backlight,
     alerts_preferences_dnd_set_notification_backlight, quiet_light)
PREF(bool, alerts_preferences_dnd_get_touch_backlight, alerts_preferences_dnd_set_touch_backlight,
     quiet_touch_light)
PREF(bool, alerts_preferences_dnd_get_mute_speaker, alerts_preferences_dnd_set_mute_speaker,
     quiet_mute)
PREF(bool, alerts_preferences_dnd_get_auto_dismiss, alerts_preferences_dnd_set_auto_dismiss,
     quiet_auto_dismiss)
PREF(DndNotificationMode, alerts_preferences_dnd_get_show_notifications,
     alerts_preferences_dnd_set_show_notifications, quiet_show)
PREF(AlertMask, alerts_preferences_dnd_get_mask, alerts_preferences_dnd_set_mask, quiet_mask)

bool pbl_sys_work_call(pbl_work_call_fn_t cb, void *data) {
  cb(data);
  return true;
}

void shell_prefs_get_dark_mode_schedule(DarkModeSchedule *schedule_out) {
  *schedule_out = s_normal_hours;
}

void shell_prefs_set_dark_mode_schedule(const DarkModeSchedule *schedule) {
  s_normal_hours = *schedule;
}

static bool s_quiet;

bool do_not_disturb_is_active(void) {
  return s_quiet;
}

bool do_not_disturb_is_manually_enabled(void) {
  return s_quiet;
}

static time_t s_bedtime;

void activity_set_bedtime(time_t utc) {
  s_bedtime = utc;
}

static bool s_event_ongoing;

bool calendar_event_is_ongoing(void) {
  return s_event_ongoing;
}

static bool s_smart;

bool do_not_disturb_is_smart_dnd_enabled(void) {
  return s_smart;
}

void do_not_disturb_set_smart_dnd_enabled(bool enable) {
  s_smart = enable;
}

static int s_num_quiet_resumed;

void do_not_disturb_resume(void) {
  s_num_quiet_resumed++;
}

// As Quiet Time does on every change
void do_not_disturb_set_manually_enabled(bool enable) {
  if (enable != s_quiet) {
    s_quiet = enable;
    if (enable) {
      device_mode_handle_quiet_time_started();
    } else {
      device_mode_handle_quiet_time_ended();
    }
  }
}

static bool s_looks_for_motion;

void accel_manager_set_motion_backlight_enabled(bool enabled) {
  s_looks_for_motion = enabled;
}

static bool s_touch_active;

void touch_set_active(bool active) {
  s_touch_active = active;
}

static bool s_health_paused;

void activity_set_paused(bool paused) {
  s_health_paused = paused;
}

static bool s_workout;

bool workout_service_is_workout_ongoing(void) {
  return s_workout;
}

void light_update_wake_gesture(void) {
}

static uint8_t s_vibration;
void vibe_pattern_set_level(uint8_t level) {
  s_vibration = level;
}

PBL_TEST_SETUP(device_mode) {
  s_bedtime = 0;
  s_quiet = false;
  s_event_ongoing = false;
  s_smart = false;
  s_num_quiet_resumed = 0;
  s_workout = false;
  memset(s_store, 0, sizeof(s_store));
  s_normal_time_ms = 15000;
  s_normal_dark_mode = DarkModeOff;
  s_dynamic_mode = BacklightDynamicMode_Standard;
  memset(&s_prefs, 0, sizeof(s_prefs));
  s_prefs.touch = true;
  s_prefs.volume = 80;
  s_prefs.vibe_level = 100;
  pbl_cron_init();
  s_normal_hours = (DarkModeSchedule){.from_hour = 19, .to_hour = 7};
  device_mode_init();
}

PBL_TEST_TEARDOWN(device_mode) {
  pbl_cron_deinit();
}

PBL_TEST(device_mode, light_time_defaults) {
  pbl_test_assert_eq(device_mode_get_light_time_ms(DeviceModeNormal), 15000);
  pbl_test_assert_eq(device_mode_get_light_time_ms(DeviceModeQuiet), 15000);
  pbl_test_assert_eq(device_mode_get_light_time_ms(DeviceModeTheater), 5000);
  pbl_test_assert_eq(device_mode_get_light_time_ms(DeviceModeSleep), 5000);

  // Quiet follows Normal
  device_mode_set_light_time_ms(DeviceModeNormal, 30000);
  pbl_test_assert_eq(s_normal_time_ms, 30000);
  pbl_test_assert_eq(device_mode_get_light_time_ms(DeviceModeQuiet), 30000);
  pbl_test_assert_eq(device_mode_get_light_time_ms(DeviceModeSleep), 5000);
}

PBL_TEST(device_mode, theater_and_sleep_are_dim) {
  pbl_test_assert_eq(device_mode_get_setting(DeviceModeNormal, ModeSettingBrightness),
                     ModeBrightnessAuto);
  pbl_test_assert_eq(device_mode_get_setting(DeviceModeTheater, ModeSettingBrightness),
                     ModeBrightnessMin);
  pbl_test_assert_eq(device_mode_get_setting(DeviceModeSleep, ModeSettingBrightness),
                     ModeBrightnessMin);
}

PBL_TEST(device_mode, light_time_is_kept_for_each_mode) {
  device_mode_set_light_time_ms(DeviceModeSleep, 10000);
  device_mode_set_light_time_ms(DeviceModeTheater, 60000);
  device_mode_init();
  pbl_test_assert_eq(device_mode_get_light_time_ms(DeviceModeSleep), 10000);
  pbl_test_assert_eq(device_mode_get_light_time_ms(DeviceModeTheater), 60000);
  pbl_test_assert_eq(device_mode_get_light_time_ms(DeviceModeQuiet), 15000);
  pbl_test_assert_eq(device_mode_get_light_time_ms(DeviceModeNormal), 15000);
}

PBL_TEST(device_mode, raise_time_follows_normal_until_set) {
  pbl_test_assert_eq(device_mode_get_raise_time_ms(DeviceModeNormal), 60000);
  pbl_test_assert_eq(device_mode_get_raise_time_ms(DeviceModeSleep), 60000);

  device_mode_set_raise_time_ms(DeviceModeNormal, 120000);
  device_mode_set_raise_time_ms(DeviceModeSleep, 15000);
  device_mode_init();
  pbl_test_assert_eq(device_mode_get_raise_time_ms(DeviceModeNormal), 120000);
  pbl_test_assert_eq(device_mode_get_raise_time_ms(DeviceModeQuiet), 120000);
  pbl_test_assert_eq(device_mode_get_raise_time_ms(DeviceModeSleep), 15000);
}

PBL_TEST(device_mode, light_time_keeps_the_other_settings) {
  device_mode_set_setting(DeviceModeSleep, ModeSettingBrightness, ModeBrightnessMax);
  device_mode_set_light_time_ms(DeviceModeSleep, 5000);
  device_mode_init();
  pbl_test_assert_eq(device_mode_get_setting(DeviceModeSleep, ModeSettingBrightness),
                     ModeBrightnessMax);
}

PBL_TEST(device_mode, dark_mode_defaults) {
  device_mode_set_dark_mode(DeviceModeNormal, DarkModeScheduled);
  pbl_test_assert_eq(s_normal_dark_mode, DarkModeScheduled);
  pbl_test_assert_eq(device_mode_get_dark_mode(DeviceModeNormal), DarkModeScheduled);
  pbl_test_assert_eq(device_mode_get_dark_mode(DeviceModeQuiet), DarkModeScheduled);
  pbl_test_assert_eq(device_mode_get_dark_mode(DeviceModeTheater), DarkModeOn);
  pbl_test_assert_eq(device_mode_get_dark_mode(DeviceModeSleep), DarkModeOn);
}

PBL_TEST(device_mode, dark_mode_is_kept_for_each_mode) {
  device_mode_set_dark_mode(DeviceModeSleep, DarkModeScheduled);
  device_mode_set_dark_mode(DeviceModeTheater, DarkModeOff);
  device_mode_set_dark_mode(DeviceModeNormal, DarkModeScheduled);
  device_mode_init();
  pbl_test_assert_eq(device_mode_get_dark_mode(DeviceModeSleep), DarkModeScheduled);
  pbl_test_assert_eq(device_mode_get_dark_mode(DeviceModeTheater), DarkModeOff);
  pbl_test_assert_eq(device_mode_get_dark_mode(DeviceModeQuiet), DarkModeScheduled);
  pbl_test_assert_eq(device_mode_get_dark_mode(DeviceModeNormal), DarkModeScheduled);
}

PBL_TEST(device_mode, curves_follow_normal_until_set) {
  const LightCurve *custom;
  device_mode_set_curve_choice(DeviceModeNormal, ModeCurveBright);
  pbl_test_assert_eq(s_dynamic_mode, BacklightDynamicMode_Bright);
  pbl_test_assert_eq(device_mode_get_curve_choice(DeviceModeSleep), ModeCurveSame);
  pbl_test_assert_eq(device_mode_get_curve(DeviceModeSleep, &custom), ModeCurveBright);

  device_mode_set_curve_choice(DeviceModeSleep, ModeCurveDim);
  device_mode_init();
  pbl_test_assert_eq(device_mode_get_curve(DeviceModeSleep, &custom), ModeCurveDim);
  pbl_test_assert_eq(device_mode_get_curve(DeviceModeQuiet, &custom), ModeCurveBright);
}

PBL_TEST(device_mode, custom_curves_are_kept_for_each_mode) {
  const LightCurve normal = {.count = 1, .points = {{.lux = 10, .intensity = 50}}};
  const LightCurve quiet = {.count = 1, .points = {{.lux = 10, .intensity = 20}}};
  device_mode_set_custom_curve(DeviceModeNormal, &normal);
  device_mode_set_curve_choice(DeviceModeNormal, ModeCurveCustom);
  device_mode_set_custom_curve(DeviceModeQuiet, &quiet);
  device_mode_init();

  const LightCurve *custom;
  pbl_test_assert_eq(device_mode_get_curve(DeviceModeNormal, &custom), ModeCurveCustom);
  pbl_test_assert_eq(custom->points[0].intensity, 50);
  // Not chosen in Quiet yet
  pbl_test_assert_eq(device_mode_get_curve(DeviceModeQuiet, &custom), ModeCurveCustom);
  pbl_test_assert_eq(custom->points[0].intensity, 50);
  device_mode_set_curve_choice(DeviceModeQuiet, ModeCurveCustom);
  pbl_test_assert_eq(device_mode_get_curve(DeviceModeQuiet, &custom), ModeCurveCustom);
  pbl_test_assert_eq(custom->points[0].intensity, 20);
}

PBL_TEST(device_mode, the_phone_can_replace_a_custom_curve) {
  const LightCurve *custom;
  device_mode_set_curve_choice(DeviceModeNormal, ModeCurveCustom);
  pbl_test_assert_eq(s_dynamic_mode, BacklightDynamicMode_Standard);
  s_dynamic_mode = BacklightDynamicMode_Dim;
  pbl_test_assert_eq(device_mode_get_curve(DeviceModeNormal, &custom), ModeCurveDim);
}

PBL_TEST(device_mode, settings_are_kept_for_each_mode) {
  for (ModeSetting setting = ModeSettingWake; setting < ModeSettingCount; setting++) {
    for (DeviceMode mode = 0; mode < DeviceModeCount; mode++) {
      const uint8_t values[] = {0, 1};
      for (size_t i = 0; i < sizeof(values); i++) {
        const DeviceMode other = (mode == DeviceModeTheater) ? DeviceModeSleep : DeviceModeTheater;
        device_mode_set_setting(other, setting, !values[i]);
        device_mode_set_setting(mode, setting, values[i]);
        device_mode_init();
        pbl_test_assert_eq(device_mode_get_setting(mode, setting), values[i]);
        pbl_test_assert_eq(device_mode_get_setting(other, setting), !values[i]);
      }
    }
  }
}

PBL_TEST(device_mode, normal_shares_the_preferences) {
  device_mode_set_setting(DeviceModeNormal, ModeSettingNotificationLight, true);
  pbl_test_assert(s_prefs.light);
  device_mode_set_setting(DeviceModeNormal, ModeSettingTouch, false);
  pbl_test_assert(!s_prefs.touch);
  // Until it is set there, the other modes follow
  pbl_test_assert(!device_mode_get_setting(DeviceModeSleep, ModeSettingTouch));

  // The volume from before stays for the phone
  device_mode_set_setting(DeviceModeNormal, ModeSettingVolume, 0);
  pbl_test_assert(s_prefs.muted);
  pbl_test_assert_eq(s_prefs.volume, 80);
  s_prefs.muted = false;
  pbl_test_assert_eq(device_mode_get_setting(DeviceModeNormal, ModeSettingVolume), 80);
}

PBL_TEST(device_mode, quiet_shares_the_quiet_time_preferences) {
  device_mode_set_setting(DeviceModeQuiet, ModeSettingCalls, true);
  pbl_test_assert_eq(s_prefs.quiet_mask, AlertMaskPhoneCalls);
  device_mode_set_setting(DeviceModeQuiet, ModeSettingNotifications, true);
  pbl_test_assert_eq(s_prefs.quiet_mask, AlertMaskAllOn);
  device_mode_set_setting(DeviceModeQuiet, ModeSettingCalls, false);
  pbl_test_assert(device_mode_get_setting(DeviceModeQuiet, ModeSettingNotifications));

  device_mode_set_setting(DeviceModeQuiet, ModeSettingShowNotifications, false);
  pbl_test_assert_eq(s_prefs.quiet_show, DndNotificationModeHide);
  device_mode_set_setting(DeviceModeQuiet, ModeSettingAppSound, false);
  pbl_test_assert(s_prefs.quiet_mute);
}

PBL_TEST(device_mode, only_the_user_lights_theater_and_sleep_by_default) {
  static const ModeSetting settings[] = {
    ModeSettingWake,       ModeSettingNotificationLight, ModeSettingCallLight,
    ModeSettingAlarmLight, ModeSettingAppLight,          ModeSettingBatteryLight,
  };
  for (size_t i = 0; i < PBL_ARRAY_SIZE(settings); i++) {
    // Except for an alarm in Sleep
    pbl_test_assert_eq(device_mode_get_setting(DeviceModeSleep, settings[i]),
                       settings[i] == ModeSettingAlarmLight);
    pbl_test_assert(!device_mode_get_setting(DeviceModeTheater, settings[i]));
    device_mode_set_setting(DeviceModeTheater, settings[i], true);
    pbl_test_assert(device_mode_get_setting(DeviceModeTheater, settings[i]));
  }
  pbl_test_assert(device_mode_get_setting(DeviceModeTheater, ModeSettingTouchLight));
  pbl_test_assert(device_mode_get_setting(DeviceModeSleep, ModeSettingTouchLight));

  device_mode_set(DeviceModeTheater);
  pbl_test_assert(device_mode_allows_auto_light());
  device_mode_set_setting(DeviceModeTheater, ModeSettingAppLight, false);
  pbl_test_assert(!device_mode_allows_auto_light());
}

PBL_TEST(device_mode, theater_vibrates_without_sound_by_default) {
  static const ModeSetting vibrations[] = {
    ModeSettingAlarms,           ModeSettingCalls,        ModeSettingNotifications,
    ModeSettingBatteryVibration, ModeSettingAppVibration,
  };
  static const ModeSetting sounds[] = {
    ModeSettingAlarmSound,   ModeSettingCallSound, ModeSettingNotificationSound,
    ModeSettingBatterySound, ModeSettingAppSound,
  };
  for (size_t i = 0; i < PBL_ARRAY_SIZE(vibrations); i++) {
    pbl_test_assert(device_mode_get_setting(DeviceModeTheater, vibrations[i]));
    // Only the alarm wakes the user
    pbl_test_assert_eq(device_mode_get_setting(DeviceModeSleep, vibrations[i]),
                       vibrations[i] == ModeSettingAlarms);
  }
  for (size_t i = 0; i < PBL_ARRAY_SIZE(sounds); i++) {
    pbl_test_assert(!device_mode_get_setting(DeviceModeTheater, sounds[i]));
  }
}

PBL_TEST(device_mode, sleep_is_silent_by_default) {
  pbl_test_assert(device_mode_get_setting(DeviceModeSleep, ModeSettingAlarms));
  pbl_test_assert(device_mode_get_setting(DeviceModeSleep, ModeSettingAlarmSound));
  pbl_test_assert(!device_mode_get_setting(DeviceModeSleep, ModeSettingCalls));
  pbl_test_assert(!device_mode_get_setting(DeviceModeSleep, ModeSettingNotifications));
  pbl_test_assert(!device_mode_get_setting(DeviceModeSleep, ModeSettingNotificationLight));
  pbl_test_assert(!device_mode_get_setting(DeviceModeSleep, ModeSettingAppSound));
  pbl_test_assert(device_mode_get_setting(DeviceModeSleep, ModeSettingShowNotifications));
}

PBL_TEST(device_mode, alarms_stay_silent_after_the_update) {
  // It was a single setting for vibration and sound
  device_mode_set_setting(DeviceModeSleep, ModeSettingAlarms, false);
  pbl_test_assert(!device_mode_get_setting(DeviceModeSleep, ModeSettingAlarmSound));
}

// Quiet has its own schedules
void do_not_disturb_get_schedule_slot(unsigned int index, DoNotDisturbScheduleSlot *slot) {
  *slot = (DoNotDisturbScheduleSlot){};
}

int do_not_disturb_set_schedule_slot(unsigned int index, const DoNotDisturbScheduleSlot *slot) {
  return 0;
}

void do_not_disturb_delete_schedule_slot(unsigned int index) {
}

// Schedules
///////////////////////////////////////////////////////////

// Thursday, March 12, 2015, 00:00 UTC
#define THURSDAY 1426118400

static void prv_set_time(int hour, int minute) {
  fake_rtc_init(0, THURSDAY + (hour * 60 + minute) * 60);
  device_mode_handle_clock_change();
}

static void prv_add_schedule(DeviceMode mode, uint8_t from_hour, uint8_t to_hour) {
  const DoNotDisturbScheduleSlot slot = {
    .enabled = true,
    .kind = DoNotDisturbScheduleKindEveryday,
    .schedule = {.from_hour = from_hour, .to_hour = to_hour},
  };
  pbl_test_assert(device_mode_add_schedule_slot(mode, &slot) >= 0);
}

PBL_TEST(device_mode, schedule_turns_a_mode_on_and_off) {
  prv_set_time(12, 0);
  prv_add_schedule(DeviceModeSleep, 22, 7);
  pbl_test_assert_eq(device_mode_get(), DeviceModeNormal);
  prv_set_time(22, 0);
  pbl_test_assert_eq(device_mode_get(), DeviceModeSleep);
  prv_set_time(24 + 6, 59);
  pbl_test_assert_eq(device_mode_get(), DeviceModeSleep);
  prv_set_time(24 + 7, 0);
  pbl_test_assert_eq(device_mode_get(), DeviceModeNormal);
}

PBL_TEST(device_mode, schedule_is_kept_after_a_restart) {
  prv_set_time(12, 0);
  prv_add_schedule(DeviceModeSleep, 22, 7);
  prv_set_time(23, 0);
  device_mode_init();
  pbl_test_assert_eq(device_mode_get(), DeviceModeSleep);
}

PBL_TEST(device_mode, user_can_leave_a_scheduled_mode) {
  prv_set_time(12, 0);
  prv_add_schedule(DeviceModeSleep, 22, 7);
  prv_set_time(22, 0);
  device_mode_set(DeviceModeNormal);
  prv_set_time(23, 0);
  pbl_test_assert_eq(device_mode_get(), DeviceModeNormal);
  // Another mode is not turned off by the end of the schedule
  device_mode_set(DeviceModeTheater);
  prv_set_time(24 + 7, 0);
  pbl_test_assert_eq(device_mode_get(), DeviceModeTheater);
}

PBL_TEST(device_mode, scheduled_mode_comes_back_after_quiet) {
  prv_set_time(12, 0);
  prv_add_schedule(DeviceModeSleep, 22, 7);
  prv_set_time(22, 0);
  do_not_disturb_set_manually_enabled(true);
  pbl_test_assert_eq(device_mode_get(), DeviceModeQuiet);
  do_not_disturb_set_manually_enabled(false);
  pbl_test_assert_eq(device_mode_get(), DeviceModeSleep);

  // Not when its period ended in the meantime
  do_not_disturb_set_manually_enabled(true);
  prv_set_time(24 + 7, 0);
  do_not_disturb_set_manually_enabled(false);
  pbl_test_assert_eq(device_mode_get(), DeviceModeNormal);
}

PBL_TEST(device_mode, last_schedule_to_start_wins) {
  prv_set_time(12, 0);
  prv_add_schedule(DeviceModeSleep, 22, 7);
  prv_add_schedule(DeviceModeTheater, 23, 1);
  prv_set_time(22, 30);
  pbl_test_assert_eq(device_mode_get(), DeviceModeSleep);
  prv_set_time(23, 0);
  pbl_test_assert_eq(device_mode_get(), DeviceModeTheater);
  prv_set_time(24 + 1, 0);
  pbl_test_assert_eq(device_mode_get(), DeviceModeSleep);
}

PBL_TEST(device_mode, normal_can_have_a_schedule) {
  prv_set_time(12, 0);
  prv_add_schedule(DeviceModeSleep, 22, 7);
  prv_add_schedule(DeviceModeNormal, 23, 1);
  prv_set_time(22, 0);
  pbl_test_assert_eq(device_mode_get(), DeviceModeSleep);
  prv_set_time(23, 0);
  pbl_test_assert_eq(device_mode_get(), DeviceModeNormal);
  prv_set_time(24 + 1, 0);
  pbl_test_assert_eq(device_mode_get(), DeviceModeSleep);
}

PBL_TEST(device_mode, end_of_normal_keeps_the_choice_of_the_user) {
  prv_set_time(12, 0);
  prv_add_schedule(DeviceModeSleep, 20, 7);
  prv_add_schedule(DeviceModeNormal, 21, 23);
  prv_set_time(21, 0);
  device_mode_set(DeviceModeNormal);
  prv_set_time(23, 0);
  pbl_test_assert_eq(device_mode_get(), DeviceModeNormal);
}

PBL_TEST(device_mode, quiet_comes_back_after_a_schedule) {
  prv_set_time(12, 0);
  prv_add_schedule(DeviceModeTheater, 20, 22);
  s_quiet = true;
  prv_set_time(20, 0);
  pbl_test_assert_eq(device_mode_get(), DeviceModeTheater);
  pbl_test_assert_eq(s_num_quiet_resumed, 0);
  prv_set_time(22, 0);
  pbl_test_assert_eq(s_num_quiet_resumed, 1);

  // Not when the user chose a mode in the meantime
  s_quiet = true;
  prv_set_time(24 + 20, 0);
  device_mode_set(DeviceModeTheater);
  prv_set_time(24 + 22, 0);
  pbl_test_assert_eq(s_num_quiet_resumed, 1);
}

PBL_TEST(device_mode, calendar_event_turns_a_mode_on) {
  prv_set_time(12, 0);
  device_mode_set_calendar_aware(DeviceModeTheater, true);
  device_mode_init();
  pbl_test_assert(device_mode_is_calendar_aware(DeviceModeTheater));
  pbl_test_assert_eq(device_mode_get(), DeviceModeNormal);
  s_event_ongoing = true;
  device_mode_handle_calendar_change();
  pbl_test_assert_eq(device_mode_get(), DeviceModeTheater);

  // Another mode takes the event over
  device_mode_set_calendar_aware(DeviceModeSleep, true);
  pbl_test_assert(!device_mode_is_calendar_aware(DeviceModeTheater));
  pbl_test_assert_eq(device_mode_get(), DeviceModeSleep);
  s_event_ongoing = false;
  device_mode_handle_calendar_change();
  pbl_test_assert_eq(device_mode_get(), DeviceModeNormal);
}

PBL_TEST(device_mode, one_mode_uses_the_calendar) {
  device_mode_set_calendar_aware(DeviceModeSleep, true);
  device_mode_set_calendar_aware(DeviceModeQuiet, true);
  pbl_test_assert(s_smart);
  pbl_test_assert(!device_mode_is_calendar_aware(DeviceModeSleep));
  device_mode_set_calendar_aware(DeviceModeNormal, true);
  pbl_test_assert(!s_smart);
  pbl_test_assert(device_mode_is_calendar_aware(DeviceModeNormal));
  device_mode_set_calendar_aware(DeviceModeNormal, false);
  for (DeviceMode mode = 0; mode < DeviceModeCount; mode++) {
    pbl_test_assert(!device_mode_is_calendar_aware(mode));
  }
}

PBL_TEST(device_mode, deleted_schedule_turns_its_mode_off) {
  prv_set_time(23, 0);
  prv_add_schedule(DeviceModeSleep, 22, 7);
  pbl_test_assert_eq(device_mode_get(), DeviceModeSleep);
  device_mode_delete_schedule_slot(DeviceModeSleep, 0);
  pbl_test_assert_eq(device_mode_get(), DeviceModeNormal);
}

PBL_TEST(device_mode, choosing_a_mode_ends_quiet) {
  s_quiet = true;
  device_mode_set(DeviceModeSleep);
  pbl_test_assert_eq(device_mode_get(), DeviceModeSleep);
}

static uint8_t prv_dark_from(DeviceMode mode) {
  DarkModeSchedule schedule;
  device_mode_get_dark_mode_schedule(mode, &schedule);
  return schedule.from_hour;
}

PBL_TEST(device_mode, dark_hours_are_kept_for_each_mode) {
  pbl_test_assert_eq(prv_dark_from(DeviceModeSleep), 19);

  // Midnight is a valid hour, not a missing one
  device_mode_set_dark_mode_schedule(DeviceModeQuiet, &(DarkModeSchedule){.to_hour = 6});
  device_mode_set_dark_mode_schedule(DeviceModeSleep,
                                     &(DarkModeSchedule){.from_hour = 21, .to_hour = 8});
  device_mode_set_dark_mode_schedule(DeviceModeNormal,
                                     &(DarkModeSchedule){.from_hour = 20, .to_hour = 7});
  device_mode_init();
  pbl_test_assert_eq(s_normal_hours.from_hour, 20);
  pbl_test_assert_eq(prv_dark_from(DeviceModeNormal), 20);
  pbl_test_assert_eq(prv_dark_from(DeviceModeQuiet), 0);
  pbl_test_assert_eq(prv_dark_from(DeviceModeSleep), 21);
  pbl_test_assert_eq(prv_dark_from(DeviceModeTheater), 20);
}

// Sleep detection
///////////////////////////////////////////////////////////

PBL_TEST(device_mode, sleep_follows_the_detection) {
  prv_set_time(23, 0);
  device_mode_handle_sleep(false);
  pbl_test_assert_eq(device_mode_get(), DeviceModeNormal);
  device_mode_handle_sleep(true);
  pbl_test_assert_eq(device_mode_get(), DeviceModeSleep);
  // Only the user goes to bed, not the detection
  pbl_test_assert_eq(s_bedtime, 0);

  // Leaving it by hand lasts until the next sleep
  device_mode_set(DeviceModeNormal);
  device_mode_handle_sleep(true);
  prv_set_time(24, 0);
  pbl_test_assert_eq(device_mode_get(), DeviceModeNormal);
  device_mode_handle_sleep(false);
  device_mode_handle_sleep(true);
  pbl_test_assert_eq(device_mode_get(), DeviceModeSleep);
  device_mode_handle_sleep(false);
  pbl_test_assert_eq(device_mode_get(), DeviceModeNormal);
}

PBL_TEST(device_mode, waking_up_ends_a_manual_sleep_mode) {
  prv_set_time(22, 0);
  device_mode_set(DeviceModeSleep);
  pbl_test_assert_eq(s_bedtime, THURSDAY + 22 * 3600);
  device_mode_handle_sleep(false);
  pbl_test_assert_eq(device_mode_get(), DeviceModeSleep);
  device_mode_handle_sleep(true);
  device_mode_handle_sleep(false);
  pbl_test_assert_eq(device_mode_get(), DeviceModeNormal);

  // Even if falling asleep does not turn it on
  device_mode_set_auto_sleep_enabled(false);
  device_mode_handle_sleep(true);
  pbl_test_assert_eq(device_mode_get(), DeviceModeNormal);
  device_mode_set(DeviceModeSleep);
  device_mode_handle_sleep(false);
  pbl_test_assert_eq(device_mode_get(), DeviceModeNormal);

  // Another mode stays
  device_mode_handle_sleep(true);
  device_mode_set(DeviceModeTheater);
  device_mode_handle_sleep(false);
  pbl_test_assert_eq(device_mode_get(), DeviceModeTheater);
}

PBL_TEST(device_mode, waking_up_can_keep_sleep_mode) {
  device_mode_set_auto_wake_enabled(false);
  device_mode_init();
  pbl_test_assert(!device_mode_is_auto_wake_enabled());
  pbl_test_assert(device_mode_is_auto_sleep_enabled());
  prv_set_time(23, 0);
  device_mode_handle_sleep(true);
  device_mode_handle_sleep(false);
  prv_set_time(24 + 8, 0);
  pbl_test_assert_eq(device_mode_get(), DeviceModeSleep);

  // Turned off during the sleep
  device_mode_set_auto_wake_enabled(true);
  device_mode_set(DeviceModeNormal);
  device_mode_handle_sleep(true);
  device_mode_set_auto_wake_enabled(false);
  device_mode_handle_sleep(false);
  pbl_test_assert_eq(device_mode_get(), DeviceModeSleep);
}

PBL_TEST(device_mode, sleep_detection_and_schedule) {
  prv_set_time(12, 0);
  prv_add_schedule(DeviceModeSleep, 22, 7);
  prv_set_time(22, 0);
  // A schedule does not tell when the user goes to bed
  pbl_test_assert_eq(s_bedtime, 0);

  // Awake for a while at night
  device_mode_handle_sleep(true);
  device_mode_handle_sleep(false);
  pbl_test_assert_eq(device_mode_get(), DeviceModeSleep);

  // Still asleep at the end of the schedule
  device_mode_handle_sleep(true);
  prv_set_time(24 + 7, 0);
  pbl_test_assert_eq(device_mode_get(), DeviceModeSleep);
  device_mode_handle_sleep(false);
  pbl_test_assert_eq(device_mode_get(), DeviceModeNormal);
}

PBL_TEST(device_mode, quiet_comes_back_after_the_sleep) {
  prv_set_time(23, 0);
  s_quiet = true;
  device_mode_handle_sleep(true);
  pbl_test_assert_eq(device_mode_get(), DeviceModeSleep);
  device_mode_handle_sleep(false);
  pbl_test_assert_eq(s_num_quiet_resumed, 1);
}

PBL_TEST(device_mode, low_power_turns_off_motion_touch_and_health) {
  device_mode_set_setting(DeviceModeNormal, ModeSettingWake, true);
  pbl_test_assert(s_looks_for_motion);
  pbl_test_assert(!s_health_paused);

  device_mode_set_low_power(true);
  pbl_test_assert(!device_mode_wakes_on_motion());
  pbl_test_assert(!s_looks_for_motion);
  pbl_test_assert(!s_touch_active);
  pbl_test_assert(s_health_paused);
  // The mode keeps its settings, and the others still apply
  pbl_test_assert(device_mode_get_setting(DeviceModeNormal, ModeSettingWake));
  pbl_test_assert(device_mode_get_setting(DeviceModeNormal, ModeSettingTouch));
  pbl_test_assert(device_mode_get_current_setting(ModeSettingAlarms));

  device_mode_set_low_power(false);
  pbl_test_assert(s_looks_for_motion);
  pbl_test_assert(s_touch_active);
  pbl_test_assert(!s_health_paused);
}

PBL_TEST(device_mode, low_power_goes_with_any_mode_and_stays_after_a_restart) {
  device_mode_set_setting(DeviceModeSleep, ModeSettingWake, true);
  device_mode_set_low_power(true);
  device_mode_set(DeviceModeSleep);
  pbl_test_assert_eq(device_mode_get(), DeviceModeSleep);
  pbl_test_assert(!device_mode_wakes_on_motion());

  s_health_paused = false;
  device_mode_init();
  pbl_test_assert(device_mode_is_low_power());
  pbl_test_assert(!s_touch_active);
  pbl_test_assert(s_health_paused);
}

PBL_TEST(device_mode, low_power_limits_the_light_time) {
  pbl_test_assert_eq(device_mode_limit_light_time_ms(15000), 15000);
  device_mode_set_low_power(true);
  pbl_test_assert_eq(device_mode_limit_light_time_ms(15000), 5000);
  pbl_test_assert_eq(device_mode_limit_light_time_ms(3000), 3000);
  // The mode keeps its own time
  pbl_test_assert_eq(device_mode_get_light_time_ms(DeviceModeNormal), 15000);
}

PBL_TEST(device_mode, low_power_limits_vibration) {
  device_mode_set_setting(DeviceModeNormal, ModeSettingVibration, 100);
  pbl_test_assert_eq(s_vibration, 100);
  device_mode_set_low_power(true);
  pbl_test_assert_eq(s_vibration, 60);
  device_mode_set_setting(DeviceModeNormal, ModeSettingVibration, 40);
  pbl_test_assert_eq(s_vibration, 40);
  device_mode_set_setting(DeviceModeNormal, ModeSettingVibration, 100);
  pbl_test_assert_eq(s_vibration, 60);
  device_mode_set_low_power(false);
  pbl_test_assert_eq(s_vibration, 100);
}

PBL_TEST(device_mode, low_power_tracks_workouts) {
  s_workout = true;
  device_mode_set_low_power(true);
  pbl_test_assert(!s_health_paused);
  s_workout = false;
  device_mode_handle_workout_change();
  pbl_test_assert(s_health_paused);
  s_workout = true;
  device_mode_handle_workout_change();
  pbl_test_assert(!s_health_paused);
}

PBL_TEST(device_mode, an_app_can_keep_touch_in_low_power) {
  device_mode_set_low_power(true);
  device_mode_set_touch_in_low_power(true);
  pbl_test_assert(s_touch_active);
  pbl_test_assert(!s_looks_for_motion);
  // Not if it is off in the mode
  device_mode_set_setting(DeviceModeNormal, ModeSettingTouch, false);
  pbl_test_assert(!s_touch_active);
  device_mode_set_setting(DeviceModeNormal, ModeSettingTouch, true);
  device_mode_set_touch_in_low_power(false);
  pbl_test_assert(!s_touch_active);
}

PBL_TEST(device_mode, watchface_of_each_mode_is_kept) {
  const Uuid watchface = {.byte0 = 7};
  Uuid uuid;
  for (DeviceMode mode = 0; mode < DeviceModeCount; mode++) {
    pbl_test_assert(!device_mode_get_watchface(mode, &uuid));
  }

  device_mode_set_watchface(DeviceModeTheater, &watchface);
  device_mode_init();
  pbl_test_assert(device_mode_get_watchface(DeviceModeTheater, &uuid));
  pbl_test_assert(uuid_equal(&uuid, &watchface));
  pbl_test_assert(!device_mode_get_watchface(DeviceModeSleep, &uuid));

  device_mode_set_watchface(DeviceModeTheater, nullptr);
  device_mode_init();
  pbl_test_assert(!device_mode_get_watchface(DeviceModeTheater, &uuid));
}
