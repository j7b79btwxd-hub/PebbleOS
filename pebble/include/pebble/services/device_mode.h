/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <pbl/wire/wire.h>

#include <pebble/shell/prefs.h>

//! The mode, or a setting it uses, changed
PBL_WIRE_CHANNEL_DECLARE(device_mode_chan);
#include <pebble/services/light_curve.h>

//! The single mode the watch is in. Only one mode is active at a time.
typedef enum {
  //! Nothing special. Stored as the default and set again on reboot.
  DeviceModeNormal,
  //! Quiet Time (Do Not Disturb). Uses the Quiet Time settings, schedule and calendar.
  DeviceModeQuiet,
  //! No sound at all, including alarms. By default only buttons light the display.
  DeviceModeTheater,
  //! Only alarm sound and alarm vibration. No automatic backlight, no notification or call alerts.
  DeviceModeSleep,
  DeviceModeCount,
} DeviceMode;

//! Reset to Normal at boot. Also turns off manual Quiet Time.
void device_mode_init(void);

//! @return The current mode. Active Quiet Time (switch, schedule or calendar) is Quiet.
DeviceMode device_mode_get(void);

//! Set the mode. Any mode turns off the others, including manual Quiet Time.
void device_mode_set(DeviceMode mode);

//! Called when Quiet Time starts on its own, so a stored mode gives way to Quiet.
void device_mode_handle_quiet_time_started(void);

//! @param critical True for sounds that must play, such as alarms
//! @return True if a sound of that kind may play in the current mode
bool device_mode_allows_sound(bool critical);

//! @return True if the backlight may light automatically (notifications, motion, wake gesture)
bool device_mode_allows_auto_light(void);

//! @return True if a button lights the display even with ModeBrightnessOff
bool device_mode_allows_button_light(void);

//! @return True if notification vibration is allowed in the current mode. Calls have a setting.
bool device_mode_allows_alert_vibration(void);

//! What the user can change for each mode
typedef enum {
  ModeSettingBrightness, //!< a ModeBrightness, or ModeBrightnessFixed + 1 to 100 percent
  ModeSettingWake,       //!< bool: moving the watch lights the display
  ModeSettingVibration,  //!< level, 0 to 100 percent
  ModeSettingAlarms,     //!< bool: false shows alarms without sound or vibration
  ModeSettingCalls,      //!< bool: false shows calls without vibration
  ModeSettingCount,
} ModeSetting;

typedef enum {
  ModeBrightnessAuto, //!< as in the backlight settings
  ModeBrightnessMax,
  ModeBrightnessMin,
  ModeBrightnessOff, //!< nothing lights the display, except buttons in Theater
  ModeBrightnessCount,
  ModeBrightnessFixed = 100, //!< added to an intensity of 1 to 100 percent
} ModeBrightness;

uint8_t device_mode_get_setting(DeviceMode mode, ModeSetting setting);
void device_mode_set_setting(DeviceMode mode, ModeSetting setting, uint8_t value);

//! How long a button or touch lights the display in a mode. Until it is set, it is
//! short in Theater and Sleep, and the same as Normal in Quiet.
uint32_t device_mode_get_light_time_ms(DeviceMode mode);
//! @param time_ms Whole seconds, 1 to 255
void device_mode_set_light_time_ms(DeviceMode mode, uint32_t time_ms);

//! Dark mode in a mode. The same as Normal until it is set.
DarkMode device_mode_get_dark_mode(DeviceMode mode);
//! The schedule times are shared by all modes.
void device_mode_set_dark_mode(DeviceMode mode, DarkMode dark_mode);

//! How Auto follows the ambient light
typedef enum {
  // As in BacklightDynamicMode
  ModeCurveOff, //!< always at the maximum
  ModeCurveBright,
  ModeCurveStandard,
  ModeCurveDim,
  ModeCurveCustom, //!< made from the levels of the user
  ModeCurveCount,
  ModeCurveSame = UINT8_MAX, //!< as in Normal, the default of the other modes
} ModeCurve;

//! @return The choice for a mode, never ModeCurveSame for Normal
ModeCurve device_mode_get_curve_choice(DeviceMode mode);
//! Normal shares its choice with the backlight settings
void device_mode_set_curve_choice(DeviceMode mode, ModeCurve curve);

//! @return The levels of the user for a mode, may be empty
const LightCurve *device_mode_get_custom_curve(DeviceMode mode);
void device_mode_set_custom_curve(DeviceMode mode, const LightCurve *curve);

//! @param custom Set to the curve to use with ModeCurveCustom
//! @return The curve that Auto uses in a mode, never ModeCurveSame
ModeCurve device_mode_get_curve(DeviceMode mode, const LightCurve **custom);

//! @return The brightness of the current mode
ModeBrightness device_mode_get_brightness(void);

//! @return True if moving the watch lights the display in the current mode
bool device_mode_wakes_on_motion(void);

//! @param by_default What the Quiet Time settings say
//! @return True if calls vibrate in the current mode
bool device_mode_vibrates_for_calls(bool by_default);

//! Apply the settings of the current mode. Called when the mode or a setting it uses changes.
void device_mode_changed(void);
