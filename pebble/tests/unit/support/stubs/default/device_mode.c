/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/kernel/compiler.h>

#include <pebble/services/device_mode.h>

void PBL_WEAK device_mode_init(void) {
}

DeviceMode PBL_WEAK device_mode_get(void) {
  return DeviceModeNormal;
}

void PBL_WEAK device_mode_handle_quiet_time_started(void) {
}

bool PBL_WEAK device_mode_allows_auto_light(void) {
  return true;
}

bool PBL_WEAK device_mode_allows_button_light(void) {
  return false;
}

uint8_t PBL_WEAK device_mode_get_setting(DeviceMode mode, ModeSetting setting) {
  return 1;
}

uint8_t PBL_WEAK device_mode_get_current_setting(ModeSetting setting) {
  return device_mode_get_setting(device_mode_get(), setting);
}

void PBL_WEAK device_mode_set_setting(DeviceMode mode, ModeSetting setting, uint8_t value) {
}

uint32_t PBL_WEAK device_mode_get_light_time_ms(DeviceMode mode) {
  return 15000;
}

uint32_t PBL_WEAK device_mode_limit_light_time_ms(uint32_t time_ms) {
  return time_ms;
}

uint8_t PBL_WEAK device_mode_limit_vibration(uint8_t percent) {
  return percent;
}

void PBL_WEAK device_mode_set_light_time_ms(DeviceMode mode, uint32_t time_ms) {
}

DarkMode PBL_WEAK device_mode_get_dark_mode(DeviceMode mode) {
  return DarkModeOff;
}

void PBL_WEAK device_mode_set_dark_mode(DeviceMode mode, DarkMode dark_mode) {
}

ModeCurve PBL_WEAK device_mode_get_curve_choice(DeviceMode mode) {
  return ModeCurveOff;
}

void PBL_WEAK device_mode_set_curve_choice(DeviceMode mode, ModeCurve curve) {
}

ModeCurve PBL_WEAK device_mode_get_curve(DeviceMode mode, const LightCurve **custom) {
  return ModeCurveOff;
}

void PBL_WEAK device_mode_get_dark_mode_schedule(DeviceMode mode, DarkModeSchedule *schedule_out) {
  *schedule_out = (DarkModeSchedule){.from_hour = 19, .to_hour = 7};
}

void PBL_WEAK device_mode_set_dark_mode_schedule(DeviceMode mode,
                                                 const DarkModeSchedule *schedule) {
}

ModeBrightness PBL_WEAK device_mode_get_brightness(void) {
  return ModeBrightnessAuto;
}

bool PBL_WEAK device_mode_wakes_on_motion(void) {
  return true;
}

void PBL_WEAK device_mode_changed(void) {
}

void PBL_WEAK device_mode_handle_quiet_time_ended(void) {
}

void PBL_WEAK device_mode_handle_calendar_change(void) {
}

void PBL_WEAK device_mode_handle_clock_change(void) {
}

void PBL_WEAK device_mode_handle_sleep(bool asleep) {
}

bool PBL_WEAK device_mode_is_low_power(void) {
  return false;
}

void PBL_WEAK device_mode_set_low_power(bool on) {
}

void PBL_WEAK device_mode_set_touch_in_low_power(bool on) {
}

void PBL_WEAK device_mode_handle_workout_change(void) {
}

bool PBL_WEAK device_mode_is_off_in_low_power(ModeSetting setting) {
  return false;
}

bool PBL_WEAK device_mode_get_watchface(DeviceMode mode, Uuid *uuid) {
  return false;
}

void PBL_WEAK device_mode_set_watchface(DeviceMode mode, const Uuid *uuid) {
}
