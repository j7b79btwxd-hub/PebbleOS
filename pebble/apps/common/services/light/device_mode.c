/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <string.h>

#include <pebble/services/accel_manager.h>
#include <pebble/services/device_mode.h>
#include <pebble/services/light.h>
#include <pebble/services/notifications/alerts_preferences_private.h>
#include <pebble/services/notifications/do_not_disturb.h>
#include <pebble/services/persist.h>
#include <pebble/services/vibe_pattern.h>
#include <pebble/shell/prefs.h>

PBL_WIRE_CHANNEL_DEFINE(device_mode_chan);

//! Persist store for watch-local settings, not synced with the phone
static const Uuid s_mode_store_uuid = {
  0x8d, 0x2b, 0x4e, 0x19, 0x7a, 0x3c, 0x4f, 0x60, 0xb1, 0x52, 0x0e, 0x9d, 0x6c, 0x37, 0x21, 0xf4,
};
#define DEVICE_MODE_KEY   1
#define MODE_SETTINGS_KEY 2
#define LIGHT_TIMES_KEY   3
#define DARK_MODES_KEY    4
#define CURVES_KEY        6
//! One for each mode, from this one
#define CUSTOM_CURVE_KEY 10

//! Not changed by the user yet
#define SETTING_DEFAULT UINT8_MAX
static uint8_t s_settings[DeviceModeCount][ModeSettingCount];
//! Default of Theater and Sleep
#define SHORT_LIGHT_TIME_MS 5000U
//! In seconds, 0 for the default
static uint8_t s_light_times[DeviceModeCount];
//! Each a DarkMode, or SETTING_DEFAULT. Normal is in the shell prefs.
static uint8_t s_dark_modes[DeviceModeCount];

static struct {
  uint8_t choices[DeviceModeCount]; //!< for Normal, ModeCurveCustom or ModeCurveSame
  uint8_t replaced; //!< setting that Custom replaces in Normal, until the phone changes it
} s_curves;
static LightCurve s_custom_curves[DeviceModeCount];
static bool s_ready;

// Quiet is never stored: it comes from Quiet Time. Stored modes are Normal, Theater or Sleep.
static DeviceMode s_stored = DeviceModeNormal;

static void prv_store(DeviceMode mode) {
  s_stored = mode;
  uint8_t value = (uint8_t)mode;
  persist_service_set(&s_mode_store_uuid, DEVICE_MODE_KEY, &value, sizeof(value));
}

static void prv_load_curves(void) {
  if (persist_service_get(&s_mode_store_uuid, CURVES_KEY, &s_curves, sizeof(s_curves)) != 0) {
    memset(&s_curves, ModeCurveSame, sizeof(s_curves));
  }
  for (DeviceMode mode = 0; mode < DeviceModeCount; mode++) {
    LightCurve *curve = &s_custom_curves[mode];
    if (persist_service_get(&s_mode_store_uuid, CUSTOM_CURVE_KEY + mode, curve, sizeof(*curve)) !=
            0 ||
        curve->count > LIGHT_CURVE_MAX_POINTS) {
      *curve = (LightCurve){0};
    }
  }
}

void device_mode_init(void) {
  // Kept open for the life of the firmware
  persist_service_client_open(&s_mode_store_uuid);
  if (persist_service_get(&s_mode_store_uuid, MODE_SETTINGS_KEY, s_settings, sizeof(s_settings)) !=
      0) {
    memset(s_settings, SETTING_DEFAULT, sizeof(s_settings));
  }
  if (persist_service_get(&s_mode_store_uuid, LIGHT_TIMES_KEY, s_light_times,
                          sizeof(s_light_times)) != 0) {
    memset(s_light_times, 0, sizeof(s_light_times));
  }
  if (persist_service_get(&s_mode_store_uuid, DARK_MODES_KEY, s_dark_modes, sizeof(s_dark_modes)) !=
      0) {
    memset(s_dark_modes, SETTING_DEFAULT, sizeof(s_dark_modes));
  }
  prv_load_curves();
  s_ready = true;
  prv_store(DeviceModeNormal);
  if (do_not_disturb_is_manually_enabled()) {
    do_not_disturb_set_manually_enabled(false);
  }
  device_mode_changed();
}

DeviceMode device_mode_get(void) {
  if (do_not_disturb_is_active()) {
    return DeviceModeQuiet;
  }
  return s_stored;
}

void device_mode_set(DeviceMode mode) {
  if (mode == DeviceModeQuiet) {
    prv_store(DeviceModeNormal);
    do_not_disturb_set_manually_enabled(true);
    device_mode_changed();
    return;
  }
  prv_store(mode);
  if (do_not_disturb_is_manually_enabled()) {
    do_not_disturb_set_manually_enabled(false);
  }
  device_mode_changed();
}

void device_mode_handle_quiet_time_started(void) {
  if (s_stored != DeviceModeNormal) {
    prv_store(DeviceModeNormal);
  }
}

bool device_mode_allows_sound(bool critical) {
  switch (device_mode_get()) {
    case DeviceModeTheater:
      return false;
    case DeviceModeSleep:
      return critical;
    default:
      // Normal and Quiet: Quiet Time rules still apply in the speaker service
      return true;
  }
}

bool device_mode_allows_auto_light(void) {
  const DeviceMode mode = device_mode_get();
  return mode == DeviceModeNormal || mode == DeviceModeQuiet;
}

bool device_mode_allows_button_light(void) {
  return device_mode_get() == DeviceModeTheater;
}

bool device_mode_allows_alert_vibration(void) {
  return device_mode_get() != DeviceModeSleep;
}

static uint8_t prv_get_default(DeviceMode mode, ModeSetting setting) {
  switch (setting) {
    case ModeSettingBrightness:
      switch (mode) {
        case DeviceModeQuiet:
          return device_mode_get_setting(DeviceModeNormal, setting);
        case DeviceModeTheater:
          return ModeBrightnessOff;
        case DeviceModeSleep:
          return ModeBrightnessMin;
        default:
          return ModeBrightnessAuto;
      }
    case ModeSettingWake:
      return mode == DeviceModeQuiet && backlight_is_motion_enabled() &&
             alerts_preferences_dnd_get_motion_backlight();
    case ModeSettingVibration:
      return shell_prefs_get_vibe_level();
    case ModeSettingCalls:
      if (mode == DeviceModeQuiet) {
        return (alerts_preferences_dnd_get_mask() & AlertMaskPhoneCalls) != 0;
      }
      return mode != DeviceModeSleep;
    default:
      return true;
  }
}

uint8_t device_mode_get_setting(DeviceMode mode, ModeSetting setting) {
  // Normal shares these with the Settings app
  if (mode == DeviceModeNormal && setting == ModeSettingWake) {
    return backlight_is_motion_enabled();
  }
  if (mode == DeviceModeNormal && setting == ModeSettingVibration) {
    return shell_prefs_get_vibe_level();
  }
  const uint8_t value = s_settings[mode][setting];
  return (value == SETTING_DEFAULT) ? prv_get_default(mode, setting) : value;
}

void device_mode_set_setting(DeviceMode mode, ModeSetting setting, uint8_t value) {
  if (mode == DeviceModeNormal && setting == ModeSettingWake) {
    backlight_set_motion_enabled(value);
  } else if (mode == DeviceModeNormal && setting == ModeSettingVibration) {
    shell_prefs_set_vibe_level(value);
  } else {
    s_settings[mode][setting] = value;
    persist_service_set(&s_mode_store_uuid, MODE_SETTINGS_KEY, s_settings, sizeof(s_settings));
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
  persist_service_set(&s_mode_store_uuid, LIGHT_TIMES_KEY, s_light_times, sizeof(s_light_times));
}

DarkMode device_mode_get_dark_mode(DeviceMode mode) {
  if (mode != DeviceModeNormal && s_dark_modes[mode] < DarkModeCount) {
    return (DarkMode)s_dark_modes[mode];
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
  persist_service_set(&s_mode_store_uuid, DARK_MODES_KEY, s_dark_modes, sizeof(s_dark_modes));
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
  persist_service_set(&s_mode_store_uuid, CURVES_KEY, &s_curves, sizeof(s_curves));
}

const LightCurve *device_mode_get_custom_curve(DeviceMode mode) {
  return &s_custom_curves[mode];
}

void device_mode_set_custom_curve(DeviceMode mode, const LightCurve *curve) {
  s_custom_curves[mode] = *curve;
  persist_service_set(&s_mode_store_uuid, CUSTOM_CURVE_KEY + mode, curve, sizeof(*curve));
}

ModeCurve device_mode_get_curve(DeviceMode mode, const LightCurve **custom) {
  if (device_mode_get_curve_choice(mode) == ModeCurveSame) {
    mode = DeviceModeNormal;
  }
  *custom = &s_custom_curves[mode];
  return device_mode_get_curve_choice(mode);
}

ModeBrightness device_mode_get_brightness(void) {
  if (!s_ready) {
    return ModeBrightnessAuto;
  }
  return (ModeBrightness)device_mode_get_setting(device_mode_get(), ModeSettingBrightness);
}

bool device_mode_wakes_on_motion(void) {
  return s_ready && device_mode_get_setting(device_mode_get(), ModeSettingWake);
}

bool device_mode_vibrates_for_calls(bool by_default) {
  const DeviceMode mode = device_mode_get();
  if (s_settings[mode][ModeSettingCalls] == SETTING_DEFAULT) {
    return by_default && mode != DeviceModeSleep;
  }
  return s_settings[mode][ModeSettingCalls];
}

void device_mode_changed(void) {
  if (!s_ready) {
    return;
  }
  // The accelerometer only looks for movements when they light the display
  accel_manager_set_motion_backlight_enabled(device_mode_wakes_on_motion());
  light_update_wake_gesture();
  vibe_pattern_set_level(device_mode_get_setting(device_mode_get(), ModeSettingVibration));
  pbl_wire_publish(&device_mode_chan, nullptr);
}
