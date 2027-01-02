/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

// Firmware without notifications, e.g. recovery: always in Normal mode

#include <pebble/services/device_mode.h>
#include <pebble/shell/prefs.h>

bool device_mode_is_low_power(void) {
  return false;
}

bool device_mode_allows_auto_light(void) {
  return true;
}

bool device_mode_allows_button_light(void) {
  return false;
}

DeviceMode device_mode_get(void) {
  return DeviceModeNormal;
}

uint8_t device_mode_get_current_setting(ModeSetting setting) {
  return (setting == ModeSettingVolume) ? 100 : true;
}

uint32_t device_mode_get_light_time_ms(DeviceMode mode) {
  return backlight_get_manual_timeout_ms();
}

uint32_t device_mode_get_raise_time_ms([[maybe_unused]] DeviceMode mode) {
  return 60000;
}

uint32_t device_mode_limit_light_time_ms(uint32_t time_ms) {
  return time_ms;
}

uint8_t device_mode_limit_vibration(uint8_t percent) {
  return percent;
}

ModeCurve device_mode_get_curve(DeviceMode mode, const LightCurve **custom) {
  *custom = nullptr;
#if defined(CONFIG_DYNAMIC_BACKLIGHT) && defined(CONFIG_SHELL_PREFS)
  return (ModeCurve)backlight_get_dynamic_mode();
#else
  return ModeCurveOff;
#endif
}

ModeBrightness device_mode_get_brightness(void) {
  return ModeBrightnessAuto;
}

bool device_mode_wakes_on_motion(void) {
  return backlight_is_motion_enabled();
}

void device_mode_handle_clock_change(void) {
}

void device_mode_handle_sleep([[maybe_unused]] bool asleep) {
}

void device_mode_set_touch_in_low_power(bool on) {
}
