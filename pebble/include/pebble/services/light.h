/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <pbl/wire/wire.h>

#include <pebble/core/pebble_tasks.h>
#include <pebble/services/device_mode.h>
#include <pebble/shell/prefs.h>

/**
 * @defgroup services_light Backlight
 * @ingroup services
 * @brief Backlight state machine.
 *
 * Buttons and touches keep the backlight on while held and start a timed fade-out once released.
 * Whether it turns on at all depends on the user's backlight settings and, with the ambient light
 * sensor enabled, on the ambient light level. Apps can force the light on or off, and set its
 * color on platforms with a color backlight. Entities shared with the app SDK are documented in
 * the SDK's Light group.
 */

/**
 * @addtogroup UI
 * @{
 */

/**
 * @addtogroup Light Light
 * @brief Controlling Pebble's backlight
 *
 * The Light API provides you with functions to turn on Pebble’s backlight or
 * put it back into automatic control. You can trigger the backlight and schedule a timer
 * to automatically disable the backlight after a short delay, which is the preferred
 * method of interacting with the backlight.
 * @{
 */

/**
 * @ingroup services_light
 * @brief Initialize the backlight service at startup.
 */
void light_init(void);

#ifdef CONFIG_BACKLIGHT_HAS_COLOR
/**
 * @ingroup services_light
 * @brief Reschedule the day/night color switch after a backlight color pref is loaded or changed.
 */
void light_handle_color_prefs_changed(void);

/**
 * @ingroup services_light
 * @brief Re-apply the system color after the wall clock or time zone changes.
 */
void light_handle_clock_change(void);
#endif

/**
 * @ingroup services_light
 * @brief Handle a button press.
 *
 * Turns the backlight on, if allowed, until all buttons are released. Called by the launcher on
 * button down.
 */
void light_button_pressed(void);

/**
 * @ingroup services_light
 * @brief Handle a button release.
 *
 * Starts the fade-out timer once no button is held, unless the light is forced on. Called by the
 * launcher on button up.
 */
void light_button_released(void);

/**
 * @ingroup services_light
 * @brief Handle a touch finger-down.
 *
 * Lights the backlight for the timeout; repeated calls before light_touch_up() count once.
 * Unlike a held button, a held touch doesn't keep the backlight on: only light_touch_moved()
 * restarts the timeout.
 */
void light_touch_down(void);

/**
 * @ingroup services_light
 * @brief Handle a touch moving while down.
 *
 * Restarts the timeout of the backlight lit by light_touch_down().
 */
void light_touch_moved(void);

/**
 * @ingroup services_light
 * @brief Release the hold taken by light_touch_down().
 *
 * Called on liftoff and on app teardown. No-op if no touch is holding the backlight.
 */
void light_touch_up(void);

/**
 * @ingroup services_light
 * @brief Turn the backlight off as a hand covers the display.
 *
 * Touches and movements can't turn it back on for a moment, as the hand causes both.
 */
void light_handle_cover(void);

/**
 * @brief Turn the watch's backlight on or put it back into automatic control.
 *
 * Developers should take care when calling this function, keeping Pebble's backlight on for long
 * periods of time will rapidly deplete the battery. Ignores the user's backlight settings; see
 * light_enable_respect_settings().
 *
 * @param enable Turn the backlight on if `true`, otherwise `false` to turn it off and put it back
 *               into automatic control. While buttons are held, the light stays on until they
 *               are released.
 */
void light_enable(bool enable);

/**
 * @ingroup services_light
 * @brief light_enable() that respects the user's backlight settings.
 *
 * When enabling, the light only turns on if the settings and ambient light allow it.
 *
 * @param enable true to force the light on, false to turn it off.
 */
void light_enable_respect_settings(bool enable);

/**
 * @brief Trigger the backlight and schedule a timer to automatically disable the backlight
 * after a short delay.
 *
 * This is the preferred method of interacting with the backlight. Does nothing while buttons are
 * held or the backlight was forced on with light_enable(), and the light only turns on if the
 * user's settings and the ambient light allow it.
 */
//! Light the backlight for an interaction.
//! @param user_initiated True when the user pressed a button or touched the screen. False for
//!        automatic lighting (apps, connection events), which
//!        ModeSettingAppLight can block.
void light_enable_interaction(bool user_initiated);

//! The watch was shaken. Lights the screen, for as long as the watch is held to be read.
void light_handle_motion(void);

//! The watch moved, more gently. Lights the screen if the watch ends up held to be read.
void light_handle_movement(void);

//! The wake gesture, or whether it lights the screen, may have changed.
void light_update_wake_gesture(void);

//! What the raise detection did since boot, for the motion test
typedef struct {
  uint32_t movements; //!< gentle movements that started a check
  uint32_t raises;
  uint32_t shakes;
  bool enabled;       //!< raising may light the display
  bool holding;       //!< the light is on for a raise
  bool in_view;       //!< raised already: it has to be lowered first
  bool light_blocked; //!< the last raise did not light the display, e.g. in a bright room
} RaiseInfo;

RaiseInfo light_get_raise_info(void);

//! Light the display because the watch moved. The caller checks that the mode allows it.
void light_motion_wake(void);

//! Light the display for an alert that alerts_should_enable_backlight_for_type() allows
void light_enable_alert(void);

//! Let the running app light the display, at the minimum brightness, in modes that keep it dark
//! or with the backlight disabled.
//! Ends with the app.
void light_set_lit_in_dark_modes(bool lit);

//! Show an intensity while the user chooses one, whatever the mode, the settings and the ambient
//! light are. Ends with the app.
//! @param intensity 1 to 100 percent, LIGHT_PREVIEW_OFF, or 0 to go back to the normal brightness
#define LIGHT_PREVIEW_OFF 255
void light_set_preview(uint8_t intensity);

//! @return The intensity that Auto uses in a mode for an ambient light
uint8_t light_get_auto_intensity(DeviceMode mode, uint32_t lux);

//! Keep reading the ambient light while the display is lit, for the user to choose a brightness.
//! Starts with light_measure_live_ambient(). Ends with the app.
void light_set_live_ambient(bool on);

//! Turn the light off for a moment, for a reading without it. Changes of the ambient light are
//! seen without this, but errors add up.
void light_measure_live_ambient(void);

//! Read the sensor. Call it a few times per second.
//! @param[out] lux Ambient light, corrected for what the display shows
//! @return False before the first reading, and while the light is off for one
bool light_get_live_ambient(uint32_t *lux);

//! At most this many levels are listed, unless they are fine ones
#define LIGHT_MAX_COARSE_LEVELS 20
//! Fine levels of an AW9364E with a ceiling of 25%
#define LIGHT_MAX_FINE_LEVELS 33

//! Get the intensities that look different on this backlight, from the dimmest to the brightest.
//! @param levels Set to the intensities, in percent
//! @param max_levels Size of levels. They are spread evenly if the backlight has more.
//! @return How many there are, at least 1
uint8_t light_get_levels(uint8_t *levels, uint8_t max_levels);

//! Same as light_get_levels(), but only the levels that the backlight has by itself
uint8_t light_get_hardware_levels(uint8_t *levels, uint8_t max_levels);

//! @return The lowest intensity that surely can be read, for when the user did not choose one
uint8_t light_get_readable_intensity(void);

//! @return The light that an intensity gives, in percent of the brightest one
uint8_t light_get_output_percent(uint8_t intensity);

//! @return True if the backlight can show levels between and below the ones it has
bool light_can_set_fine_levels(void);

//! Show levels between and below the ones of the backlight, by switching quickly between two of
//! them. It may flicker, and uses more battery.
void light_set_fine_levels(bool enable);

//! Show the darkest fine levels, below 7%, on by default. They blink slowly enough to show in
//! movement.
void light_set_low_levels(bool enable);

//! Turn the light on quickly, off slowly, and go from a level to another, instead of at once. The
//! steps use the fine levels even if they are disabled. Low power mode ignores it, and apps that
//! turn the light off still do it at once. Turning off starts earlier, by half of its duration.
void light_set_smooth(bool enable);

//! @return How long the light stays on after a button or touch, or after it turned on by itself
uint32_t light_get_on_time_ms(bool user_initiated);

//! @internal
//! Light the screen as the watch is held up, and keep it on until it is lowered. Lowering it turns
//! the light off, unless a button or touch lit the screen: then that runs out first.
//! @return True if the light is on
bool light_set_raised(bool raised);

//! @internal
//! The watch is still held up, but no longer keeps the light on. A button or touch that lit the
//! screen keeps all of its time.
void light_end_raise(void);

/**
 * @ingroup services_light
 * @brief Return to the normal state machine if @p task forced the light with light_enable().
 *
 * @param task Task that exited.
 */
void light_reset_user_controlled_by_task(PebbleTask task);

/**
 * @ingroup services_light
 * @brief Return to the normal state machine, light on timed, if light_enable() forced the light.
 */
void light_reset_to_timed_mode(void);

/**
 * @brief Tint the backlight LED to a packed 24-bit RGB value.
 *
 * The override lasts until light_set_system_color() is called; the app manager calls it on app
 * exit. While light_system_color_request() is held, the user's default color is shown instead.
 * No-op on platforms without a color backlight.
 *
 * @param rgb Packed 0x00RRGGBB value; 8 bits per channel. High byte ignored.
 */
void light_set_color_rgb888(uint32_t rgb);

/**
 * @brief Restore the backlight to the user's default color.
 *
 * Clears the override set with light_set_color_rgb888(). No-op on platforms without a color
 * backlight.
 */
void light_set_system_color(void);

/**
 * @ingroup services_light
 * @brief Make the system color take precedence over any app color.
 *
 * Reference counted: while held, the LED shows the user's current system color even if an app
 * set an override. Used by notifications and other modals to show neutral white without clearing
 * the app's color. No-op on platforms without a color backlight.
 */
void light_system_color_request(void);

/**
 * @ingroup services_light
 * @brief Release a light_system_color_request().
 *
 * When the count drops to zero, any app color is applied again.
 */
void light_system_color_release(void);

/**
 * @ingroup services_light
 * @brief Toggle the user's backlight enabled setting.
 *
 * Also clears a forced-on state and briefly shows the result.
 */
void light_toggle_enabled(void);

/**
 * @ingroup services_light
 * @brief Toggle the user's ambient light sensor setting.
 */
void light_toggle_ambient_sensor_enabled(void);

/**
 * @ingroup services_light
 * @brief Allow or disallow the backlight, e.g. in low power mode.
 *
 * Disallowing turns the light off.
 *
 * @param allowed true to allow the backlight.
 */
void light_allow(bool allowed);

/**
 * @ingroup services_light
 * @brief Get the current backlight brightness.
 *
 * May differ from the configured brightness when dynamic backlight is enabled. While it changes
 * gradually, this is the brightness it will reach.
 *
 * @return Brightness in percent, 0-100.
 */
uint8_t light_get_current_brightness_percent(void);

/**
 * @brief Check whether the backlight is on.
 *
 * @return true if the backlight is currently on in any form (on, timed, or
 *         fading out). Returns false only when the backlight is fully off.
 */
bool light_is_on(void);

/**
 * @ingroup services_light
 * @brief Published when the backlight turns on or off, with the new state as a bool datum.
 */
PBL_WIRE_CHANNEL_DECLARE(backlight_chan);

/**
 * @ingroup services_light
 * @brief Check whether the backlight was lit by touch alone.
 *
 * @return true if the backlight is on and its current lit period was last started or refreshed
 *         by touch contact alone.
 */
bool light_is_lit_by_touch(void);

/**
 * @ingroup services_light
 * @brief Get the ambient light level.
 *
 * Screen-compensated and converted with the board's calibration; raw counts pass through on
 * boards without lux coefficients. Served from a short-lived cache; while the backlight is on,
 * the last value read before it turned on is returned.
 *
 * @return Ambient light level in lux.
 */
uint32_t light_get_ambient_lux(void);

/**
 * @ingroup services_light
 * @brief Get the ambient light level the backlight wake gate compares against the dark
 * threshold.
 *
 * Same sample as light_get_ambient_lux() but without screen compensation, so dark screen
 * content can't keep the backlight off in a dim room.
 *
 * @return Ambient light level in lux.
 */
uint32_t light_get_ambient_gate_lux(void);

/**
 * @ingroup services_light
 * @brief Set the ambient light level below which the backlight turns on.
 *
 * @param threshold Threshold, in the units of light_get_ambient_gate_lux().
 */
void light_set_dark_threshold(uint32_t threshold);

/** @} */

/** @} */
