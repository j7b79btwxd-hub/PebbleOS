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

bool PBL_WEAK device_mode_allows_sound(bool critical) {
  return true;
}

bool PBL_WEAK device_mode_allows_auto_light(void) {
  return true;
}

bool PBL_WEAK device_mode_allows_button_light(void) {
  return false;
}

bool PBL_WEAK device_mode_allows_alert_vibration(void) {
  return true;
}

uint8_t PBL_WEAK device_mode_get_setting(DeviceMode mode, ModeSetting setting) {
  return 1;
}

void PBL_WEAK device_mode_set_setting(DeviceMode mode, ModeSetting setting, uint8_t value) {
}

uint32_t PBL_WEAK device_mode_get_light_time_ms(DeviceMode mode) {
  return 15000;
}

void PBL_WEAK device_mode_set_light_time_ms(DeviceMode mode, uint32_t time_ms) {
}

DarkMode PBL_WEAK device_mode_get_dark_mode(DeviceMode mode) {
  return DarkModeOff;
}

void PBL_WEAK device_mode_set_dark_mode(DeviceMode mode, DarkMode dark_mode) {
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

bool PBL_WEAK device_mode_vibrates_for_calls(bool by_default) {
  return by_default;
}

void PBL_WEAK device_mode_changed(void) {
}
