/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <pbl/util/uuid.h>
#include <pbl/wire/wire.h>

#include <pebble/services/notifications/do_not_disturb.h>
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
  //! By default there is no sound, and only buttons and touch light the display.
  DeviceModeTheater,
  //! By default only alarms sound and vibrate, and notifications do not light the display.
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

//! Called when Quiet Time ends, so a mode whose schedule goes on comes back.
void device_mode_handle_quiet_time_ended(void);

//! Called when the time or the time zone changed, for the schedules
void device_mode_handle_clock_change(void);

//! Called when a calendar event started or ended
void device_mode_handle_calendar_change(void);

//! Calendar events turn the mode on, as a schedule does. Only one mode at a time can use them, so
//! turning this on for a mode turns it off for the others.
bool device_mode_is_calendar_aware(DeviceMode mode);
void device_mode_set_calendar_aware(DeviceMode mode, bool aware);

//! Called every minute with what the activity service detects. Sleep mode follows its changes.
void device_mode_handle_sleep(bool asleep);

//! Falling asleep turns Sleep mode on, on by default
bool device_mode_is_auto_sleep_enabled(void);
void device_mode_set_auto_sleep_enabled(bool enabled);

//! Waking up turns Sleep mode off, unless its schedule goes on, on by default. This includes a
//! Sleep mode that the user turned on.
bool device_mode_is_auto_wake_enabled(void);
void device_mode_set_auto_wake_enabled(bool enabled);

//! Schedules that turn a mode on at the start of a period, and off at its end if it is still on.
//! Of two modes, the one that starts last stays on, then the other comes back if it is not over.
//! @param index Below DND_NUM_SCHEDULE_SLOTS
void device_mode_get_schedule_slot(DeviceMode mode, unsigned int index,
                                   DoNotDisturbScheduleSlot *slot);
//! @return 0, or -EINVAL
int device_mode_set_schedule_slot(DeviceMode mode, unsigned int index,
                                  const DoNotDisturbScheduleSlot *slot);
//! @return The index of the slot, -EINVAL, or -ENOSPC if all are used
int device_mode_add_schedule_slot(DeviceMode mode, const DoNotDisturbScheduleSlot *slot);
void device_mode_delete_schedule_slot(DeviceMode mode, unsigned int index);

//! @return True if apps and system events, such as pairing, may light the display
bool device_mode_allows_auto_light(void);

//! @return True if a button lights the display even with ModeBrightnessOff
bool device_mode_allows_button_light(void);

//! Low power goes with any mode: moving the watch does not light the display, touch is off, and
//! Health only tracks workouts. It stays on after a restart.
bool device_mode_is_low_power(void);
void device_mode_set_low_power(bool on);

//! The app needs touch even in low power, unless it is off in the mode. Ends with the app.
void device_mode_set_touch_in_low_power(bool on);

//! Called when a workout started or ended, as Health tracks it even in low power
void device_mode_handle_workout_change(void);

//! What the user can change for each mode
typedef enum {
  ModeSettingBrightness, //!< a ModeBrightness, or ModeBrightnessFixed + 1 to 100 percent
  ModeSettingWake,       //!< bool: moving the watch lights the display
  ModeSettingVibration,  //!< level, 0 to 100 percent
  ModeSettingAlarms,     //!< bool: alarms vibrate
  ModeSettingCalls,      //!< bool: calls vibrate
  // Stored apart from the ones above
  ModeSettingNotifications, //!< bool: notifications vibrate, and everything but alarms and calls
  ModeSettingShowNotifications, //!< bool: notifications appear on the display
  ModeSettingNotificationLight, //!< bool: notifications light the display
  ModeSettingTouchLight,        //!< bool: touch lights the display
  ModeSettingTouch,             //!< bool: the display reacts to touch
  ModeSettingVolume,            //!< of the speaker, 0 to 100 percent
  ModeSettingAlarmSound,        //!< bool
  ModeSettingCallSound,         //!< bool
  ModeSettingNotificationSound, //!< bool
  ModeSettingAppSound,          //!< bool: apps can use the speaker
  // Stored apart too
  ModeSettingAutoDismiss,      //!< bool: notifications close on their own after a while
  ModeSettingCallLight,        //!< bool: calls light the display
  ModeSettingAlarmLight,       //!< bool: alarms light the display
  ModeSettingAppLight,         //!< bool: apps and system events light the display
  ModeSettingBatteryLight,     //!< bool: plugging the charger lights the display
  ModeSettingBatteryVibration, //!< bool: the charger and a low battery vibrate
  ModeSettingBatterySound,     //!< bool
  ModeSettingAppVibration,     //!< bool: apps can vibrate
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

//! Each setting has a single value in each mode. The ones that have a preference, such as the Quiet
//! Time settings for Quiet, are read from it and written to it.
uint8_t device_mode_get_setting(DeviceMode mode, ModeSetting setting);
void device_mode_set_setting(DeviceMode mode, ModeSetting setting, uint8_t value);

//! How long a button or touch lights the display in a mode. Until it is set, it is
//! short in Theater and Sleep, and the same as Normal in Quiet.
uint32_t device_mode_get_light_time_ms(DeviceMode mode);
//! @param time_ms Whole seconds, 1 to 255
void device_mode_set_light_time_ms(DeviceMode mode, uint32_t time_ms);

//! How long a raised watch keeps the light on at most. Until it is set, it is the same as Normal.
uint32_t device_mode_get_raise_time_ms(DeviceMode mode);
//! @param time_ms Whole seconds, 1 to 255
void device_mode_set_raise_time_ms(DeviceMode mode, uint32_t time_ms);

//! @return The time, or a short one if it is longer than that in low power
uint32_t device_mode_limit_light_time_ms(uint32_t time_ms);

//! @return The vibration level, or a medium one if it is stronger than that in low power
uint8_t device_mode_limit_vibration(uint8_t percent);

//! Dark mode in a mode. Until it is set, it is on in Theater and Sleep, and the same as Normal in
//! Quiet.
DarkMode device_mode_get_dark_mode(DeviceMode mode);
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

//! The hours that DarkModeScheduled uses in a mode. The same as Normal until they are set.
void device_mode_get_dark_mode_schedule(DeviceMode mode, DarkModeSchedule *schedule_out);
void device_mode_set_dark_mode_schedule(DeviceMode mode, const DarkModeSchedule *schedule);

//! The watchface of a mode other than Normal, by app UUID. It may not be installed anymore.
//! @return False if the mode follows Normal, the default
bool device_mode_get_watchface(DeviceMode mode, Uuid *uuid);
//! @param uuid NULL to follow Normal
void device_mode_set_watchface(DeviceMode mode, const Uuid *uuid);

//! @return The brightness of the current mode
ModeBrightness device_mode_get_brightness(void);

//! @return True if moving the watch lights the display in the current mode
bool device_mode_wakes_on_motion(void);

//! @return True if low power turns the setting off, whatever its value in the mode is
bool device_mode_is_off_in_low_power(ModeSetting setting);

//! @return The value of a setting in the current mode, or false if low power turns it off
uint8_t device_mode_get_current_setting(ModeSetting setting);

//! Apply the settings of the current mode. Called when the mode or a setting it uses changes.
void device_mode_changed(void);
