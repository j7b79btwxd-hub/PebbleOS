/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <errno.h>

#include <pbl/cron/cron.h>
#include <pbl/drivers/als.h>
#include <pbl/drivers/backlight.h>
#include <pbl/kernel/assert.h>
#include <pbl/util/math.h>
#include <pbl/util/size.h>
#include <pbl/util/units.h>

#include <fake_rtc.h>
#include <fake_work.h>
#include <pbl_test.h>
#include <pebble/services/device_mode.h>
#include <pebble/services/light.h>

// Stubs
///////////////////////////////////////////////////////////

// the time that the backlight remains on but there is zero user interaction
extern const uint32_t INACTIVE_LIGHT_TIMEOUT_MS;
// the time duration of the fade out
extern const uint32_t LIGHT_FADE_TIME_MS;
// number of fade-out steps
extern const uint8_t LIGHT_FADE_STEPS;
// the time duration of a gradual turn off
extern const uint32_t LIGHT_SMOOTH_OFF_MS;

// Stubs
///////////////////////////////////////////////////////////

extern struct pbl_delayed_work *light_test_get_timer(void);
extern struct pbl_delayed_work *light_test_get_ramp_timer(void);
extern void sys_light_enable(bool enable);

static struct pbl_delayed_work *s_light_timer;

static uint8_t s_backlight_brightness;
static bool s_backlight_enabled = true;
static uint32_t s_backlight_color;

int pbl_backlight_set_color(const struct pbl_backlight *bl, uint32_t rgb_color) {
  s_backlight_color = rgb_color;
  return 0;
}

BacklightBehaviour backlight_get_behaviour(void) {
  return BacklightBehaviour_On;
}

bool backlight_is_enabled(void) {
  return s_backlight_enabled;
}

static bool s_ambient_sensor_enabled;

bool backlight_is_ambient_sensor_enabled(void) {
  return s_ambient_sensor_enabled;
}

void backlight_set_enabled(bool enabled) {
  s_backlight_enabled = enabled;
}

void backlight_set_ambient_sensor_enabled(bool enabled) {
}

const struct pbl_backlight *const BACKLIGHT = nullptr;

int pbl_backlight_set_brightness(const struct pbl_backlight *bl, uint8_t brightness) {
  s_backlight_brightness = brightness;
  return 0;
}

//! How many levels the hardware has, 0 for one per percent
static uint8_t s_hw_levels;

uint8_t pbl_backlight_get_level(const struct pbl_backlight *bl, uint8_t brightness) {
  return s_hw_levels ? PBL_DIV_ROUND_UP(brightness * s_hw_levels, 100U) : brightness;
}

static bool s_can_dither = true;

bool pbl_backlight_can_dither(const struct pbl_backlight *bl) {
  return s_can_dither;
}

//! Last dithered brightness, 0 if none
static uint16_t s_dithered;

int pbl_backlight_set_dithered(const struct pbl_backlight *bl, uint16_t brightness) {
  s_dithered = brightness;
  return 0;
}

// As the AW9364E does, in 18ths of its 16 levels
uint16_t pbl_backlight_get_dithered_level(const struct pbl_backlight *bl, uint16_t brightness) {
  const uint16_t units = (brightness * 288U + 5000U) / 10000U;
  if (units < 18U) {
    return brightness ? PBL_MAX(units, 2U) : 0U;
  }
  return units - units % 18U % 2U;
}

int pbl_backlight_refresh(const struct pbl_backlight *bl) {
  return 0;
}

bool backlight_is_motion_enabled(void) {
  return false;
}

static uint32_t s_als_raw;
//! What the backlight adds to the reading
static uint32_t s_als_bleed;
static int s_als_read_ret;
static uint32_t s_als_compensation_gain;

int pbl_als_read(const struct pbl_als *als, uint32_t *level) {
  if (s_als_read_ret != 0) {
    return s_als_read_ret;
  }
  *level = s_als_raw + (s_backlight_brightness ? s_als_bleed : 0U);
  return 0;
}

static int s_als_suspend_count;

void pbl_als_suspend(const struct pbl_als *als) {
  s_als_suspend_count++;
}

void pbl_als_resume(const struct pbl_als *als) {
  s_als_suspend_count--;
}

uint32_t als_compensation_correct(uint32_t raw_level) {
  return raw_level * s_als_compensation_gain;
}

// From pref.h
uint32_t s_backlight_timeout_ms;
uint32_t backlight_get_timeout_ms(void) {
  return s_backlight_timeout_ms;
}
static ModeBrightness s_mode_brightness;
ModeBrightness device_mode_get_brightness(void) {
  return s_mode_brightness;
}
static ModeCurve s_mode_curve;
static LightCurve s_custom_curve;
ModeCurve device_mode_get_curve(DeviceMode mode, const LightCurve **custom) {
  *custom = &s_custom_curve;
  return s_mode_curve;
}
static bool s_mode_allows_auto_light = true;
bool device_mode_allows_auto_light(void) {
  return s_mode_allows_auto_light;
}

static PebbleTask s_task;
PebbleTask pebble_task_get_current(void) {
  return s_task;
}

static bool s_low_power;
bool device_mode_is_low_power(void) {
  return s_low_power;
}

static bool s_mode_allows_button_light;
bool device_mode_allows_button_light(void) {
  return s_mode_allows_button_light;
}
static uint32_t s_light_time_ms;
uint32_t device_mode_get_light_time_ms(DeviceMode mode) {
  return s_light_time_ms;
}

static uint32_t s_light_limit_ms;
uint32_t device_mode_limit_light_time_ms(uint32_t time_ms) {
  return PBL_MIN(time_ms, s_light_limit_ms);
}
void backlight_set_timeout_ms(uint32_t timeout_ms) {
  PBL_ASSERTN(timeout_ms > 0);
  s_backlight_timeout_ms = timeout_ms;
}

uint16_t s_backlight_intensity;

static bool s_max_scales;

bool backlight_max_scales(void) {
  return s_max_scales;
}

uint8_t backlight_get_intensity(void) {
  return s_backlight_intensity;
}

void backlight_set_intensity(uint8_t percent_intensity) {
  PBL_ASSERTN(percent_intensity > 0 && percent_intensity <= 100);
  s_backlight_intensity = percent_intensity;
}

static bool s_day_night_enabled;
static uint32_t s_day_color = BACKLIGHT_COLOR_WARM_WHITE;
static uint32_t s_night_color = BACKLIGHT_COLOR_RED;
static uint16_t s_sunrise_minute;
static uint16_t s_sunset_minute;

bool backlight_day_night_color_is_enabled(void) {
  return s_day_night_enabled;
}

uint32_t backlight_get_default_color(void) {
  return s_day_color;
}

uint32_t backlight_get_night_color(void) {
  return s_night_color;
}

uint16_t backlight_get_sunrise_minute(void) {
  return s_sunrise_minute;
}

uint16_t backlight_get_sunset_minute(void) {
  return s_sunset_minute;
}

// Helper functions
///////////////////////////////////////////////////////////

static uint8_t get_expected_brightness() {
  return PBL_DIV_ROUND_UP(
      backlight_get_intensity() * (uint16_t)CONFIG_SERVICE_LIGHT_BACKLIGHT_ON_PERCENT, 100U);
}

static void check_on(void) {
  pbl_test_assert_eq(s_backlight_brightness, get_expected_brightness());
  pbl_test_assert(!fake_work_is_scheduled(s_light_timer));
}

static void check_on_timed(void) {
  pbl_test_assert_eq(s_backlight_brightness, get_expected_brightness());
  pbl_test_assert(fake_work_is_scheduled(s_light_timer));
}

// Go from timed to part way through fading
static void check_on_timed_and_consume_partial(void) {
  check_on_timed();

  fake_work_fire(s_light_timer);

  const uint8_t fade_brightness = 100 - (100 / LIGHT_FADE_STEPS);
  const uint8_t scaled_fade =
      PBL_DIV_ROUND_UP(fade_brightness * (uint16_t)CONFIG_SERVICE_LIGHT_BACKLIGHT_ON_PERCENT, 100U);
  pbl_test_assert_eq(s_backlight_brightness, scaled_fade);
  pbl_test_assert(fake_work_is_scheduled(s_light_timer));
}

static void check_on_timed_and_consume(void) {
  check_on_timed_and_consume_partial();

  // Fire the time repeatedly to take us through the remaining steps.
  while (s_backlight_brightness) {
    fake_work_fire(s_light_timer);
  }

  // We're at backlight off. There should be no more timers.
  pbl_test_assert(!fake_work_is_scheduled(s_light_timer));
}

static void check_off(void) {
  pbl_test_assert_eq(s_backlight_brightness, 0);
  pbl_test_assert(!fake_work_is_scheduled(s_light_timer));
}

// Tests
///////////////////////////////////////////////////////////

static void prv_set_schedule(bool enabled, int sunrise_hour, int sunset_hour) {
  s_day_night_enabled = enabled;
  s_sunrise_minute = sunrise_hour * PBL_MIN_PER_HOUR;
  s_sunset_minute = sunset_hour * PBL_MIN_PER_HOUR;
  light_handle_color_prefs_changed();
}

static void prv_set_time_of_day(int hour, int minute) {
  fake_rtc_init(0, hour * PBL_SEC_PER_HOUR + minute * PBL_SEC_PER_MIN);
}

PBL_TEST_SETUP(light) {
  prv_set_time_of_day(12, 0);
  pbl_cron_init();
  light_init();
  light_allow(true);
  s_light_timer = light_test_get_timer();
  backlight_set_intensity(100);
  s_backlight_timeout_ms = 5000;
  s_light_time_ms = 15000;
  s_light_limit_ms = UINT32_MAX;
  s_backlight_enabled = true;
  s_mode_brightness = ModeBrightnessAuto;
  s_mode_allows_button_light = false;
  s_mode_allows_auto_light = true;
  s_backlight_color = 0;
  s_ambient_sensor_enabled = false;
  s_als_raw = 0;
  s_als_bleed = 0;
  s_als_suspend_count = 0;
  s_mode_curve = ModeCurveOff;
  s_max_scales = false;
  s_als_read_ret = 0;
  s_als_compensation_gain = 1;
  prv_set_schedule(false, 6, 18);
}

PBL_TEST_TEARDOWN(light) {
  light_set_smooth(false);
  light_set_fine_levels(false);
  s_can_dither = true;
  s_low_power = false;
  s_task = PebbleTask_Main;
  s_hw_levels = 0;
  s_backlight_brightness = 0;
  s_backlight_enabled = true;
  pbl_cron_deinit();
  fake_work_cleanup();
}

PBL_TEST(light, scales_getafix_presets_upward) {
  static const struct {
    uint8_t intensity;
    uint8_t scaled;
  } cases[] = {
    {0, 0}, {10, 3}, {25, 7}, {50, 13}, {100, 25},
  };

  for (size_t i = 0; i < PBL_ARRAY_SIZE(cases); i++) {
    s_backlight_intensity = cases[i].intensity;
    light_enable(true);
    pbl_test_assert_eq(s_backlight_brightness, cases[i].scaled);
    light_enable(false);
  }
}

PBL_TEST(light, button_press_and_release) {
  light_button_pressed();
  check_on();

  light_button_released();
  check_on_timed_and_consume();
}

PBL_TEST(light, light_enable_interaction) {
  light_enable_interaction(true);
  check_on_timed_and_consume();
}

PBL_TEST(light, ambient_gate_ignores_screen_compensation) {
  s_ambient_sensor_enabled = true;
  light_set_dark_threshold(150);
  // Dim room behind a black sensor region: compensation scales 100 up to 1200.
  s_als_raw = 100;
  s_als_compensation_gain = 12;

  pbl_test_assert_eq(light_get_ambient_lux(), 1200);
  pbl_test_assert_eq(light_get_ambient_gate_lux(), 100);
  light_enable_interaction(true);
  check_on_timed_and_consume();
}

PBL_TEST(light, ambient_read_error_is_not_cached_while_lit) {
  fake_rtc_set_ticks(1000);
  light_enable(true);

  // No sample available yet (e.g. the sensor's sampling is suspended)
  s_als_raw = 500;
  s_als_read_ret = -ENODATA;
  pbl_test_assert_eq(light_get_ambient_lux(), 0);

  // The next successful read must not be masked by a cached 0
  s_als_read_ret = 0;
  pbl_test_assert_eq(light_get_ambient_lux(), 500);
  pbl_test_assert_eq(light_get_ambient_gate_lux(), 500);

  light_enable(false);
}

PBL_TEST(light, ambient_gate_blocks_bright_room) {
  s_ambient_sensor_enabled = true;
  light_set_dark_threshold(150);
  s_als_raw = 200;

  light_enable_interaction(true);
  check_off();
}

PBL_TEST(light, cover_turns_off) {
  fake_rtc_set_ticks(1000);
  light_enable_interaction(true);
  check_on_timed();
  light_handle_cover();
  check_off();

  // The hand causes touches and movements
  light_touch_down();
  light_touch_moved();
  light_motion_wake();
  pbl_test_assert(!light_set_raised(true));
  light_touch_up();
  check_off();

  // A button still works, and a movement does later
  light_button_pressed();
  check_on();
  light_handle_cover();
  light_button_released();
  check_off();
  fake_rtc_set_ticks(1000 + 2 * PBL_TICK_HZ);
  light_motion_wake();
  check_on_timed_and_consume();
}

PBL_TEST(light, cover_ends_light_of_an_app) {
  light_enable(true);
  check_on();
  light_handle_cover();
  check_off();
}

PBL_TEST(light, light_enable) {
  light_enable(true);
  check_on();

  light_enable(true);
  check_on();

  light_enable(false);
  check_off();

  light_enable(true);
  check_on();
}

PBL_TEST(light, light_enable_plus_wrist_shake) {
  light_enable(true);
  check_on();

  light_enable_interaction(true);
  check_on();

  light_enable(false);
  check_off();

  light_enable_interaction(true);
  check_on_timed_and_consume();
}

PBL_TEST(light, light_enable_plus_button_pressed) {
  light_enable(true);
  check_on();

  light_button_pressed();
  check_on();

  light_button_released();
  check_on();

  light_enable(false);
  check_off();

  light_button_pressed();
  check_on();

  light_button_released();
  check_on_timed_and_consume();
}

PBL_TEST(light, button_press_during_fading) {
  light_button_pressed();
  check_on();

  light_button_released();
  check_on_timed_and_consume_partial();

  light_button_pressed();
  check_on();

  light_button_released();
  check_on_timed_and_consume();
}

PBL_TEST(light, toggle_disabled_while_button_pressed_turns_off_immediately) {
  light_button_pressed();
  check_on();

  light_toggle_enabled();
  pbl_test_assert(!backlight_is_enabled());
  check_off();

  light_button_released();
  check_off();
}

PBL_TEST(light, interaction_during_fading) {
  light_button_pressed();
  check_on();

  light_button_released();
  check_on_timed_and_consume_partial();

  light_enable_interaction(true);
  check_on_timed_and_consume();
}

static uint32_t prv_time_left_ms(void) {
  return pbl_ticks_to_ms(pbl_delayed_work_remaining(s_light_timer));
}

PBL_TEST(light, lowering_ends_the_light_of_a_raise) {
  light_set_raised(true);
  check_on_timed();
  light_set_raised(false);
  pbl_test_assert(s_backlight_brightness < get_expected_brightness());
}

PBL_TEST(light, lowering_shortens_the_light_of_a_button) {
  light_set_raised(true);
  light_button_pressed();
  light_button_released();
  pbl_test_assert_eq(prv_time_left_ms(), 15000);

  light_set_raised(false);
  pbl_test_assert_eq(prv_time_left_ms(), 5000);
  check_on_timed();

  // The next button gets all of its time again
  light_button_pressed();
  light_button_released();
  pbl_test_assert_eq(prv_time_left_ms(), 15000);
}

PBL_TEST(light, raise_time_ends_the_light_of_a_raise) {
  light_set_raised(true);
  check_on_timed();
  light_end_raise();
  pbl_test_assert(s_backlight_brightness < get_expected_brightness());
}

PBL_TEST(light, raise_time_keeps_the_light_of_a_button) {
  light_set_raised(true);
  light_button_pressed();
  light_button_released();
  light_end_raise();
  pbl_test_assert_eq(prv_time_left_ms(), 15000);
  check_on_timed_and_consume();
}

PBL_TEST(light, lowering_keeps_the_light_of_a_held_button) {
  light_set_raised(true);
  light_button_pressed();
  light_set_raised(false);
  check_on();
}

PBL_TEST(light, touch_down_and_up) {
  light_touch_down();
  check_on_timed();

  light_touch_up();
  check_on_timed_and_consume();
}

PBL_TEST(light, touch_hold_times_out) {
  // A resting contact (skin, bedding) must not keep the backlight on.
  light_touch_down();
  check_on_timed_and_consume();

  light_touch_up();
  check_off();
}

PBL_TEST(light, touch_move_restarts_timeout) {
  light_touch_down();
  check_on_timed_and_consume_partial();

  light_touch_moved();
  check_on_timed_and_consume();

  light_touch_moved();
  check_on_timed();

  light_touch_up();
  check_on_timed_and_consume();
}

PBL_TEST(light, touch_move_without_down_is_noop) {
  light_touch_moved();
  check_off();
}

PBL_TEST(light, button_held_during_touch_keeps_light_on) {
  light_touch_down();
  light_button_pressed();
  check_on();

  light_touch_up();
  check_on();

  light_button_released();
  check_on_timed_and_consume();
}

PBL_TEST(light, touch_down_is_coalesced) {
  // Repeated touch-downs take one reference; one touch-up fully releases it.
  light_touch_down();
  check_on_timed();

  light_touch_down();
  check_on_timed();

  light_touch_up();
  check_on_timed_and_consume();

  light_button_pressed();
  check_on();
  light_button_released();
  check_on_timed_and_consume();
}

PBL_TEST(light, touch_up_without_down_is_noop) {
  // A stray liftoff must not underflow the refcount or disturb the off state.
  light_touch_up();
  check_off();

  light_button_pressed();
  check_on();
  light_button_released();
  check_on_timed_and_consume();
}

PBL_TEST(light, touch_hold_released_on_app_teardown) {
  // App teardown must release the hold so the backlight times out, not stick on.
  light_touch_down();
  check_on_timed();

  light_touch_up();
  light_reset_user_controlled_by_task(PebbleTask_App);

  check_on_timed_and_consume();
}

PBL_TEST(light, touch_lit_period_is_tracked) {
  pbl_test_assert(!light_is_lit_by_touch());

  light_touch_down();
  pbl_test_assert(light_is_lit_by_touch());
  light_touch_up();
  pbl_test_assert(light_is_lit_by_touch());

  // A deliberate wake takes the lit period over from touch.
  light_enable_interaction(true);
  pbl_test_assert(!light_is_lit_by_touch());

  light_touch_down();
  light_touch_up();
  pbl_test_assert(light_is_lit_by_touch());

  light_button_pressed();
  pbl_test_assert(!light_is_lit_by_touch());
  light_button_released();
  check_on_timed_and_consume();

  pbl_test_assert(!light_is_lit_by_touch());
}

PBL_TEST(light, day_night_disabled_uses_default_color) {
  prv_set_time_of_day(23, 0);
  light_enable(true);
  pbl_test_assert_eq(s_backlight_color, s_day_color);
  pbl_test_assert_eq(pbl_cron_get_job_count(), 0);
}

PBL_TEST(light, day_night_picks_color_from_schedule) {
  prv_set_schedule(true, 6, 18);

  light_enable(true);
  pbl_test_assert_eq(s_backlight_color, s_day_color);
  light_enable(false);

  prv_set_time_of_day(23, 0);
  light_enable(true);
  pbl_test_assert_eq(s_backlight_color, s_night_color);
  light_enable(false);

  prv_set_time_of_day(5, 59);
  light_enable(true);
  pbl_test_assert_eq(s_backlight_color, s_night_color);
  light_enable(false);

  prv_set_time_of_day(6, 0);
  light_enable(true);
  pbl_test_assert_eq(s_backlight_color, s_day_color);
}

PBL_TEST(light, day_night_schedule_wraps_midnight) {
  prv_set_schedule(true, 22, 4);

  prv_set_time_of_day(2, 0);
  light_enable(true);
  pbl_test_assert_eq(s_backlight_color, s_day_color);
  light_enable(false);

  prv_set_time_of_day(12, 0);
  light_enable(true);
  pbl_test_assert_eq(s_backlight_color, s_night_color);
}

PBL_TEST(light, day_night_equal_times_disable_schedule) {
  prv_set_schedule(true, 6, 6);

  prv_set_time_of_day(23, 0);
  light_enable(true);
  pbl_test_assert_eq(s_backlight_color, s_day_color);
  pbl_test_assert_eq(pbl_cron_get_job_count(), 0);
}

PBL_TEST(light, day_night_schedules_cron_jobs) {
  prv_set_schedule(true, 6, 18);
  pbl_test_assert_eq(pbl_cron_get_job_count(), 2);

  prv_set_schedule(false, 6, 18);
  pbl_test_assert_eq(pbl_cron_get_job_count(), 0);
}

PBL_TEST(light, day_night_cron_retints_lit_backlight) {
  prv_set_schedule(true, 6, 18);
  light_enable(true);
  pbl_test_assert_eq(s_backlight_color, s_day_color);

  prv_set_time_of_day(18, 0);
  pbl_cron_wakeup();
  pbl_test_assert_eq(s_backlight_color, s_night_color);
  pbl_test_assert_eq(pbl_cron_get_job_count(), 2);

  fake_rtc_init(0, PBL_SEC_PER_DAY + 6 * PBL_SEC_PER_HOUR);
  pbl_cron_wakeup();
  pbl_test_assert_eq(s_backlight_color, s_day_color);
  pbl_test_assert_eq(pbl_cron_get_job_count(), 2);
}

PBL_TEST(light, day_night_clock_change_retints_lit_backlight) {
  prv_set_schedule(true, 6, 18);
  light_enable(true);
  pbl_test_assert_eq(s_backlight_color, s_day_color);

  prv_set_time_of_day(23, 0);
  light_handle_clock_change();
  pbl_test_assert_eq(s_backlight_color, s_night_color);
}

// Nothing lights the display in a dark mode, except for the app that may.
PBL_TEST(light, dark_mode_blocks_every_light) {
  s_mode_brightness = ModeBrightnessOff;
  light_button_pressed();
  pbl_test_assert(!light_is_on());
  light_button_released();
  light_enable_interaction(true);
  pbl_test_assert(!light_is_on());
  light_enable(true);
  pbl_test_assert(!light_is_on());
  light_enable(false);

  light_set_lit_in_dark_modes(true);
  light_enable_interaction(true);
  pbl_test_assert(light_is_on());
  pbl_test_assert_eq(light_get_current_brightness_percent(), 1);

  light_reset_user_controlled_by_task(PebbleTask_App);
  pbl_test_assert(!light_is_on());
  s_mode_brightness = ModeBrightnessAuto;
}

static void prv_expire_timers(void) {
  while (fake_work_is_scheduled(s_light_timer)) {
    fake_work_fire(s_light_timer);
  }
}

PBL_TEST(light, button_lights_theater_mode) {
  s_mode_brightness = ModeBrightnessOff;
  s_mode_allows_button_light = true;

  light_button_pressed();
  pbl_test_assert_eq(s_backlight_brightness, 1);
  light_button_released();
  pbl_test_assert_eq(s_backlight_brightness, 1);
  pbl_test_assert(fake_work_is_scheduled(s_light_timer));

  // A touch keeps the light on, and it still ends by itself
  light_touch_down();
  light_touch_up();
  pbl_test_assert_eq(s_backlight_brightness, 1);
  prv_expire_timers();
  check_off();
}

PBL_TEST(light, button_and_tap_use_the_time_of_the_mode) {
  s_light_time_ms = 30000;
  light_button_pressed();
  light_button_released();
  pbl_test_assert_eq(prv_time_left_ms(), 30000);
  light_enable(false);

  light_enable_interaction(true);
  pbl_test_assert_eq(prv_time_left_ms(), 30000);
  light_enable(false);

  // Notifications and movements keep the automatic one
  light_enable_interaction(false);
  pbl_test_assert_eq(prv_time_left_ms(), 5000);
}

PBL_TEST(light, low_power_shortens_every_timed_light) {
  s_light_limit_ms = 4000;
  light_enable_interaction(true);
  pbl_test_assert_eq(prv_time_left_ms(), 4000);
  light_enable(false);

  light_enable_interaction(false);
  pbl_test_assert_eq(prv_time_left_ms(), 4000);
}

PBL_TEST(light, only_buttons_light_theater_mode) {
  s_mode_brightness = ModeBrightnessOff;
  s_mode_allows_button_light = true;

  for (int i = 0; i < 2; i++) {
    light_touch_down();
    check_off();
    light_touch_up();
    light_enable_interaction(true);
    check_off();
    light_motion_wake();
    check_off();
    light_enable(true);
    check_off();
    light_enable(false);

    // The same once a button has lit the display
    light_button_pressed();
    light_button_released();
    prv_expire_timers();
    check_off();
  }
}

PBL_TEST(light, app_cannot_hold_the_light_in_theater_mode) {
  s_mode_brightness = ModeBrightnessOff;
  s_mode_allows_button_light = true;

  light_enable(true);
  light_button_pressed();
  light_button_released();
  pbl_test_assert(fake_work_is_scheduled(s_light_timer));
  light_enable(true);
  pbl_test_assert(fake_work_is_scheduled(s_light_timer));
  prv_expire_timers();
  check_off();
  light_enable(false);
}

PBL_TEST(light, app_waits_for_the_user_when_the_mode_blocks_it) {
  s_mode_allows_auto_light = false;
  light_enable_interaction(false);
  check_off();
  sys_light_enable(true);
  check_off();

  // Once the user lights the display, the app holds it
  light_button_pressed();
  light_button_released();
  pbl_test_assert(light_is_on());
  pbl_test_assert(!fake_work_is_scheduled(s_light_timer));
  sys_light_enable(false);
  check_off();

  light_enable_respect_settings(true);
  check_off();
  light_enable_respect_settings(false);

  // Alarms have their own setting
  light_enable(true);
  pbl_test_assert(light_is_on());
  light_enable(false);
}

PBL_TEST(light, mode_brightness_max_and_min) {
  s_mode_brightness = ModeBrightnessMax;
  light_enable_interaction(true);
  pbl_test_assert_eq(light_get_current_brightness_percent(), 100);
  s_mode_brightness = ModeBrightnessMin;
  light_enable_interaction(true);
  pbl_test_assert_eq(light_get_current_brightness_percent(), 1);
  s_mode_brightness = ModeBrightnessAuto;
}

PBL_TEST(light, mode_brightness_fixed) {
  s_mode_brightness = ModeBrightnessFixed + 40;
  light_enable_interaction(true);
  pbl_test_assert_eq(light_get_current_brightness_percent(), 40);
  s_mode_brightness = ModeBrightnessAuto;
}

PBL_TEST(light, preview_shows_until_cleared) {
  light_enable_interaction(true);
  light_set_preview(48);
  pbl_test_assert_eq(light_get_current_brightness_percent(), 48);
  light_set_preview(72);
  pbl_test_assert_eq(light_get_current_brightness_percent(), 72);
  light_set_preview(0);
  pbl_test_assert_eq(light_get_current_brightness_percent(), backlight_get_intensity());
  pbl_test_assert(fake_work_is_scheduled(s_light_timer));
}

PBL_TEST(light, preview_lights_a_dark_mode_until_the_app_ends) {
  s_mode_brightness = ModeBrightnessOff;
  light_set_preview(24);
  pbl_test_assert_eq(light_get_current_brightness_percent(), 24);
  light_reset_user_controlled_by_task(PebbleTask_App);
  pbl_test_assert(!light_is_on());
  s_mode_brightness = ModeBrightnessAuto;
}

PBL_TEST(light, light_that_nobody_chose_is_readable) {
  s_hw_levels = 16;
  light_set_fine_levels(true);
  s_mode_brightness = ModeBrightnessMin;
  light_enable_interaction(true);
  pbl_test_assert_eq(light_get_current_brightness_percent(), 7);
  s_mode_brightness = ModeBrightnessAuto;
  backlight_set_enabled(false);
  light_set_lit_in_dark_modes(true);
  light_enable_interaction(true);
  pbl_test_assert_eq(light_get_current_brightness_percent(), 7);
  // The slider shows a darker one
  light_set_preview(3);
  pbl_test_assert_eq(light_get_current_brightness_percent(), 3);
  light_set_preview(0);
  light_set_lit_in_dark_modes(false);
  backlight_set_enabled(true);
  light_set_fine_levels(false);
  s_hw_levels = 0;
}

PBL_TEST(light, app_lights_a_disabled_backlight) {
  backlight_set_enabled(false);
  light_enable_interaction(true);
  pbl_test_assert(!light_is_on());
  light_set_lit_in_dark_modes(true);
  light_enable_interaction(true);
  pbl_test_assert_eq(light_get_current_brightness_percent(), 1);
  light_set_lit_in_dark_modes(false);
  pbl_test_assert(!light_is_on());
  backlight_set_enabled(true);
}

PBL_TEST(light, preview_off_is_dark_until_cleared) {
  light_set_preview(48);
  pbl_test_assert(light_is_on());
  light_set_preview(LIGHT_PREVIEW_OFF);
  pbl_test_assert(!light_is_on());
  light_button_pressed();
  light_button_released();
  pbl_test_assert(!light_is_on());
  light_set_preview(24);
  pbl_test_assert_eq(light_get_current_brightness_percent(), 24);
  light_set_preview(LIGHT_PREVIEW_OFF);
  light_set_preview(0);
  light_button_pressed();
  pbl_test_assert(light_is_on());
  light_button_released();
}

PBL_TEST(light, levels_are_the_ones_of_the_hardware) {
  uint8_t levels[20];
  // 16 levels, of which the ceiling of 25% leaves 4
  s_hw_levels = 16;
  pbl_test_assert_eq(light_get_levels(levels, PBL_ARRAY_SIZE(levels)), 4);
  pbl_test_assert_eq(levels[0], 24);
  pbl_test_assert_eq(levels[1], 48);
  pbl_test_assert_eq(levels[2], 72);
  pbl_test_assert_eq(levels[3], 100);

  // 25 levels, more than asked for
  s_hw_levels = 0;
  pbl_test_assert_eq(light_get_levels(levels, PBL_ARRAY_SIZE(levels)), 20);
  pbl_test_assert_eq(levels[0], 5);
  pbl_test_assert_eq(levels[19], 100);
}

PBL_TEST(light, fine_levels) {
  uint8_t levels[LIGHT_MAX_FINE_LEVELS];
  s_hw_levels = 16;
  light_set_preview(100);
  s_dithered = 0;
  // Applied at once
  light_set_fine_levels(true);
  pbl_test_assert_eq(s_dithered, 2500);
  light_set_preview(7);
  pbl_test_assert_eq(s_dithered, 175);
  pbl_test_assert_eq(light_get_levels(levels, PBL_ARRAY_SIZE(levels)), PBL_ARRAY_SIZE(levels));
  pbl_test_assert_eq(levels[0], 3);
  pbl_test_assert_eq(levels[PBL_ARRAY_SIZE(levels) - 1], 100);
  for (size_t i = 0; i < PBL_ARRAY_SIZE(levels); i++) {
    pbl_test_assert(i == 0 || levels[i] > levels[i - 1]);
    pbl_test_assert_eq(light_get_output_percent(levels[i]), levels[i]);
  }
  pbl_test_assert_eq(light_get_output_percent(7), 7);
  pbl_test_assert_eq(light_get_hardware_levels(levels, PBL_ARRAY_SIZE(levels)), 4);
  for (size_t i = 0; i < 4; i++) {
    pbl_test_assert_eq(levels[i], (i + 1) * 25);
    pbl_test_assert_eq(light_get_output_percent(levels[i]), levels[i]);
  }

  light_set_fine_levels(false);
  s_dithered = 0;
  light_set_preview(48);
  pbl_test_assert_eq(s_dithered, 0);
  pbl_test_assert_eq(light_get_output_percent(48), 50);
  light_set_preview(0);
  s_hw_levels = 0;
}

PBL_TEST(light, auto_follows_the_curve_of_the_mode) {
  light_set_fine_levels(false);
  s_mode_curve = ModeCurveStandard;
  pbl_test_assert_eq(light_get_auto_intensity(DeviceModeNormal, 0), 20);
  pbl_test_assert_eq(light_get_auto_intensity(DeviceModeNormal, 125), 60);
  s_mode_curve = ModeCurveBright;
  pbl_test_assert_eq(light_get_auto_intensity(DeviceModeNormal, 125), 100);

  s_mode_curve = ModeCurveCustom;
  s_custom_curve = (LightCurve){
    .count = 2,
    .points = {{.lux = 0, .intensity = 40}, {.lux = 100, .intensity = 90}}
  };
  s_als_raw = 100;
  fake_rtc_set_ticks(100000);
  light_enable_interaction(true);
  pbl_test_assert_eq(light_get_current_brightness_percent(), 90);
  // The maximum cuts it, or scales all of it
  backlight_set_intensity(50);
  pbl_test_assert_eq(light_get_auto_intensity(DeviceModeNormal, 100), 50);
  pbl_test_assert_eq(light_get_auto_intensity(DeviceModeNormal, 0), 40);
  s_max_scales = true;
  pbl_test_assert_eq(light_get_auto_intensity(DeviceModeNormal, 100), 45);
  pbl_test_assert_eq(light_get_auto_intensity(DeviceModeNormal, 0), 20);
}

PBL_TEST(light, auto_is_readable_unless_a_darker_level_was_chosen) {
  s_hw_levels = 16;
  light_set_fine_levels(true);
  s_mode_curve = ModeCurveCustom;
  s_custom_curve = (LightCurve){.count = 1, .points = {{.lux = 100, .intensity = 10}}};
  pbl_test_assert_eq(light_get_auto_intensity(DeviceModeNormal, 0), 7);
  s_max_scales = true;
  backlight_set_intensity(20);
  pbl_test_assert_eq(light_get_auto_intensity(DeviceModeNormal, 100), 7);
  s_max_scales = false;
  s_custom_curve.points[0].intensity = 3;
  pbl_test_assert_eq(light_get_auto_intensity(DeviceModeNormal, 100), 3);
  backlight_set_intensity(4);
  s_custom_curve.points[0].intensity = 50;
  pbl_test_assert_eq(light_get_auto_intensity(DeviceModeNormal, 100), 4);
  light_set_fine_levels(false);
  s_hw_levels = 0;
}

static void prv_wait_ms(uint32_t ms) {
  fake_rtc_increment_ticks(pbl_ms_to_ticks(ms) + 1);
}

PBL_TEST(light, live_ambient_leaves_out_the_backlight) {
  uint32_t lux = 0;
  fake_rtc_set_ticks(100000);
  s_als_raw = 100;
  s_als_bleed = 40;
  light_set_preview(50);
  pbl_test_assert(s_backlight_brightness > 0);
  pbl_test_assert_eq(s_als_suspend_count, 1);
  pbl_test_assert(!light_get_live_ambient(&lux));

  // Dark until the first reading, whatever is shown meanwhile
  light_set_live_ambient(true);
  pbl_test_assert_eq(s_als_suspend_count, 0);
  pbl_test_assert_eq(s_backlight_brightness, 0);
  light_set_preview(60);
  pbl_test_assert_eq(s_backlight_brightness, 0);
  pbl_test_assert(!light_get_live_ambient(&lux));
  prv_wait_ms(400);
  pbl_test_assert(light_get_live_ambient(&lux));
  pbl_test_assert_eq(lux, 100);
  pbl_test_assert(s_backlight_brightness > 0);
  pbl_test_assert_eq(s_als_suspend_count, 0);

  // Changes are seen with the light on
  prv_wait_ms(400);
  pbl_test_assert(light_get_live_ambient(&lux));
  pbl_test_assert_eq(lux, 100);
  s_als_raw = 130;
  pbl_test_assert(light_get_live_ambient(&lux));
  pbl_test_assert_eq(lux, 130);

  // Another brightness adds another amount
  light_set_preview(100);
  s_als_bleed = 90;
  pbl_test_assert(light_get_live_ambient(&lux));
  pbl_test_assert_eq(lux, 130);
  prv_wait_ms(400);
  light_get_live_ambient(&lux);
  pbl_test_assert_eq(lux, 130);
  s_als_raw = 0;
  light_get_live_ambient(&lux);
  pbl_test_assert_eq(lux, 0);

  light_set_live_ambient(false);
  pbl_test_assert_eq(s_als_suspend_count, 1);
  light_reset_user_controlled_by_task(PebbleTask_App);
}

PBL_TEST(light, live_ambient_ends_with_the_app) {
  fake_rtc_set_ticks(100000);
  light_set_preview(50);
  light_set_live_ambient(true);
  pbl_test_assert_eq(s_backlight_brightness, 0);
  light_reset_user_controlled_by_task(PebbleTask_App);
  pbl_test_assert(s_backlight_brightness > 0);
  pbl_test_assert_eq(s_als_suspend_count, 1);
}

PBL_TEST(light, low_levels_can_be_disabled) {
  uint8_t levels[LIGHT_MAX_FINE_LEVELS];
  s_hw_levels = 16;
  light_set_fine_levels(true);
  light_set_preview(3);
  pbl_test_assert_eq(s_dithered, 75);
  // Applied at once
  light_set_low_levels(false);
  pbl_test_assert_eq(s_dithered, 175);
  pbl_test_assert_eq(light_get_levels(levels, PBL_ARRAY_SIZE(levels)), LIGHT_MAX_FINE_LEVELS - 3);
  pbl_test_assert_eq(levels[0], 7);
  pbl_test_assert_eq(light_get_output_percent(3), 7);
  pbl_test_assert_eq(light_get_readable_intensity(), 7);
  light_set_preview(50);
  pbl_test_assert_eq(s_dithered, 1250);
  light_set_low_levels(true);
  light_set_preview(0);
  light_set_fine_levels(false);
  s_hw_levels = 0;
}

//! How long the lowest level of the last ramp stayed
static uint32_t s_lowest_ms;

//! Run the ramp to its end. Each step must go up, or down.
//! @return How long it took
static uint32_t prv_finish_ramp(const uint16_t *shown, bool up) {
  struct pbl_delayed_work *ramp = light_test_get_ramp_timer();
  uint32_t time_ms = 0;
  uint16_t previous = pbl_backlight_get_dithered_level(BACKLIGHT, *shown);
  s_lowest_ms = 0;
  while (fake_work_is_scheduled(ramp)) {
    time_ms += fake_work_timeout_ms(ramp);
    s_lowest_ms += fake_work_timeout_ms(ramp);
    fake_work_fire(ramp);
    const uint16_t level = pbl_backlight_get_dithered_level(BACKLIGHT, *shown);
    pbl_test_assert(up ? level >= previous : level <= previous);
    if (level != previous && level != 0U) {
      s_lowest_ms = 0;
    }
    previous = level;
  }
  return time_ms;
}

static void prv_start_smooth(void) {
  s_hw_levels = 16;
  light_set_fine_levels(true);
  light_set_smooth(true);
}

PBL_TEST(light, smooth_on_change_and_off) {
  prv_start_smooth();
  light_enable_interaction(true);
  pbl_test_assert(s_dithered > 0 && s_dithered < 2500);
  pbl_test_assert_eq(light_get_current_brightness_percent(), 100);
  pbl_test_assert(prv_finish_ramp(&s_dithered, true) <= 100);
  pbl_test_assert_eq(s_dithered, 2500);

  s_backlight_intensity = 20;
  light_enable_interaction(true);
  pbl_test_assert(s_dithered > 500);
  pbl_test_assert(prv_finish_ramp(&s_dithered, false) <= 200);
  pbl_test_assert_eq(s_dithered, 500);

  // A bit shorter from a dim level
  fake_work_fire(s_light_timer);
  pbl_test_assert(light_is_on());
  pbl_test_assert(prv_finish_ramp(&s_dithered, false) >= LIGHT_SMOOTH_OFF_MS / 2);
  pbl_test_assert_eq(s_dithered, 0);
  pbl_test_assert(!light_is_on());
  pbl_test_assert(!fake_work_is_scheduled(s_light_timer));
  pbl_test_assert_eq(s_als_suspend_count, 0);
}

PBL_TEST(light, smooth_ramp_goes_on_after_the_same_request) {
  prv_start_smooth();
  light_button_pressed();
  const uint16_t first = s_dithered;
  light_button_released();
  pbl_test_assert_eq(s_dithered, first);
  prv_finish_ramp(&s_dithered, true);
  pbl_test_assert_eq(s_dithered, 2500);
  pbl_test_assert(fake_work_is_scheduled(s_light_timer));
}

PBL_TEST(light, smooth_off_can_be_interrupted) {
  prv_start_smooth();
  light_enable_interaction(true);
  prv_finish_ramp(&s_dithered, true);
  fake_work_fire(s_light_timer);
  for (int i = 0; i < 30; i++) {
    fake_work_fire(light_test_get_ramp_timer());
  }
  const uint16_t dimmed = s_dithered;
  pbl_test_assert(dimmed < 2500);
  // From there, not from the dark
  light_button_pressed();
  pbl_test_assert(s_dithered >= dimmed);
  prv_finish_ramp(&s_dithered, true);
  pbl_test_assert_eq(s_dithered, 2500);
  pbl_test_assert(light_is_on());
  light_button_released();
}

PBL_TEST(light, smooth_without_fine_levels_ends_on_a_hardware_level) {
  s_hw_levels = 16;
  light_set_smooth(true);
  s_backlight_intensity = 30;
  s_dithered = 0;
  light_enable_interaction(true);
  // 30% shows as level 2 of 16
  pbl_test_assert(prv_finish_ramp(&s_dithered, true) <= 100);
  pbl_test_assert(s_dithered > 700 && s_dithered < 1250);
  pbl_test_assert_eq(s_backlight_brightness, 8);
  fake_work_fire(s_light_timer);
  prv_finish_ramp(&s_dithered, false);
  pbl_test_assert_eq(s_backlight_brightness, 0);
  pbl_test_assert(!light_is_on());
}

PBL_TEST(light, smooth_without_dithering) {
  s_can_dither = false;
  light_set_smooth(true);
  light_enable_interaction(true);
  pbl_test_assert(s_backlight_brightness > 0 && s_backlight_brightness < 25);
  while (fake_work_is_scheduled(light_test_get_ramp_timer())) {
    fake_work_fire(light_test_get_ramp_timer());
  }
  check_on_timed();
}

PBL_TEST(light, smooth_leaves_out_covering_and_apps_and_low_power) {
  prv_start_smooth();
  light_enable_interaction(true);
  light_handle_cover();
  pbl_test_assert_eq(s_dithered, 0);
  pbl_test_assert(!light_is_on());
  pbl_test_assert(!fake_work_is_scheduled(light_test_get_ramp_timer()));

  // Apps may blink the light
  s_task = PebbleTask_App;
  sys_light_enable(true);
  prv_finish_ramp(&s_dithered, true);
  sys_light_enable(false);
  pbl_test_assert_eq(s_dithered, 0);

  // The system does not
  s_task = PebbleTask_Main;
  light_enable(true);
  prv_finish_ramp(&s_dithered, true);
  light_enable(false);
  pbl_test_assert(s_dithered > 0);
  prv_finish_ramp(&s_dithered, false);
  pbl_test_assert_eq(s_dithered, 0);

  light_allow(false);
  light_allow(true);
  s_low_power = true;
  light_button_pressed();
  pbl_test_assert_eq(s_dithered, 2500);
  light_button_released();
}

PBL_TEST(light, live_ambient_ends_a_smooth_off) {
  prv_start_smooth();
  light_enable_interaction(true);
  prv_finish_ramp(&s_dithered, true);
  fake_work_fire(s_light_timer);
  light_set_live_ambient(true);
  pbl_test_assert_eq(s_dithered, 0);
  pbl_test_assert(!light_is_on());
  light_set_live_ambient(false);
}

PBL_TEST(light, smooth_off_starts_earlier) {
  prv_start_smooth();
  light_enable_interaction(true);
  pbl_test_assert_eq(fake_work_timeout_ms(s_light_timer), 15000 - LIGHT_SMOOTH_OFF_MS / 2);
  // Lowered: the time of automatic light
  light_set_raised(false);
  pbl_test_assert_eq(fake_work_timeout_ms(s_light_timer), 5000 - LIGHT_SMOOTH_OFF_MS / 2);
  light_enable(false);
  prv_finish_ramp(&s_dithered, false);

  // Never more than half of a short time
  s_light_limit_ms = 1000;
  light_enable_interaction(true);
  pbl_test_assert_eq(fake_work_timeout_ms(s_light_timer), 500);

  s_low_power = true;
  light_enable_interaction(true);
  pbl_test_assert_eq(fake_work_timeout_ms(s_light_timer), 1000);
}

PBL_TEST(light, smooth_off_does_not_stay_at_the_lowest_level) {
  static const uint8_t s_intensities[] = {100, 50, 20, 7, 3};
  prv_start_smooth();
  for (int low = 1; low >= 0; low--) {
    light_set_low_levels(low);
    for (size_t i = 0; i < PBL_ARRAY_SIZE(s_intensities); i++) {
      s_backlight_intensity = s_intensities[i];
      light_enable_interaction(true);
      // Lit by the first step
      pbl_test_assert(s_dithered > 0);
      prv_finish_ramp(&s_dithered, true);
      fake_work_fire(s_light_timer);
      const uint32_t time_ms = prv_finish_ramp(&s_dithered, false);
      pbl_test_assert(time_ms <= LIGHT_SMOOTH_OFF_MS);
      pbl_test_assert(s_lowest_ms <= 120);
      pbl_test_assert(!light_is_on());
    }
  }
  light_set_low_levels(true);
}
