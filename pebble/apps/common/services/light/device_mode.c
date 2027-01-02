/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "device_mode_private.h"

#include <string.h>

#include <pbl/kernel/work.h>
#include <pbl/util/math.h>

#include <pebble/services/accel_manager.h>
#include <pebble/services/activity/activity.h>
#include <pebble/services/activity/workout_service.h>
#include <pebble/services/device_mode.h>
#include <pebble/services/light.h>
#include <pebble/services/notifications/alerts_preferences_private.h>
#include <pebble/services/notifications/do_not_disturb.h>
#include <pebble/services/persist.h>
#include <pebble/services/speaker/speaker_service.h>
#include <pebble/services/time.h>
#include <pebble/services/vibe_pattern.h>
#include <pebble/shell/prefs.h>

PBL_WIRE_CHANNEL_DEFINE(device_mode_chan);

//! Persist store for watch-local settings, not synced with the phone
static const Uuid s_mode_store_uuid = {
  0x8d, 0x2b, 0x4e, 0x19, 0x7a, 0x3c, 0x4f, 0x60, 0xb1, 0x52, 0x0e, 0x9d, 0x6c, 0x37, 0x21, 0xf4,
};

//! Not changed by the user yet
#define SETTING_DEFAULT UINT8_MAX
//! The settings from this one are stored on their own, to keep the older ones
#define FIRST_MORE_SETTING ModeSettingNotifications
#define FIRST_LAST_SETTING ModeSettingAutoDismiss
static uint8_t s_settings[DeviceModeCount][FIRST_MORE_SETTING];
static uint8_t s_more_settings[DeviceModeCount][FIRST_LAST_SETTING - FIRST_MORE_SETTING];
static uint8_t s_last_settings[DeviceModeCount][ModeSettingCount - FIRST_LAST_SETTING];
//! Default of Theater and Sleep, and the longest in low power
#define SHORT_LIGHT_TIME_MS 5000U
//! Medium in the settings
#define LOW_POWER_VIBRATION 60
//! In seconds, 0 for the default
static uint8_t s_light_times[DeviceModeCount];
#define DEFAULT_RAISE_TIME_S 45U
//! In seconds, 0 for the default
static uint8_t s_raise_times[DeviceModeCount];
//! Each a DarkMode, or SETTING_DEFAULT. Normal is in the shell prefs.
static uint8_t s_dark_modes[DeviceModeCount];

static struct {
  uint8_t choices[DeviceModeCount]; //!< for Normal, ModeCurveCustom or ModeCurveSame
  uint8_t replaced; //!< setting that Custom replaces in Normal, until the phone changes it
} s_curves;
static LightCurve s_custom_curves[DeviceModeCount];
//! from_hour is SETTING_DEFAULT if not set. Normal is in the shell prefs.
static DarkModeSchedule s_dark_hours[DeviceModeCount];
//! Invalid if the mode follows Normal. Normal is in the shell prefs.
static Uuid s_watchfaces[DeviceModeCount];
static bool s_ready;
static bool s_low_power;
//! The app keeps touch on in low power
static bool s_low_power_touch;

// Quiet is never stored: it comes from Quiet Time. Stored modes are Normal, Theater or Sleep.
static DeviceMode s_stored = DeviceModeNormal;

#define NO_MODE DeviceModeCount
//! The mode that its schedule turned on, until the user picks one. It waits while Quiet is on.
static DeviceMode s_scheduled = NO_MODE;
//! Quiet was on when that schedule started
static bool s_quiet_interrupted;

bool device_mode_store_get(uint32_t key, void *value, size_t size) {
  return persist_service_get(&s_mode_store_uuid, key, value, size) == 0;
}

void device_mode_store_set(uint32_t key, const void *value, size_t size) {
  persist_service_set(&s_mode_store_uuid, key, value, size);
}

static void prv_store(DeviceMode mode) {
  s_stored = mode;
  uint8_t value = (uint8_t)mode;
  device_mode_store_set(DEVICE_MODE_KEY, &value, sizeof(value));
}

static void prv_load_curves(void) {
  if (!device_mode_store_get(CURVES_KEY, &s_curves, sizeof(s_curves))) {
    memset(&s_curves, ModeCurveSame, sizeof(s_curves));
  }
  for (DeviceMode mode = 0; mode < DeviceModeCount; mode++) {
    LightCurve *curve = &s_custom_curves[mode];
    if (!device_mode_store_get(CUSTOM_CURVE_KEY + mode, curve, sizeof(*curve)) ||
        curve->count > LIGHT_CURVE_MAX_POINTS) {
      *curve = (LightCurve){0};
    }
  }
}

void device_mode_init(void) {
  // Kept open for the life of the firmware
  persist_service_client_open(&s_mode_store_uuid);
  if (!device_mode_store_get(MODE_SETTINGS_KEY, s_settings, sizeof(s_settings))) {
    memset(s_settings, SETTING_DEFAULT, sizeof(s_settings));
  }
  if (!device_mode_store_get(MORE_SETTINGS_KEY, s_more_settings, sizeof(s_more_settings))) {
    memset(s_more_settings, SETTING_DEFAULT, sizeof(s_more_settings));
  }
  if (!device_mode_store_get(LAST_SETTINGS_KEY, s_last_settings, sizeof(s_last_settings))) {
    memset(s_last_settings, SETTING_DEFAULT, sizeof(s_last_settings));
  }
  if (!device_mode_store_get(LIGHT_TIMES_KEY, s_light_times, sizeof(s_light_times))) {
    memset(s_light_times, 0, sizeof(s_light_times));
  }
  if (!device_mode_store_get(RAISE_TIMES_KEY, s_raise_times, sizeof(s_raise_times))) {
    memset(s_raise_times, 0, sizeof(s_raise_times));
  }
  if (!device_mode_store_get(DARK_MODES_KEY, s_dark_modes, sizeof(s_dark_modes))) {
    memset(s_dark_modes, SETTING_DEFAULT, sizeof(s_dark_modes));
  }
  prv_load_curves();
  if (!device_mode_store_get(DARK_HOURS_KEY, s_dark_hours, sizeof(s_dark_hours))) {
    memset(s_dark_hours, SETTING_DEFAULT, sizeof(s_dark_hours));
  }
  if (!device_mode_store_get(WATCHFACES_KEY, s_watchfaces, sizeof(s_watchfaces))) {
    memset(s_watchfaces, 0xff, sizeof(s_watchfaces));
  }
  if (!device_mode_store_get(LOW_POWER_KEY, &s_low_power, sizeof(s_low_power))) {
    s_low_power = false;
  }
  // No workout goes on at boot
  activity_set_paused(s_low_power);
  s_ready = true;
  prv_store(DeviceModeNormal);
  if (do_not_disturb_is_manually_enabled()) {
    do_not_disturb_set_manually_enabled(false);
  }
  s_scheduled = NO_MODE;
  s_quiet_interrupted = false;
  device_mode_schedule_init();
  device_mode_changed();
}

DeviceMode device_mode_get(void) {
  if (do_not_disturb_is_active()) {
    return DeviceModeQuiet;
  }
  return s_stored;
}

static void prv_set_mode(DeviceMode mode) {
  s_scheduled = NO_MODE;
  s_quiet_interrupted = false;
  if (mode == DeviceModeQuiet) {
    prv_store(DeviceModeNormal);
    do_not_disturb_set_manually_enabled(true);
    device_mode_changed();
    return;
  }
  prv_store(mode);
  if (do_not_disturb_is_active()) {
    // Also until the end of a schedule or calendar event of Quiet Time
    do_not_disturb_set_manually_enabled(false);
  }
  device_mode_changed();
}

void device_mode_set(DeviceMode mode) {
#ifdef CONFIG_SERVICE_ACTIVITY
  // Only a choice of the user tells when they go to bed
  const bool was_sleep = device_mode_get() == DeviceModeSleep;
  if (was_sleep != (mode == DeviceModeSleep)) {
    activity_set_bedtime(was_sleep ? 0 : pbl_realtime());
  }
#endif
  prv_set_mode(mode);
}

void device_mode_handle_quiet_time_started(void) {
  if (s_stored != DeviceModeNormal) {
    prv_store(DeviceModeNormal);
  }
}

void device_mode_handle_quiet_time_ended(void) {
  if (s_scheduled != NO_MODE) {
    prv_store(s_scheduled);
  }
}

void device_mode_start_scheduled(DeviceMode mode, bool at_boot) {
  const bool quiet = do_not_disturb_is_active();
  if (!at_boot || !quiet) {
    const bool interrupted = quiet || s_quiet_interrupted;
    prv_set_mode(mode);
    s_quiet_interrupted = interrupted;
  }
  s_scheduled = mode;
}

bool device_mode_end_scheduled(DeviceMode mode) {
  // Normal is also what is left when the user turns another mode off
  const bool was_on = s_scheduled == mode || (s_stored == mode && mode != DeviceModeNormal);
  if (s_scheduled == mode) {
    s_scheduled = NO_MODE;
  }
  if (s_stored == mode) {
    prv_store(DeviceModeNormal);
    device_mode_changed();
  }
  return was_on;
}

void device_mode_resume_quiet(void) {
  if (s_quiet_interrupted) {
    s_quiet_interrupted = false;
    do_not_disturb_resume();
  }
}

bool device_mode_is_low_power(void) {
  return s_low_power;
}

//! On the system work queue, as Health saves its data when it stops
static void prv_update_health([[maybe_unused]] void *data) {
  activity_set_paused(s_low_power && !workout_service_is_workout_ongoing());
}

void device_mode_set_low_power(bool on) {
  if (on == s_low_power) {
    return;
  }
  s_low_power = on;
  device_mode_store_set(LOW_POWER_KEY, &s_low_power, sizeof(s_low_power));
  pbl_sys_work_call(prv_update_health, nullptr);
  device_mode_changed();
}

void device_mode_set_touch_in_low_power(bool on) {
  if (on != s_low_power_touch) {
    s_low_power_touch = on;
    device_mode_changed();
  }
}

void device_mode_handle_workout_change(void) {
  if (s_low_power) {
    pbl_sys_work_call(prv_update_health, nullptr);
  }
}

bool device_mode_is_off_in_low_power(ModeSetting setting) {
  return setting == ModeSettingWake || setting == ModeSettingTouch;
}

bool device_mode_allows_auto_light(void) {
  return device_mode_get_current_setting(ModeSettingAppLight);
}

bool device_mode_allows_button_light(void) {
  return device_mode_get() == DeviceModeTheater;
}

static uint8_t *prv_get_stored(DeviceMode mode, ModeSetting setting) {
  if (setting >= FIRST_LAST_SETTING) {
    return &s_last_settings[mode][setting - FIRST_LAST_SETTING];
  }
  return (setting < FIRST_MORE_SETTING) ? &s_settings[mode][setting]
                                        : &s_more_settings[mode][setting - FIRST_MORE_SETTING];
}

static uint8_t prv_get_default(DeviceMode mode, ModeSetting setting) {
  const bool dark = (mode == DeviceModeTheater || mode == DeviceModeSleep);
  switch (setting) {
    case ModeSettingBrightness:
      switch (mode) {
        case DeviceModeQuiet:
          return device_mode_get_setting(DeviceModeNormal, setting);
        case DeviceModeTheater:
        case DeviceModeSleep:
          return ModeBrightnessMin;
        default:
          return ModeBrightnessAuto;
      }
    case ModeSettingWake:
    case ModeSettingCallSound:
    case ModeSettingNotificationSound:
    case ModeSettingBatterySound:
      return false;
    case ModeSettingVibration:
    case ModeSettingTouch:
    case ModeSettingVolume:
      return device_mode_get_setting(DeviceModeNormal, setting);
    case ModeSettingCalls:
    case ModeSettingNotifications:
      return mode != DeviceModeSleep;
    case ModeSettingNotificationLight:
    case ModeSettingAppLight:
    case ModeSettingBatteryLight:
    case ModeSettingAppSound:
      return !dark;
    case ModeSettingCallLight:
      return !dark && device_mode_get_setting(mode, ModeSettingCalls);
    case ModeSettingAlarmLight:
      return mode != DeviceModeTheater;
    case ModeSettingAppVibration:
      return mode != DeviceModeSleep;
    case ModeSettingBatteryVibration:
      return mode == DeviceModeNormal || mode == DeviceModeTheater;
    case ModeSettingAlarmSound:
      // It was a single setting with the vibration
      return mode != DeviceModeTheater && device_mode_get_setting(mode, ModeSettingAlarms);
    default:
      return true;
  }
}

//! @return True if the setting is a preference of the shell
static bool prv_get_normal_pref(ModeSetting setting, uint8_t *value) {
  switch (setting) {
    case ModeSettingWake:
      *value = backlight_is_motion_enabled();
      return true;
    case ModeSettingVibration:
      *value = shell_prefs_get_vibe_level();
      return true;
    case ModeSettingNotificationLight:
      *value = alerts_preferences_get_notification_backlight();
      return true;
    case ModeSettingTouch:
      *value = touch_is_globally_enabled();
      return true;
    case ModeSettingVolume:
      *value = alerts_preferences_get_speaker_muted() ? 0 : alerts_preferences_get_speaker_volume();
      return true;
    default:
      return false;
  }
}

static bool prv_set_normal_pref(ModeSetting setting, uint8_t value) {
  switch (setting) {
    case ModeSettingWake:
      backlight_set_motion_enabled(value);
      return true;
    case ModeSettingVibration:
      shell_prefs_set_vibe_level(value);
      return true;
    case ModeSettingNotificationLight:
      alerts_preferences_set_notification_backlight(value);
      return true;
    case ModeSettingTouch:
      touch_set_globally_enabled(value);
      return true;
    case ModeSettingVolume:
      if (value > 0) {
        alerts_preferences_set_speaker_volume(value);
      }
      alerts_preferences_set_speaker_muted(value == 0);
      return true;
    default:
      return false;
  }
}

//! @return True if the setting is a preference of Quiet Time
static bool prv_get_quiet_pref(ModeSetting setting, uint8_t *value) {
  switch (setting) {
    case ModeSettingWake:
      *value = alerts_preferences_dnd_get_motion_backlight();
      return true;
    case ModeSettingCalls:
      *value = (alerts_preferences_dnd_get_mask() & AlertMaskPhoneCalls) != 0;
      return true;
    case ModeSettingNotifications:
      *value = (alerts_preferences_dnd_get_mask() & NotificationMobile) != 0;
      return true;
    case ModeSettingShowNotifications:
      *value = alerts_preferences_dnd_get_show_notifications() != DndNotificationModeHide;
      return true;
    case ModeSettingNotificationLight:
      *value = alerts_preferences_dnd_get_notification_backlight();
      return true;
    case ModeSettingTouchLight:
      *value = alerts_preferences_dnd_get_touch_backlight();
      return true;
    case ModeSettingAutoDismiss:
      *value = alerts_preferences_dnd_get_auto_dismiss();
      return true;
    case ModeSettingAppSound:
      *value = !alerts_preferences_dnd_get_mute_speaker();
      return true;
    default:
      return false;
  }
}

static void prv_set_quiet_mask(AlertMask types, bool allowed) {
  const AlertMask mask = alerts_preferences_dnd_get_mask();
  alerts_preferences_dnd_set_mask((AlertMask)(allowed ? (mask | types) : (mask & ~types)));
}

static bool prv_set_quiet_pref(ModeSetting setting, uint8_t value) {
  switch (setting) {
    case ModeSettingWake:
      alerts_preferences_dnd_set_motion_backlight(value);
      return true;
    case ModeSettingCalls:
      prv_set_quiet_mask(AlertMaskPhoneCalls, value);
      return true;
    case ModeSettingNotifications:
      prv_set_quiet_mask((AlertMask)(AlertMaskAllOn & ~AlertMaskPhoneCalls), value);
      return true;
    case ModeSettingShowNotifications:
      alerts_preferences_dnd_set_show_notifications(value ? DndNotificationModeShow
                                                          : DndNotificationModeHide);
      return true;
    case ModeSettingNotificationLight:
      alerts_preferences_dnd_set_notification_backlight(value);
      return true;
    case ModeSettingTouchLight:
      alerts_preferences_dnd_set_touch_backlight(value);
      return true;
    case ModeSettingAutoDismiss:
      alerts_preferences_dnd_set_auto_dismiss(value);
      return true;
    case ModeSettingAppSound:
      alerts_preferences_dnd_set_mute_speaker(!value);
      return true;
    default:
      return false;
  }
}

uint8_t device_mode_get_setting(DeviceMode mode, ModeSetting setting) {
  uint8_t value;
  if ((mode == DeviceModeNormal && prv_get_normal_pref(setting, &value)) ||
      (mode == DeviceModeQuiet && prv_get_quiet_pref(setting, &value))) {
    return value;
  }
  value = s_ready ? *prv_get_stored(mode, setting) : SETTING_DEFAULT;
  return (value == SETTING_DEFAULT) ? prv_get_default(mode, setting) : value;
}

uint8_t device_mode_get_current_setting(ModeSetting setting) {
  if (s_low_power && device_mode_is_off_in_low_power(setting) &&
      !(setting == ModeSettingTouch && s_low_power_touch)) {
    return false;
  }
  return device_mode_get_setting(device_mode_get(), setting);
}

void device_mode_set_setting(DeviceMode mode, ModeSetting setting, uint8_t value) {
  const bool is_pref = (mode == DeviceModeNormal && prv_set_normal_pref(setting, value)) ||
                       (mode == DeviceModeQuiet && prv_set_quiet_pref(setting, value));
  if (!is_pref) {
    *prv_get_stored(mode, setting) = value;
    if (setting >= FIRST_LAST_SETTING) {
      device_mode_store_set(LAST_SETTINGS_KEY, s_last_settings, sizeof(s_last_settings));
    } else if (setting < FIRST_MORE_SETTING) {
      device_mode_store_set(MODE_SETTINGS_KEY, s_settings, sizeof(s_settings));
    } else {
      device_mode_store_set(MORE_SETTINGS_KEY, s_more_settings, sizeof(s_more_settings));
    }
  }
  device_mode_changed();
}

uint32_t device_mode_get_light_time_ms(DeviceMode mode) {
  if (mode != DeviceModeNormal && s_light_times[mode] != 0) {
    return s_light_times[mode] * 1000U;
  }
  if (mode == DeviceModeTheater || mode == DeviceModeSleep) {
    return SHORT_LIGHT_TIME_MS;
  }
  // Normal shares it with the Settings app
  return backlight_get_manual_timeout_ms();
}

void device_mode_set_light_time_ms(DeviceMode mode, uint32_t time_ms) {
  if (mode == DeviceModeNormal) {
    backlight_set_manual_timeout_ms(time_ms);
    return;
  }
  s_light_times[mode] = (uint8_t)(time_ms / 1000U);
  device_mode_store_set(LIGHT_TIMES_KEY, s_light_times, sizeof(s_light_times));
}

uint32_t device_mode_get_raise_time_ms(DeviceMode mode) {
  uint8_t time_s = s_raise_times[mode];
  if (time_s == 0) {
    time_s = s_raise_times[DeviceModeNormal];
  }
  return (time_s ? time_s : DEFAULT_RAISE_TIME_S) * 1000U;
}

void device_mode_set_raise_time_ms(DeviceMode mode, uint32_t time_ms) {
  s_raise_times[mode] = (uint8_t)(time_ms / 1000U);
  device_mode_store_set(RAISE_TIMES_KEY, s_raise_times, sizeof(s_raise_times));
  light_update_wake_gesture();
}

uint32_t device_mode_limit_light_time_ms(uint32_t time_ms) {
  return s_low_power ? PBL_MIN(time_ms, SHORT_LIGHT_TIME_MS) : time_ms;
}

uint8_t device_mode_limit_vibration(uint8_t percent) {
  return s_low_power ? PBL_MIN(percent, LOW_POWER_VIBRATION) : percent;
}

DarkMode device_mode_get_dark_mode(DeviceMode mode) {
  if (mode != DeviceModeNormal && s_dark_modes[mode] < DarkModeCount) {
    return (DarkMode)s_dark_modes[mode];
  }
  if (mode == DeviceModeTheater || mode == DeviceModeSleep) {
    return DarkModeOn;
  }
  // Normal shares it with the phone
  return shell_prefs_get_dark_mode();
}

void device_mode_set_dark_mode(DeviceMode mode, DarkMode dark_mode) {
  if (mode == DeviceModeNormal) {
    shell_prefs_set_dark_mode(dark_mode);
    return;
  }
  s_dark_modes[mode] = (uint8_t)dark_mode;
  device_mode_store_set(DARK_MODES_KEY, s_dark_modes, sizeof(s_dark_modes));
  device_mode_changed();
}

static ModeCurve prv_get_shared_curve(void) {
#ifdef CONFIG_DYNAMIC_BACKLIGHT
  static_assert((int)ModeCurveOff == (int)BacklightDynamicMode_Off, "");
  static_assert((int)ModeCurveBright == (int)BacklightDynamicMode_Bright, "");
  static_assert((int)ModeCurveStandard == (int)BacklightDynamicMode_Standard, "");
  static_assert((int)ModeCurveDim == (int)BacklightDynamicMode_Dim, "");
  return (ModeCurve)backlight_get_dynamic_mode();
#else
  return ModeCurveOff;
#endif
}

ModeCurve device_mode_get_curve_choice(DeviceMode mode) {
  const ModeCurve choice = s_ready ? s_curves.choices[mode] : ModeCurveSame;
  if (mode != DeviceModeNormal) {
    return choice;
  }
  const ModeCurve shared = prv_get_shared_curve();
  return (choice == ModeCurveCustom && s_curves.replaced == shared) ? ModeCurveCustom : shared;
}

void device_mode_set_curve_choice(DeviceMode mode, ModeCurve curve) {
  if (mode == DeviceModeNormal && curve != ModeCurveCustom) {
#ifdef CONFIG_DYNAMIC_BACKLIGHT
    backlight_set_dynamic_mode((BacklightDynamicMode)curve);
#endif
    curve = ModeCurveSame;
  }
  s_curves.choices[mode] = curve;
  if (mode == DeviceModeNormal) {
    s_curves.replaced = prv_get_shared_curve();
  }
  device_mode_store_set(CURVES_KEY, &s_curves, sizeof(s_curves));
}

const LightCurve *device_mode_get_custom_curve(DeviceMode mode) {
  return &s_custom_curves[mode];
}

void device_mode_set_custom_curve(DeviceMode mode, const LightCurve *curve) {
  s_custom_curves[mode] = *curve;
  device_mode_store_set(CUSTOM_CURVE_KEY + mode, curve, sizeof(*curve));
}

ModeCurve device_mode_get_curve(DeviceMode mode, const LightCurve **custom) {
  if (device_mode_get_curve_choice(mode) == ModeCurveSame) {
    mode = DeviceModeNormal;
  }
  *custom = &s_custom_curves[mode];
  return device_mode_get_curve_choice(mode);
}

void device_mode_get_dark_mode_schedule(DeviceMode mode, DarkModeSchedule *schedule_out) {
  if (mode != DeviceModeNormal && s_dark_hours[mode].from_hour != SETTING_DEFAULT) {
    *schedule_out = s_dark_hours[mode];
    return;
  }
  // Normal shares it with the phone
  shell_prefs_get_dark_mode_schedule(schedule_out);
}

void device_mode_set_dark_mode_schedule(DeviceMode mode, const DarkModeSchedule *schedule) {
  if (mode == DeviceModeNormal) {
    shell_prefs_set_dark_mode_schedule(schedule);
    return;
  }
  s_dark_hours[mode] = *schedule;
  device_mode_store_set(DARK_HOURS_KEY, s_dark_hours, sizeof(s_dark_hours));
  device_mode_changed();
}

bool device_mode_get_watchface(DeviceMode mode, Uuid *uuid) {
  if (!s_ready || mode == DeviceModeNormal || uuid_is_invalid(&s_watchfaces[mode])) {
    return false;
  }
  *uuid = s_watchfaces[mode];
  return true;
}

void device_mode_set_watchface(DeviceMode mode, const Uuid *uuid) {
  s_watchfaces[mode] = uuid ? *uuid : UUID_INVALID;
  device_mode_store_set(WATCHFACES_KEY, s_watchfaces, sizeof(s_watchfaces));
}

ModeBrightness device_mode_get_brightness(void) {
  if (!s_ready) {
    return ModeBrightnessAuto;
  }
  return (ModeBrightness)device_mode_get_setting(device_mode_get(), ModeSettingBrightness);
}

bool device_mode_wakes_on_motion(void) {
  return s_ready && device_mode_get_current_setting(ModeSettingWake);
}

void device_mode_changed(void) {
  if (!s_ready) {
    return;
  }
  // The accelerometer only looks for movements when they light the display
  accel_manager_set_motion_backlight_enabled(device_mode_wakes_on_motion());
  light_update_wake_gesture();
  vibe_pattern_set_level(device_mode_limit_vibration(
      device_mode_get_setting(device_mode_get(), ModeSettingVibration)));
#ifdef CONFIG_TOUCH
  touch_set_active(device_mode_get_current_setting(ModeSettingTouch));
#endif
#ifdef CONFIG_SPEAKER
  speaker_service_handle_audio_prefs_changed();
#endif
  pbl_wire_publish(&device_mode_chan, nullptr);
}
