/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <errno.h>
#include <string.h>

#include <pbl_test.h>
#include <pebble/services/accel_manager.h>
#include <pebble/services/device_mode.h>
#include <pebble/services/light.h>
#include <pebble/services/notifications/alerts_preferences_private.h>
#include <pebble/services/notifications/do_not_disturb.h>
#include <pebble/services/persist.h>
#include <pebble/services/vibe_pattern.h>
#include <pebble/shell/prefs.h>

#define MAX_KEYS 16

static struct {
  size_t len;
  uint8_t data[64];
} s_store[MAX_KEYS];
static uint32_t s_normal_time_ms;
static DarkMode s_normal_dark_mode;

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

bool backlight_is_motion_enabled(void) {
  return true;
}

void backlight_set_motion_enabled(bool enabled) {
}

uint8_t shell_prefs_get_vibe_level(void) {
  return 100;
}

void shell_prefs_set_vibe_level(uint8_t level) {
}

bool do_not_disturb_is_active(void) {
  return false;
}

bool do_not_disturb_is_manually_enabled(void) {
  return false;
}

void do_not_disturb_set_manually_enabled(bool enable) {
}

bool alerts_preferences_dnd_get_motion_backlight(void) {
  return true;
}

AlertMask alerts_preferences_dnd_get_mask(void) {
  return AlertMaskAllOff;
}

void accel_manager_set_motion_backlight_enabled(bool enabled) {
}

void light_update_wake_gesture(void) {
}

void vibe_pattern_set_level(uint8_t level) {
}

PBL_TEST_SETUP(device_mode) {
  memset(s_store, 0, sizeof(s_store));
  s_normal_time_ms = 15000;
  s_normal_dark_mode = DarkModeOff;
  s_dynamic_mode = BacklightDynamicMode_Standard;
  device_mode_init();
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

PBL_TEST(device_mode, light_time_is_kept_for_each_mode) {
  device_mode_set_light_time_ms(DeviceModeSleep, 10000);
  device_mode_set_light_time_ms(DeviceModeTheater, 60000);
  device_mode_init();
  pbl_test_assert_eq(device_mode_get_light_time_ms(DeviceModeSleep), 10000);
  pbl_test_assert_eq(device_mode_get_light_time_ms(DeviceModeTheater), 60000);
  pbl_test_assert_eq(device_mode_get_light_time_ms(DeviceModeQuiet), 15000);
  pbl_test_assert_eq(device_mode_get_light_time_ms(DeviceModeNormal), 15000);
}

PBL_TEST(device_mode, light_time_keeps_the_other_settings) {
  device_mode_set_setting(DeviceModeSleep, ModeSettingBrightness, ModeBrightnessMax);
  device_mode_set_light_time_ms(DeviceModeSleep, 5000);
  device_mode_init();
  pbl_test_assert_eq(device_mode_get_setting(DeviceModeSleep, ModeSettingBrightness),
                     ModeBrightnessMax);
}

PBL_TEST(device_mode, dark_mode_follows_normal_until_set) {
  device_mode_set_dark_mode(DeviceModeNormal, DarkModeScheduled);
  pbl_test_assert_eq(s_normal_dark_mode, DarkModeScheduled);
  for (DeviceMode mode = 0; mode < DeviceModeCount; mode++) {
    pbl_test_assert_eq(device_mode_get_dark_mode(mode), DarkModeScheduled);
  }
}

PBL_TEST(device_mode, dark_mode_is_kept_for_each_mode) {
  device_mode_set_dark_mode(DeviceModeSleep, DarkModeOn);
  device_mode_set_dark_mode(DeviceModeTheater, DarkModeOff);
  device_mode_set_dark_mode(DeviceModeNormal, DarkModeScheduled);
  device_mode_init();
  pbl_test_assert_eq(device_mode_get_dark_mode(DeviceModeSleep), DarkModeOn);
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
