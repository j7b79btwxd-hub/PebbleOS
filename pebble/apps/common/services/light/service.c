/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <string.h>

#include <pbl/drivers/als.h>
#include <pbl/drivers/backlight.h>

#include <pebble/services/awake.h>
#include <pebble/services/clock.h>
#include <pebble/services/device_mode.h>
#include <pebble/services/light.h>
#include <pebble/services/light_level.h>
#ifdef CONFIG_BACKLIGHT_HAS_COLOR
#include <pbl/drivers/backlight.h>
#endif
#include "als_screen_compensation.h"

#include <pbl/analytics/analytics.h>
#include <pbl/cron/cron.h>
#include <pbl/kernel/mutex.h>
#include <pbl/kernel/syscall.h>
#include <pbl/kernel/time.h>
#include <pbl/kernel/work.h>
#include <pbl/logging/logging.h>
#include <pbl/util/math.h>
#include <pbl/util/size.h>
#include <pbl/util/units.h>

#include <pebble/core/low_power.h>
#include <pebble/core/pebble_tasks.h>
#include <pebble/services/time.h>

PBL_LOG_MODULE_DEFINE(service_light, CONFIG_SERVICE_LIGHT_LOG_LEVEL);

PBL_WIRE_USER_CHANNEL_DEFINE(backlight_chan);

typedef enum {
  LIGHT_STATE_ON = 1,        // backlight on, no timeouts
  LIGHT_STATE_ON_TIMED = 2,  // backlight on, will start fading after a period
  LIGHT_STATE_ON_FADING = 3, // backlight in the process of fading out
  LIGHT_STATE_OFF = 4,       // backlight off; idle state
} BacklightState;

// the time duration of a fade out from full intensity
const uint32_t LIGHT_FADE_TIME_MS = 500;
// upper bound on fade-out steps
#define LIGHT_FADE_MAX_STEPS 20U
const uint8_t LIGHT_FADE_STEPS = LIGHT_FADE_MAX_STEPS;

/*
 *              ^
 *              |
 *     LIGHT_ON |            +---------------------------------+
 *              |           /                                   \
 *              |          /                                     \
 *              |         /                                       \
 *              |        /                                         \
 *              |       /                                           \
 *  LIGHT_ON/2  |      /+                                           +\
 *              |     / |                                           | \
 *              |    /  |                                           |  \
 *              |   /   |                                           |   \
 *              |  /    |                                           |    \
 *              | /     |                                           |     \
 *              |/      |                                           |      \
 *    LIGHT_OFF +-------|-------------------------------------------|--------->
 *                      |                                           |
 *                      |<----------------------------------------->|
 *                          Integrate over this range for the mean
 */

//! The current state of the backlight (example: ON/ON_TIMED/ON_FADING).
static BacklightState s_light_state;

//! The brightness of the display in a range between 0 and 100
static uint8_t s_current_brightness;

//! Timer to count down from the LIGHT_STATE_ON_TIMED state.
static void light_timer_callback(struct pbl_work *work);
static PBL_DELAYED_WORK_DEFINE(s_timer, light_timer_callback);

//! Change the brightness gradually
static bool s_smooth;
#define SMOOTH_ON_MS     100U
#define SMOOTH_CHANGE_MS 200U
#define SMOOTH_OFF_MS    1000U
#define SMOOTH_STEP_MS   20U
//! Turning off is shorter from a dim level, which has few levels below it to show
#define SMOOTH_MAX_LEVEL_MS 60U

//! Brightness to reach, the current one unless a ramp is running
static uint8_t s_target_brightness;

//! Gradual change to s_target_brightness. The ends are light outputs, see prv_get_output().
static struct {
  uint16_t from;
  uint16_t to;
  uint16_t output; //!< shown now
  uint16_t step;
  uint16_t num_steps; //!< 0 if not running
} s_ramp;
static void prv_ramp_callback(struct pbl_work *work);
static PBL_DELAYED_WORK_DEFINE(s_ramp_timer, prv_ramp_callback);

//! Refcount of the number of buttons that are currently pushed
static int s_num_buttons_down;

//! The current app is forcing the light on and off, don't muck with it.
static bool s_user_controlled_state;
// True when the last light-up came from a button or touch (manual timeout)
static bool s_user_lit;
// The watch is held up to be read, which keeps the light on
static bool s_raised;
//! The app may light the display even in a mode that keeps it dark, or with the backlight disabled
static bool s_lit_in_dark_modes;

//! Intensity to show whatever the settings are, 0 for none
static uint8_t s_preview;

//! Show levels between and below the ones of the hardware
static bool s_fine_levels;
//! A button turned the light on, which some dark modes allow
static bool s_button_lit;
//! Show the fine levels below FINE_READABLE_INTENSITY
static bool s_low_levels = true;
//! The fine levels below may be too dark to read or flicker
#define FINE_READABLE_INTENSITY 7U
static PebbleTask s_user_controlled_task;

//! Until then, neither a touch nor a movement lights the display, as a hand covered it
static uint64_t s_covered_until;
#define COVER_HOLDOFF_MS 1500

//! True while a touch is holding the backlight on. Lets app teardown release a
//! touch whose liftoff was never delivered. Main-only.
static bool s_touch_holding;

//! True while the current lit period was last started or refreshed by touch
//! contact rather than a button, wake gesture or app request.
static bool s_touch_lit;

#ifdef CONFIG_BACKLIGHT_HAS_COLOR
//! The app's requested backlight tint. Valid only when s_app_rgb_override_valid
//! is true; otherwise the LED uses the user default (white).
static uint32_t s_app_rgb_override;
static bool s_app_rgb_override_valid;

//! Count of active modal preempts (notifications, etc.) that temporarily
//! mask any app RGB override. The app's override stays stored; only while
//! this refcount is non-zero is the LED driven to the system color.
//! When the refcount returns to zero, the override (if any) is re-applied.
static uint8_t s_color_preempt_refcount;

static struct pbl_cron_job s_sunrise_job;
static struct pbl_cron_job s_sunset_job;
#endif

//! For temporary disabling backlight (ie: low power mode)
static bool s_backlight_allowed = false;

//! Descending fade-out ladder: intensities that each land on a distinct
//! hardware backlight level (built once when the fade begins)
static uint8_t s_fade_levels[LIGHT_FADE_MAX_STEPS];
static uint8_t s_fade_level_count = 0;
static uint8_t s_fade_level_idx = 0;

//! Dwell time per fade rung, paced so a fade from full intensity takes
//! LIGHT_FADE_TIME_MS
static uint32_t s_fade_step_ms = 0;

//! Mutex to guard all the above state. We have a pattern of taking the lock in the public functions
//! and assuming it's already taken in the prv_ functions.
static PBL_MUTEX_DEFINE(s_mutex);

//! Analytics: Track time-weighted average intensity
static uint64_t s_intensity_time_product_sum;  // Sum of (intensity_pct × time_ms)
static uint64_t s_last_intensity_sample_ticks; // Timestamp of last sample
static uint8_t s_last_sampled_intensity_pct;   // Last intensity percentage sampled
static uint32_t s_total_on_time_ms;            // Total backlight on time tracked internally

#ifdef CONFIG_ALS
//! Ambient light level below which the backlight turns on, in lux
static uint32_t s_dark_threshold;

//! Short-lived cache so back-to-back ALS consumers in the same wake path
//! (prv_light_allowed → prv_backlight_get_intensity, plus a button release
//! that follows the press within the TTL) skip the ~200 ms I2C poll.
static uint32_t s_als_cached_level;
//! Same sample without screen compensation; see prv_get_als_gate_level().
static uint32_t s_als_cached_gate_level;
static uint64_t s_als_cached_ticks;       // 0 = invalid
#define ALS_CACHE_TTL_TICKS (PBL_TICK_HZ) // 1 second

//! Event-gated continuous ALS:
//!
//! Wake-related entry points call prv_als_prime_for_interaction(), which (if
//! not already primed) takes a single pbl_als_prime() refcount and
//! starts a release timer for ALS_PRIME_HOLDOFF_MS. Each subsequent wake-y
//! call rearms the timer. When it eventually fires, we drop the prime so the
//! sensor goes back to idle.
//!
//! While primed, the W1160 runs in continuous mode: ALS reads collapse to a
//! plain register read once one IT has elapsed, and the cache hits more often
//! because reads are cheap enough that callers don't gate on them. The
//! holdoff is sized to cover typical multi-wake patterns ("raise wrist, lower,
//! raise again a few seconds later") so we keep sampling across them rather
//! than re-paying the first-IT wait per wake.
static void prv_als_prime_release_callback(struct pbl_work *work);
static PBL_DELAYED_WORK_DEFINE(s_als_prime_release_timer, prv_als_prime_release_callback);
static bool s_als_primed;
#define ALS_PRIME_HOLDOFF_MS (5000)

//! The sensor is suspended while the display is lit, except for a live reading
static bool s_als_suspended;

//! Live reading of the ambient light with the display lit. The backlight adds to what the sensor
//! sees, so a reading in the dark gives the level, and changes at a constant brightness update it.
static struct {
  bool on;
  bool dark; //!< the light is held off for a reading
  bool has_level;
  bool has_baseline;      //!< there is a reading at the current brightness
  uint32_t level;         //!< corrected ambient level, last known
  uint32_t dark_level;    //!< the same, when the baseline was read
  uint32_t baseline;      //!< raw reading, with what the backlight adds
  uint64_t changed_ticks; //!< when the brightness last changed
} s_live;
//! A sample that started before a change of brightness is over after this time
#define LIVE_SETTLE_MS (350)
#endif

#if defined(CONFIG_DYNAMIC_BACKLIGHT) && defined(CONFIG_SHELL_PREFS)
//! Lux level at which the dynamic backlight ramp reaches the user's max
//! intensity, per mode. Deliberately decoupled from the dark threshold that
//! gates backlight wakes: ramps topping out past it just stay dimmer.
static uint32_t prv_curve_full_lux(ModeCurve curve) {
  switch (curve) {
    case ModeCurveBright:
      return 125;
    case ModeCurveDim:
      return 500;
    case ModeCurveStandard:
    default:
      return 250;
  }
}

//! Intensity floor at 0 lux, per mode. Distinct floors keep the modes
//! visually distinguishable in a dark room, where the ramp contributes
//! nothing.
static uint8_t prv_curve_floor_intensity(ModeCurve curve) {
  // Fine levels go darker
  switch (curve) {
    case ModeCurveBright:
      return s_fine_levels ? 18 : 30;
    case ModeCurveDim:
      return s_fine_levels ? 7 : 10;
    case ModeCurveStandard:
    default:
      return s_fine_levels ? 10 : 20;
  }
}

//! Linear ramp from the floor at 0 lux to 100% at the full lux level
static uint8_t prv_ramp(ModeCurve curve, uint32_t lux) {
  const uint32_t floor_intensity = prv_curve_floor_intensity(curve);
  const uint32_t full_lux = prv_curve_full_lux(curve);
  return (uint8_t)(floor_intensity + (100U - floor_intensity) * PBL_MIN(lux, full_lux) / full_lux);
}

//! @param min Not darker than this, unless the maximum is
static uint8_t prv_apply_max(uint8_t intensity, uint8_t max, uint8_t min) {
  const uint8_t scaled =
      backlight_max_scales() ? PBL_DIV_ROUND_UP(intensity * max, 100U) : intensity;
  return PBL_MIN(PBL_MAX(scaled, min), max);
}

static uint8_t prv_standard_ramp(uint32_t lux) {
  return prv_ramp(ModeCurveStandard, lux);
}
#endif

static void prv_change_state(BacklightState new_state);

//! The intensity to show when the low levels may be disabled
static uint8_t prv_fine_intensity(uint8_t intensity) {
  return (intensity == 0U || s_low_levels) ? intensity
                                           : PBL_MAX(intensity, FINE_READABLE_INTENSITY);
}

#ifdef CONFIG_ALS
//! Timer callback: holdoff expired, drop the prime so the W1160 stops
//! integrating in the background. Runs on the high priority work queue.
static void prv_als_prime_release_callback(struct pbl_work *work) {
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  if (s_als_primed) {
    s_als_primed = false;
    pbl_als_release(ALS);
  }
  pbl_mutex_unlock(&s_mutex);
}

//! Open or extend an "interaction window" during which the W1160 is held in
//! continuous-sampling mode. Call from any wake-event-y entry point before
//! consulting ALS. Caller must hold s_mutex.
static void prv_als_prime_for_interaction(void) {
  if (!s_als_primed) {
    if (s_current_brightness == 0) {
      s_als_cached_ticks = 0;
    }
    s_als_primed = true;
    pbl_als_prime(ALS);
  }
  pbl_delayed_work_reschedule(&pbl_sys_workq_high, &s_als_prime_release_timer,
                              PBL_MSEC(ALS_PRIME_HOLDOFF_MS));
}

static void prv_als_set_suspended(bool suspended) {
  if (suspended == s_als_suspended) {
    return;
  }
  s_als_suspended = suspended;
  if (suspended) {
    pbl_als_suspend(ALS);
  } else {
    pbl_als_resume(ALS);
  }
}

static void prv_als_sample(void) {
  uint64_t now = pbl_uptime_ticks();
  const bool cache_valid =
      s_als_cached_ticks != 0 &&
      (s_current_brightness > 0 || (now - s_als_cached_ticks) < ALS_CACHE_TTL_TICKS);
  if (cache_valid) {
    return;
  }
  uint32_t raw = 0U;

  // A failed read keeps the last good reading instead of caching 0.
  if (pbl_als_read(ALS, &raw) != 0) {
    return;
  }
  uint32_t level = raw;
#if defined(CONFIG_ALS_SCREEN_COMPENSATION) && defined(CONFIG_SHELL_PREFS)
  // The ALS sits under the display; correct the reading for the transmittance
  // of the pixels in front of the sensor. Done once at ingest so every consumer
  // but the wake gate sees a screen-corrected value, and the cache below
  // throttles the framebuffer scan to at most once per TTL.
  level = als_compensation_correct(raw);
#endif
  // Convert to lux (identity on boards without coefficients) so thresholds
  // and the backlight ramp operate in device-independent units.
  s_als_cached_level = pbl_als_to_lux(ALS, level);
  s_als_cached_gate_level = pbl_als_to_lux(ALS, raw);
  s_als_cached_ticks = now;
}

static uint32_t prv_get_als_level(void) {
  prv_als_sample();
  return s_als_cached_level;
}

//! Level the wake gate compares against the dark threshold. Compensation only
//! ever raises a reading, and an over-estimate refuses a wake the user needs,
//! so the gate uses the uncompensated value: dark screen content can at worst
//! let the backlight on in a lit room, never keep it off in a dim one.
static uint32_t prv_get_als_gate_level(void) {
  prv_als_sample();
  return s_als_cached_gate_level;
}
#else
static void prv_als_prime_for_interaction(void) {
}

static uint32_t prv_get_als_level(void) {
  return 0U;
}

static uint32_t prv_get_als_gate_level(void) {
  return 0U;
}
#endif

uint32_t light_get_ambient_lux(void) {
  return prv_get_als_level();
}

uint32_t light_get_ambient_gate_lux(void) {
  return prv_get_als_gate_level();
}

bool light_can_set_fine_levels(void) {
#ifdef CONFIG_BACKLIGHT
  return pbl_backlight_can_dither(BACKLIGHT);
#else
  return false;
#endif
}

void light_set_dark_threshold(uint32_t threshold) {
#ifdef CONFIG_ALS
  s_dark_threshold = threshold;
#endif
}

AmbientLightLevel light_level_to_enum(uint32_t lux) {
#ifdef CONFIG_ALS
  const uint32_t delta = CONFIG_SERVICE_LIGHT_DARK_THRESHOLD_DELTA;

  if (!pbl_als_is_ready(ALS)) {
    return AmbientLightLevelUnknown;
  }

  if (lux < (s_dark_threshold - delta)) {
    return AmbientLightLevelVeryDark;
  } else if (lux < s_dark_threshold) {
    return AmbientLightLevelDark;
  } else if (lux < (s_dark_threshold + delta)) {
    return AmbientLightLevelLight;
  } else {
    return AmbientLightLevelVeryLight;
  }
#else
  return AmbientLightLevelUnknown;
#endif
}

static bool prv_als_is_light(void) {
#ifdef CONFIG_ALS
  return prv_get_als_gate_level() > s_dark_threshold;
#else
  return false;
#endif
}

static void light_timer_callback(struct pbl_work *work) {
  // Outside of the lock, as it asks another service
  const bool wakes = device_mode_wakes_on_motion();
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  if (s_raised && wakes && s_light_state == LIGHT_STATE_ON_TIMED) {
    // Still held up: from here on it is the raise that keeps the light on
    s_user_lit = false;
    prv_change_state(LIGHT_STATE_ON_TIMED);
  } else {
    prv_change_state(LIGHT_STATE_ON_FADING);
  }
  pbl_mutex_unlock(&s_mutex);
}

uint8_t light_get_auto_intensity(DeviceMode mode, uint32_t lux) {
  const uint8_t max = backlight_get_intensity();
#if defined(CONFIG_DYNAMIC_BACKLIGHT) && defined(CONFIG_SHELL_PREFS)
  // prv_light_allowed() independently rejects wakes above the dark threshold
  const LightCurve *custom;
  const ModeCurve curve = device_mode_get_curve(mode, &custom);
  if (curve == ModeCurveCustom) {
    uint8_t min = light_get_readable_intensity();
    for (uint8_t i = 0; i < custom->count; i++) {
      min = PBL_MIN(min, custom->points[i].intensity);
    }
    return prv_apply_max(light_curve_get_intensity(custom, lux, prv_standard_ramp), max, min);
  }
  if (curve != ModeCurveOff) {
    return prv_apply_max(prv_ramp(curve, lux), max, light_get_readable_intensity());
  }
#endif
  return max;
}

static uint8_t prv_get_user_intensity(void) {
  // low_power_mode backlight intensity (25% of max brightness)
  const uint8_t backlight_low_power_intensity = 25;

  if (low_power_is_active()) {
    return backlight_low_power_intensity;
  }

  const DeviceMode mode = device_mode_get();
  const LightCurve *custom;
  // Reading the sensor takes time
  const bool needs_lux = (device_mode_get_curve(mode, &custom) != ModeCurveOff);
  return light_get_auto_intensity(mode, needs_lux ? prv_get_als_level() : 0U);
}

uint8_t light_get_readable_intensity(void) {
  return s_fine_levels ? FINE_READABLE_INTENSITY : 1U;
}

static uint8_t prv_backlight_get_intensity(void) {
  const ModeBrightness brightness = device_mode_get_brightness();
  uint8_t fixed = (s_preview == LIGHT_PREVIEW_OFF) ? 0U : s_preview;
  if (fixed == 0U && brightness > ModeBrightnessFixed) {
    fixed = (uint8_t)(brightness - ModeBrightnessFixed);
  }
  if (fixed == 0U && s_lit_in_dark_modes && !backlight_is_enabled()) {
    return light_get_readable_intensity();
  }
  if (fixed != 0U) {
    return low_power_is_active() ? PBL_MIN(fixed, prv_get_user_intensity()) : fixed;
  }
  switch (brightness) {
    case ModeBrightnessMax:
      return low_power_is_active() ? prv_get_user_intensity() : 100;
    case ModeBrightnessMin:
    case ModeBrightnessOff: // lit on request only
      return light_get_readable_intensity();
    default:
      return prv_get_user_intensity();
  }
}

//! The mode keeps the display dark, whatever asks for light
static bool prv_mode_is_dark(void) {
  if (s_preview != 0U) {
    return s_preview == LIGHT_PREVIEW_OFF;
  }
  return !s_lit_in_dark_modes && device_mode_get_brightness() == ModeBrightnessOff;
}

//! A button may light the display in a dark mode, but only for the timeout
static bool prv_button_lights_dark_mode(void) {
  return s_button_lit && device_mode_allows_button_light();
}

static void prv_update_intensity_analytics(uint8_t new_intensity_pct) {
  uint64_t now_ticks = pbl_uptime_ticks();

  // Calculate time delta in ms since last sample
  if (s_last_intensity_sample_ticks > 0) {
    uint32_t time_delta_ms = ((now_ticks - s_last_intensity_sample_ticks) * 1000) / PBL_TICK_HZ;

    // Accumulate intensity × time for weighted average calculation
    // Use last sampled intensity for the period that just elapsed
    s_intensity_time_product_sum += (uint64_t)s_last_sampled_intensity_pct * time_delta_ms;

    // Track total on-time when intensity is above zero
    if (s_last_sampled_intensity_pct > 0) {
      s_total_on_time_ms += time_delta_ms;
    }
  }

  // Update tracking variables
  s_last_intensity_sample_ticks = now_ticks;
  s_last_sampled_intensity_pct = new_intensity_pct;
}

#ifdef CONFIG_BACKLIGHT_HAS_COLOR
static bool prv_day_night_schedule_valid(void) {
  const uint16_t sunrise = backlight_get_sunrise_minute();
  const uint16_t sunset = backlight_get_sunset_minute();

  return backlight_day_night_color_is_enabled() && sunrise < PBL_MIN_PER_DAY &&
         sunset < PBL_MIN_PER_DAY && sunrise != sunset;
}

static bool prv_is_daytime(const struct pbl_tm *now) {
  const uint16_t minute = now->tm_hour * PBL_MIN_PER_HOUR + now->tm_min;
  const uint16_t sunrise = backlight_get_sunrise_minute();
  const uint16_t sunset = backlight_get_sunset_minute();

  if (sunrise < sunset) {
    return minute >= sunrise && minute < sunset;
  }
  return minute >= sunrise || minute < sunset;
}

//! LED color to drive when no app has set an override: the user's day color,
//! or the night color while the day/night schedule says so.
static uint32_t prv_get_system_color(void) {
  if (!prv_day_night_schedule_valid()) {
    return backlight_get_default_color();
  }

  struct pbl_tm now;
  clock_get_time_tm(&now);
  return prv_is_daytime(&now) ? backlight_get_default_color() : backlight_get_night_color();
}

static int prv_apply_rgb_color(void) {
  const bool preempted = (s_color_preempt_refcount > 0);
  const uint32_t color =
      (preempted || !s_app_rgb_override_valid) ? prv_get_system_color() : s_app_rgb_override;
  return pbl_backlight_set_color(BACKLIGHT, color);
}

static void prv_apply_system_color_locked(void) {
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  if (s_light_state != LIGHT_STATE_OFF) {
    prv_apply_rgb_color();
  }
  pbl_mutex_unlock(&s_mutex);
}

static void prv_day_night_cron_callback(struct pbl_cron_job *job, void *data) {
  prv_apply_system_color_locked();
  pbl_cron_job_schedule(job);
}

static void prv_schedule_daily_job(struct pbl_cron_job *job, uint16_t minute_of_day) {
  *job = (struct pbl_cron_job){
    .cb = prv_day_night_cron_callback,
    .minute = minute_of_day % PBL_MIN_PER_HOUR,
    .hour = minute_of_day / PBL_MIN_PER_HOUR,
    .mday = PBL_CRON_MDAY_ANY,
    .month = PBL_CRON_MONTH_ANY,
  };
  pbl_cron_job_schedule(job);
}

void light_handle_color_prefs_changed(void) {
  pbl_cron_job_unschedule(&s_sunrise_job);
  pbl_cron_job_unschedule(&s_sunset_job);
  if (prv_day_night_schedule_valid()) {
    prv_schedule_daily_job(&s_sunrise_job, backlight_get_sunrise_minute());
    prv_schedule_daily_job(&s_sunset_job, backlight_get_sunset_minute());
  }
  prv_apply_system_color_locked();
}

void light_handle_clock_change(void) {
  prv_apply_system_color_locked();
}
#endif

//! Light that an intensity gives, in hundredths of a percent of what the hardware can do.
//! The levels of the hardware are rounded up, so it can be more than the intensity asks for.
static uint16_t prv_get_output(uint8_t intensity) {
  const uint16_t scaled = intensity * (uint16_t)CONFIG_SERVICE_LIGHT_BACKLIGHT_ON_PERCENT;
#ifdef CONFIG_BACKLIGHT
  if (s_fine_levels) {
    return prv_fine_intensity(intensity) * (uint16_t)CONFIG_SERVICE_LIGHT_BACKLIGHT_ON_PERCENT;
  }
  if (pbl_backlight_can_dither(BACKLIGHT)) {
    const uint32_t level = pbl_backlight_get_level(BACKLIGHT, PBL_DIV_ROUND_UP(scaled, 100U));
    return (uint16_t)(level * PBL_BACKLIGHT_DITHERED_MAX /
                      pbl_backlight_get_level(BACKLIGHT, PBL_BACKLIGHT_BRIGHTNESS_MAX));
  }
#endif
  return scaled;
}

#ifdef CONFIG_BACKLIGHT
//! Show a step of a ramp, with levels in between even if they are disabled otherwise
static int prv_show_output(uint16_t output) {
  if (!pbl_backlight_can_dither(BACKLIGHT)) {
    return pbl_backlight_set_brightness(BACKLIGHT, (uint8_t)PBL_DIV_ROUND_UP(output, 100U));
  }
  const uint16_t min = prv_fine_intensity(1U) * (uint16_t)CONFIG_SERVICE_LIGHT_BACKLIGHT_ON_PERCENT;
  return pbl_backlight_set_dithered(BACKLIGHT, PBL_MAX(output, min));
}
#endif

//! What the backlight shows for a step of a ramp. Steps with the same one look the same.
static uint16_t prv_get_shown_level(uint16_t output) {
#ifdef CONFIG_BACKLIGHT
  if (pbl_backlight_can_dither(BACKLIGHT)) {
    return pbl_backlight_get_dithered_level(BACKLIGHT, output);
  }
#endif
  return PBL_DIV_ROUND_UP(output, 100U);
}

//! The brightest output that shows as the lowest level
static uint16_t prv_get_lowest_output(void) {
  uint16_t output = prv_fine_intensity(1U) * (uint16_t)CONFIG_SERVICE_LIGHT_BACKLIGHT_ON_PERCENT;
#ifdef CONFIG_BACKLIGHT
  if (!pbl_backlight_can_dither(BACKLIGHT)) {
    output = 1U;
  }
#endif
  const uint16_t lowest = prv_get_shown_level(output);
  while (output < PBL_BACKLIGHT_DITHERED_MAX && prv_get_shown_level(output + 1U) == lowest) {
    output++;
  }
  return output;
}

//! Use prv_set_brightness() or prv_ramp_to() instead, which end a running ramp
static void prv_change_brightness(uint8_t new_brightness) {
  // Scale the 0-100% to the maximum value allowed in hardware
  uint8_t scaled_brightness =
      PBL_DIV_ROUND_UP(new_brightness * (uint16_t)CONFIG_SERVICE_LIGHT_BACKLIGHT_ON_PERCENT, 100U);

  // Bleed-through gate around backlight 0↔on edges: while the LED is
  // illuminating the cover glass, the W1160 photodiode would latch
  // contaminated readings even though our cache pins to the pre-on value.
  // Suspending stops integration entirely, so the chip preserves the last
  // clean DATA_ALS until we resume. No-op while not primed (driver
  // composes suspend with the prime refcount).
  const bool turning_on = (s_current_brightness == 0U) && (new_brightness > 0U);
#ifdef CONFIG_ALS
  const bool turning_off = (s_current_brightness > 0U) && (new_brightness == 0U);
#endif

  if (new_brightness == 0U) {
    PBL_ANALYTICS_TIMER_STOP(backlight_on_time_ms);
  } else {
    PBL_ANALYTICS_TIMER_START(backlight_on_time_ms);
  }

  prv_update_intensity_analytics(scaled_brightness);

#ifdef CONFIG_ALS
  if (turning_on && !s_live.on) {
    prv_als_set_suspended(true);
  }
#endif
#ifdef CONFIG_BACKLIGHT
  int ret;
  if (s_ramp.num_steps != 0U) {
    ret = prv_show_output(s_ramp.output);
  } else if (s_fine_levels) {
    ret = pbl_backlight_set_dithered(
        BACKLIGHT,
        prv_fine_intensity(new_brightness) * (uint16_t)CONFIG_SERVICE_LIGHT_BACKLIGHT_ON_PERCENT);
  } else {
    ret = pbl_backlight_set_brightness(BACKLIGHT, scaled_brightness);
  }
#else
  int ret = 0;
#endif
#ifdef CONFIG_ALS
  if (turning_off) {
    prv_als_set_suspended(false);
  }
  if (new_brightness != s_current_brightness) {
    s_live.has_baseline = false;
    s_live.changed_ticks = pbl_uptime_ticks();
  }
#endif
  s_current_brightness = new_brightness;

#ifdef CONFIG_BACKLIGHT_HAS_COLOR
  // pbl_backlight_set_brightness() re-applies the last RGB color at the new
  // intensity; follow up with the app override (or default white) so the
  // LED reflects the current color request for this state change.
  const int color_ret = prv_apply_rgb_color();
  if (ret == 0) {
    ret = color_ret;
  }
#endif

  // Only when turning on, not on every step of a fade
  if (turning_on && ret != 0) {
    PBL_LOG_WRN("Could not turn the backlight on (%d)", ret);
  }
}

//! Change the brightness at once
static void prv_set_brightness(uint8_t brightness) {
  pbl_delayed_work_cancel(&s_ramp_timer);
  s_ramp.num_steps = 0;
  s_target_brightness = brightness;
  prv_change_brightness(brightness);
}

static uint32_t prv_isqrt(uint32_t value) {
  uint32_t root = 0;
  for (uint32_t bit = 1U << 15; bit != 0U; bit >>= 1) {
    if ((root + bit) * (root + bit) <= value) {
      root += bit;
    }
  }
  return root;
}

//! Output at a step of the ramp. The eye sees dim light change more, so its root changes evenly.
static uint16_t prv_get_ramp_output(void) {
  const uint32_t from = prv_isqrt(s_ramp.from * 100U);
  const uint32_t to = prv_isqrt(s_ramp.to * 100U);
  const uint32_t root =
      (from * (s_ramp.num_steps - s_ramp.step) + to * s_ramp.step) / s_ramp.num_steps;
  return (uint16_t)PBL_MAX(root * root / 100U, 1U);
}

static void prv_ramp_step(void) {
  s_ramp.step++;
  if (s_ramp.step >= s_ramp.num_steps) {
    prv_set_brightness(s_target_brightness);
    if (s_light_state == LIGHT_STATE_ON_FADING) {
      prv_change_state(LIGHT_STATE_OFF);
    }
    return;
  }
  const uint16_t previous = (s_ramp.step == 1U) ? s_ramp.from : s_ramp.output;
  s_ramp.output = prv_get_ramp_output();
  if (s_current_brightness == 0U ||
      prv_get_shown_level(s_ramp.output) != prv_get_shown_level(previous)) {
    const uint32_t brightness =
        PBL_DIV_ROUND_UP(s_ramp.output, CONFIG_SERVICE_LIGHT_BACKLIGHT_ON_PERCENT);
    prv_change_brightness((uint8_t)PBL_MIN(brightness, 100U));
  }
  pbl_delayed_work_reschedule(&pbl_sys_workq_high, &s_ramp_timer, PBL_MSEC(SMOOTH_STEP_MS));
}

static void prv_ramp_callback(struct pbl_work *work) {
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  // It may have ended while this waited for the lock
  if (s_ramp.num_steps != 0U) {
    prv_ramp_step();
  }
  pbl_mutex_unlock(&s_mutex);
}

static bool prv_is_smooth(void) {
  return s_smooth && !device_mode_is_low_power() && !low_power_is_active();
}

//! Change the brightness gradually, from what is shown now
static void prv_ramp_to(uint8_t brightness, uint32_t duration_ms) {
  s_ramp.from = (s_ramp.num_steps != 0U) ? s_ramp.output : prv_get_output(s_current_brightness);
  s_ramp.to = prv_get_output(brightness);
  // Not down to zero, or the lowest level would stay for a large part of the ramp
  const uint16_t lowest = prv_get_lowest_output();
  s_ramp.from = PBL_MAX(s_ramp.from, lowest);
  s_ramp.to = PBL_MAX(s_ramp.to, lowest);
  if (brightness == 0U) {
    const uint32_t levels = prv_get_shown_level(s_ramp.from) - prv_get_shown_level(lowest) + 1U;
    duration_ms = PBL_MIN(duration_ms, levels * SMOOTH_MAX_LEVEL_MS);
  }
  s_ramp.step = 0;
  s_ramp.num_steps = (uint16_t)(duration_ms / SMOOTH_STEP_MS);
  s_target_brightness = brightness;
  prv_ramp_step();
}

//! Hardware backlight level a given intensity would produce.
static uint16_t prv_hw_level(uint8_t intensity, bool fine) {
#ifdef CONFIG_BACKLIGHT
  if (fine) {
    intensity = prv_fine_intensity(intensity);
  }
  const uint16_t scaled = intensity * (uint16_t)CONFIG_SERVICE_LIGHT_BACKLIGHT_ON_PERCENT;
  return fine ? pbl_backlight_get_dithered_level(BACKLIGHT, scaled)
              : pbl_backlight_get_level(BACKLIGHT, PBL_DIV_ROUND_UP(scaled, 100U));
#else
  return 0U;
#endif
}

//! Build the descending ladder of intensities below `from` that each produce
//! a distinct hardware backlight level. On boards with continuous control
//! this is the classic LIGHT_FADE_STEPS-tick ramp; on quantized backlights
//! (e.g. the AW9364E's 16 codes) redundant steps collapse so every rung is a
//! visible change. `levels` must hold LIGHT_FADE_MAX_STEPS entries.
static uint8_t prv_build_fade_ladder(uint8_t from, uint8_t *levels) {
  if (from == 0U) {
    return 0U;
  }

  const uint8_t step = PBL_DIV_ROUND_UP(from, LIGHT_FADE_MAX_STEPS);
  uint8_t count = 0;
  uint16_t prev_hw = prv_hw_level(from, s_fine_levels);

  for (int16_t candidate = (int16_t)from - step; candidate > 0; candidate -= step) {
    const uint16_t hw = prv_hw_level((uint8_t)candidate, s_fine_levels);
    if (hw != prev_hw) {
      levels[count++] = (uint8_t)candidate;
      prev_hw = hw;
    }
  }
  return count;
}

//! Time before the light turns off. A gradual turn off starts earlier by half of its duration, as
//! it still gives light.
static uint32_t prv_get_on_time_ms(uint32_t time_ms) {
  time_ms = device_mode_limit_light_time_ms(time_ms);
  return prv_is_smooth() ? time_ms - PBL_MIN(SMOOTH_OFF_MS / 2U, time_ms / 2U) : time_ms;
}

//! For light that no button or touch asked for
static uint32_t prv_auto_time_ms(void) {
  return prv_get_on_time_ms(backlight_get_timeout_ms());
}

uint32_t light_get_on_time_ms(bool user_initiated) {
  return user_initiated ? prv_get_on_time_ms(device_mode_get_light_time_ms(device_mode_get()))
                        : prv_auto_time_ms();
}

static uint32_t prv_timed_duration_ms(void) {
  return light_get_on_time_ms(s_user_lit);
}

static void prv_change_state(BacklightState new_state) {
  BacklightState old_state = s_light_state;
  if ((new_state == LIGHT_STATE_ON || new_state == LIGHT_STATE_ON_TIMED) && prv_mode_is_dark()) {
    if (!prv_button_lights_dark_mode()) {
      new_state = prv_is_smooth() ? LIGHT_STATE_ON_FADING : LIGHT_STATE_OFF;
    } else if (s_num_buttons_down == 0) {
      // An app can't keep it on
      new_state = LIGHT_STATE_ON_TIMED;
    }
  }
  s_light_state = new_state;

  // Calculate the new brightness and reset any timers based on our state.
  uint8_t new_brightness = 0;
  bool instant = (new_state == LIGHT_STATE_OFF) || !prv_is_smooth();

  switch (new_state) {
    case LIGHT_STATE_ON:
      new_brightness = prv_backlight_get_intensity();
      pbl_delayed_work_cancel(&s_timer);
      break;
    case LIGHT_STATE_ON_TIMED:
      new_brightness = prv_backlight_get_intensity();

      // Schedule the timer to move us from the ON_TIMED state to the ON_FADING state
      pbl_delayed_work_reschedule(&pbl_sys_workq_high, &s_timer, PBL_MSEC(prv_timed_duration_ms()));
      break;
    case LIGHT_STATE_ON_FADING:
      if (prv_is_smooth()) {
        // The end of the ramp turns the state to off
        pbl_delayed_work_cancel(&s_timer);
        if (s_current_brightness == 0U) {
          s_light_state = LIGHT_STATE_OFF;
        }
        break;
      }
      // Build the fade ladder only when we first enter fading state. Pacing
      // is normalized to a full-intensity fade, so fades from dimmer levels
      // walk fewer rungs at the same rate and finish sooner.
      if (old_state != LIGHT_STATE_ON_FADING) {
        uint8_t scratch[LIGHT_FADE_MAX_STEPS];
        s_fade_step_ms = LIGHT_FADE_TIME_MS / (prv_build_fade_ladder(100U, scratch) + 1U);
        s_fade_level_count = prv_build_fade_ladder(s_current_brightness, s_fade_levels);
        s_fade_level_idx = 0;
      }

      if (s_fade_level_idx >= s_fade_level_count) {
        new_brightness = 0;
        s_light_state = LIGHT_STATE_OFF;
      } else {
        new_brightness = s_fade_levels[s_fade_level_idx++];

        // Reschedule the timer so we step down the brightness again.
        pbl_delayed_work_reschedule(&pbl_sys_workq_high, &s_timer, PBL_MSEC(s_fade_step_ms));
      }
      break;
    case LIGHT_STATE_OFF:
      new_brightness = 0;
      pbl_delayed_work_cancel(&s_timer);
      break;
  }

#ifdef CONFIG_ALS
  if (s_live.dark) {
    new_brightness = 0;
    instant = true;
  }
#endif

  if (s_light_state == LIGHT_STATE_OFF) {
    s_touch_lit = false;
    s_button_lit = false;
  }

  if (instant ? (s_current_brightness != new_brightness || s_ramp.num_steps != 0U)
              : (s_target_brightness != new_brightness)) {
    if (instant) {
      prv_set_brightness(new_brightness);
    } else if (new_state == LIGHT_STATE_ON_FADING) {
      prv_ramp_to(new_brightness, SMOOTH_OFF_MS);
    } else {
      const bool was_lit = (s_current_brightness > 0U) && (old_state != LIGHT_STATE_ON_FADING);
      prv_ramp_to(new_brightness, was_lit ? SMOOTH_CHANGE_MS : SMOOTH_ON_MS);
    }
  } else if (new_state == LIGHT_STATE_ON || new_state == LIGHT_STATE_ON_TIMED) {
    // A user-initiated wake with unchanged brightness would otherwise
    // short-circuit. Re-apply the driver state so the hardware is brought back
    // in sync if it has drifted from what the firmware believes.
#ifdef CONFIG_BACKLIGHT
    (void)pbl_backlight_refresh(BACKLIGHT);
#endif
  }

  // Notify subscribers when the backlight transitions between on and off.
  // Treat any non-OFF state as "on" so apps see a single edge per wake.
  const bool was_on = (old_state != LIGHT_STATE_OFF);
  const bool is_on = (s_light_state != LIGHT_STATE_OFF);
  if (was_on != is_on) {
    pbl_wire_publish(&backlight_chan, (void *)(uintptr_t)is_on);
  }
}

//! Turn the light off, gradually if the user wants it
static void prv_turn_off(void) {
  prv_change_state(prv_is_smooth() ? LIGHT_STATE_ON_FADING : LIGHT_STATE_OFF);
}

static bool prv_light_allowed(void) {
  if (!s_backlight_allowed) {
    return false;
  }

  if (!backlight_is_enabled()) {
    return s_lit_in_dark_modes;
  }

  // If the light is off and it's bright outside, don't allow the light to turn on
  // (we don't need it!). Grab the mutex here so that the timer state machine doesn't change
  // the light brightness while we're checking the ambient light levels.
  return !backlight_is_ambient_sensor_enabled() || s_current_brightness > 0 || !prv_als_is_light();
}

void light_init(void) {
#ifdef CONFIG_ALS
  s_dark_threshold = CONFIG_SERVICE_LIGHT_DARK_THRESHOLD;
#endif
  s_light_state = LIGHT_STATE_OFF;
  s_covered_until = 0;
  s_current_brightness = 0;
  s_target_brightness = 0;
  s_ramp.num_steps = 0;
  s_num_buttons_down = 0;
  s_user_controlled_state = false;
  s_touch_holding = false;
  s_touch_lit = false;
  s_preview = 0;
  s_button_lit = false;
  s_fade_level_count = 0;
  s_fade_level_idx = 0;

  // Initialize intensity analytics tracking
  s_intensity_time_product_sum = 0;
  s_last_intensity_sample_ticks = 0;
  s_last_sampled_intensity_pct = 0;
  s_total_on_time_ms = 0;

#ifdef CONFIG_ALS
  s_als_cached_level = 0;
  s_als_cached_ticks = 0;

  s_als_primed = false;
  s_als_suspended = false;
  s_live.on = false;
  s_live.dark = false;
#endif
}

static bool prv_is_covered(void) {
  return pbl_uptime_ticks() < s_covered_until;
}

static void prv_button_pressed(bool touch) {
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);

  s_touch_lit = touch;
  s_user_lit = true;
  s_num_buttons_down++;
  if (s_num_buttons_down > 4) {
    PBL_LOG_ERR("More buttons were pressed than have been released.");
    s_num_buttons_down = 0;
  }

  prv_als_prime_for_interaction();

  // set the state to be on; releasing buttons will start the timer counting down
  if (!(touch && prv_is_covered()) && prv_light_allowed()) {
    // A touch alone only lights for the timeout, so a resting contact can't keep it on
    s_button_lit |= !touch;
    const bool timed = touch && s_num_buttons_down == 1 && !s_user_controlled_state;
    prv_change_state(timed ? LIGHT_STATE_ON_TIMED : LIGHT_STATE_ON);
  }

  pbl_mutex_unlock(&s_mutex);
}

void light_button_pressed(void) {
  prv_button_pressed(false);
}

void light_button_released(void) {
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);

  s_num_buttons_down--;
  if (s_num_buttons_down < 0) {
    PBL_LOG_ERR("More buttons were released than have been pressed.");
    s_num_buttons_down = 0;
  }

  if (s_num_buttons_down == 0 && s_light_state == LIGHT_STATE_ON &&
      (!s_user_controlled_state || prv_mode_is_dark())) {
    // no more buttons pressed: wait for a bit and then start the fade-out timer
    prv_change_state(LIGHT_STATE_ON_TIMED);
  }

  pbl_mutex_unlock(&s_mutex);
}

void light_touch_down(void) {
  // Mirror a touch onto the button refcount, coalescing repeats to one ref.
  if (s_touch_holding) {
    return;
  }
  s_touch_holding = true;
  prv_button_pressed(true);
}

void light_touch_moved(void) {
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);

  if (s_touch_holding && s_num_buttons_down == 1 && !s_user_controlled_state &&
      s_light_state != LIGHT_STATE_ON && !prv_is_covered() && prv_light_allowed()) {
    prv_change_state(LIGHT_STATE_ON_TIMED);
  }

  pbl_mutex_unlock(&s_mutex);
}

void light_touch_up(void) {
  if (!s_touch_holding) {
    return;
  }
  s_touch_holding = false;
  light_button_released();
}

void light_handle_cover(void) {
  light_touch_up();
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  s_covered_until = pbl_uptime_ticks() + pbl_ms_to_ticks(COVER_HOLDOFF_MS);
  s_user_controlled_state = false;
  // Even with a button down, as the hand may rest on it
  prv_change_state(LIGHT_STATE_OFF);
  pbl_mutex_unlock(&s_mutex);
  awake_end();
}

static void prv_light_up(bool user_initiated) {
  // Also when the light stays off, e.g. in a bright room
  if (user_initiated) {
    awake_note_use();
  } else {
    awake_note_attention();
  }

  pbl_mutex_lock(&s_mutex, PBL_FOREVER);

  // Automatic light never cuts short the time that a button or touch gives
  if (!user_initiated && s_user_lit && s_light_state == LIGHT_STATE_ON_TIMED &&
      pbl_ticks_to_ms(pbl_delayed_work_remaining(&s_timer)) > prv_auto_time_ms()) {
    pbl_mutex_unlock(&s_mutex);
    return;
  }

  s_touch_lit = false;
  s_user_lit = user_initiated;

  // if some buttons are held or light_enable is asserted, do nothing
  if (s_num_buttons_down > 0 || s_light_state == LIGHT_STATE_ON) {
    pbl_mutex_unlock(&s_mutex);
    return;
  }

  prv_als_prime_for_interaction();

  if (prv_light_allowed()) {
    prv_change_state(LIGHT_STATE_ON_TIMED);
  }

  pbl_mutex_unlock(&s_mutex);
}

void light_enable_interaction(bool user_initiated) {
  // Some modes block automatic lighting; button and touch interaction still light the screen
  if (user_initiated || device_mode_allows_auto_light()) {
    prv_light_up(user_initiated);
  }
}

void light_enable_alert(void) {
  prv_light_up(false /* user_initiated */);
}

void light_motion_wake(void) {
  if (!prv_is_covered()) {
    prv_light_up(false /* user_initiated */);
  }
}

void light_set_lit_in_dark_modes(bool lit) {
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  s_lit_in_dark_modes = lit;
  if (!lit && s_light_state != LIGHT_STATE_OFF &&
      ((prv_mode_is_dark() && !prv_button_lights_dark_mode()) || !backlight_is_enabled())) {
    prv_turn_off();
  }
  pbl_mutex_unlock(&s_mutex);
}

void light_set_preview(uint8_t intensity) {
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  const bool changed = (s_preview != intensity);
  s_preview = intensity;
  if (intensity == LIGHT_PREVIEW_OFF) {
    if (s_light_state != LIGHT_STATE_OFF && !s_user_controlled_state) {
      prv_turn_off();
    }
  } else if (intensity != 0U) {
    if (s_backlight_allowed && !s_user_controlled_state) {
      s_touch_lit = false;
      s_user_lit = true;
      prv_change_state((s_num_buttons_down > 0) ? LIGHT_STATE_ON : LIGHT_STATE_ON_TIMED);
    }
  } else if (changed &&
             (s_light_state == LIGHT_STATE_ON || s_light_state == LIGHT_STATE_ON_TIMED)) {
    prv_change_state(s_light_state);
  }
  pbl_mutex_unlock(&s_mutex);
}

#ifdef CONFIG_ALS
static void prv_live_relight(void) {
  s_live.dark = false;
  if (s_light_state == LIGHT_STATE_ON || s_light_state == LIGHT_STATE_ON_TIMED) {
    prv_set_brightness(prv_backlight_get_intensity());
  }
}

static void prv_live_measure(void) {
  if (s_light_state == LIGHT_STATE_ON_FADING) {
    prv_change_state(LIGHT_STATE_OFF);
  }
  s_live.dark = true;
  if (s_current_brightness > 0U) {
    prv_set_brightness(0);
  } else {
    s_live.changed_ticks = pbl_uptime_ticks();
  }
}

static uint32_t prv_live_correct(uint32_t raw) {
#if defined(CONFIG_ALS_SCREEN_COMPENSATION) && defined(CONFIG_SHELL_PREFS)
  return als_compensation_correct(raw);
#else
  return raw;
#endif
}

static void prv_live_sample(void) {
  uint32_t raw;
  if (pbl_ticks_to_ms(pbl_uptime_ticks() - s_live.changed_ticks) < LIVE_SETTLE_MS ||
      pbl_als_read(ALS, &raw) != 0) {
    return;
  }
  if (s_current_brightness == 0U) {
    s_live.level = prv_live_correct(raw);
    s_live.has_level = true;
    if (s_live.dark) {
      prv_live_relight();
    }
  } else if (!s_live.has_baseline) {
    s_live.has_baseline = true;
    s_live.baseline = raw;
    s_live.dark_level = s_live.level;
  } else if (raw >= s_live.baseline) {
    s_live.level = s_live.dark_level + prv_live_correct(raw - s_live.baseline);
  } else {
    const uint32_t change = prv_live_correct(s_live.baseline - raw);
    s_live.level = s_live.dark_level - PBL_MIN(change, s_live.dark_level);
  }
}
#endif

void light_set_live_ambient(bool on) {
#ifdef CONFIG_ALS
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  if (on && !s_live.on) {
    pbl_als_prime(ALS);
    s_live.on = true;
    s_live.has_level = false;
    prv_als_set_suspended(false);
    prv_live_measure();
  } else if (!on && s_live.on) {
    s_live.on = false;
    if (s_live.has_level) {
      // The light stays on for now, with this level
      s_als_cached_level = pbl_als_to_lux(ALS, s_live.level);
    }
    if (s_live.dark) {
      prv_live_relight();
    }
    prv_als_set_suspended(s_current_brightness > 0U);
    pbl_als_release(ALS);
  }
  pbl_mutex_unlock(&s_mutex);
#endif
}

void light_measure_live_ambient(void) {
#ifdef CONFIG_ALS
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  if (s_live.on) {
    prv_live_measure();
  }
  pbl_mutex_unlock(&s_mutex);
#endif
}

bool light_get_live_ambient(uint32_t *lux) {
  bool valid = false;
#ifdef CONFIG_ALS
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  if (s_live.on) {
    prv_live_sample();
    valid = s_live.has_level && !s_live.dark;
    *lux = pbl_als_to_lux(ALS, s_live.level);
  }
  pbl_mutex_unlock(&s_mutex);
#endif
  return valid;
}

void light_set_fine_levels(bool enable) {
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  enable = enable && light_can_set_fine_levels();
  if (enable != s_fine_levels) {
    s_fine_levels = enable;
    if (s_current_brightness > 0U) {
      prv_change_brightness(s_current_brightness);
    }
  }
  pbl_mutex_unlock(&s_mutex);
}

void light_set_low_levels(bool enable) {
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  if (enable != s_low_levels) {
    s_low_levels = enable;
    if (s_current_brightness > 0U) {
      prv_change_brightness(s_current_brightness);
    }
  }
  pbl_mutex_unlock(&s_mutex);
}

void light_set_smooth(bool enable) {
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  s_smooth = enable;
  if (!enable && s_ramp.num_steps != 0U) {
    s_ramp.step = s_ramp.num_steps;
    prv_ramp_step();
  }
  pbl_mutex_unlock(&s_mutex);
}

uint8_t light_get_output_percent(uint8_t intensity) {
  const uint16_t max = prv_hw_level(100U, s_fine_levels);
  return max ? (uint8_t)((prv_hw_level(intensity, s_fine_levels) * 100U + max / 2U) / max) : 0U;
}

static void prv_spread_levels(uint8_t *levels, uint8_t count) {
  for (uint8_t i = 0; i < count; i++) {
    levels[i] = (uint8_t)((i + 1U) * 100U / count);
  }
}

uint8_t light_get_hardware_levels(uint8_t *levels, uint8_t max_levels) {
  uint8_t count = 0;
  for (uint8_t intensity = 1; intensity <= 100U; intensity++) {
    // The last intensity of each hardware level
    if (intensity == 100U ||
        prv_hw_level(intensity, false) != prv_hw_level(intensity + 1U, false)) {
      if (count == max_levels) {
        // More than asked for
        prv_spread_levels(levels, max_levels);
        return max_levels;
      }
      levels[count++] = intensity;
    }
  }
  if (s_fine_levels) {
    // The fine level at each of them
    prv_spread_levels(levels, count);
  }
  return count;
}

uint8_t light_get_levels(uint8_t *levels, uint8_t max_levels) {
  // Chosen by eye on a watch, all of them different levels of an AW9364E with a ceiling of 25%
  static const uint8_t s_fine[LIGHT_MAX_FINE_LEVELS] = {3,  4,  6,  7,  8,  10, 11, 13, 14,
                                                        15, 17, 18, 19, 21, 22, 24, 25, 28,
                                                        31, 33, 36, 39, 42, 44, 47, 50, 56,
                                                        61, 67, 75, 83, 92, 100};
  if (!s_fine_levels) {
    return light_get_hardware_levels(levels, PBL_MIN(max_levels, LIGHT_MAX_COARSE_LEVELS));
  }
  uint8_t count = 0;
  for (size_t i = 0; i < PBL_ARRAY_SIZE(s_fine); i++) {
    if (s_fine[i] != prv_fine_intensity(s_fine[i])) {
      continue;
    }
    if (count == max_levels) {
      prv_spread_levels(levels, max_levels);
      return max_levels;
    }
    levels[count++] = s_fine[i];
  }
  return count;
}

bool light_set_raised(bool raised) {
  if (!raised) {
    awake_set_raised(false);
  } else if (!prv_is_covered()) {
    prv_light_up(false /* user_initiated */);
    // After the light, which may have stayed off
    awake_set_raised(true);
  }
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  const bool lit = (s_light_state != LIGHT_STATE_OFF);
  s_raised = raised && lit;
  if (!raised && s_light_state == LIGHT_STATE_ON_TIMED) {
    if (!s_user_lit) {
      prv_change_state(LIGHT_STATE_ON_FADING);
    } else if (pbl_ticks_to_ms(pbl_delayed_work_remaining(&s_timer)) > prv_auto_time_ms()) {
      // No longer looked at: a button or touch only gets the automatic time from here on
      pbl_delayed_work_reschedule(&pbl_sys_workq_high, &s_timer, PBL_MSEC(prv_auto_time_ms()));
    }
  }
  pbl_mutex_unlock(&s_mutex);
  return lit;
}

void light_end_raise(void) {
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  s_raised = false;
  if (s_light_state == LIGHT_STATE_ON_TIMED && !s_user_lit) {
    prv_change_state(LIGHT_STATE_ON_FADING);
  }
  pbl_mutex_unlock(&s_mutex);
}

//! @param allowed False to only keep a display that is already lit
static void prv_enable(bool enable, bool allowed) {
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);

  s_touch_lit = false;

  // This function is a bit of a black sheep - it dives in and messes with the normal
  // flow of the state machine.
  // We don't actually use it, but it is now documented and used in the SDK, so
  // I am reluctant to chop it out.

  s_user_controlled_state = enable;
  s_user_controlled_task = pebble_task_get_current();

  if (enable) {
    if (allowed || s_light_state != LIGHT_STATE_OFF) {
      prv_change_state(LIGHT_STATE_ON);
    }
  } else if (s_num_buttons_down == 0) {
    // reset the state if someone calls light_enable(false);
    // (unless there are buttons pressed, then leave the backlight on)
    if (s_user_controlled_task == PebbleTask_Main) {
      prv_turn_off();
    } else {
      // Apps may blink the light
      prv_change_state(LIGHT_STATE_OFF);
    }
  }

  pbl_mutex_unlock(&s_mutex);
}

void light_enable(bool enable) {
  prv_enable(enable, true);
}

void light_enable_respect_settings(bool enable) {
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);

  s_touch_lit = false;

  s_user_controlled_state = enable;
  s_user_controlled_task = pebble_task_get_current();

  if (enable) {
    prv_als_prime_for_interaction();
    if (prv_light_allowed() &&
        (s_light_state != LIGHT_STATE_OFF || device_mode_allows_auto_light())) {
      prv_change_state(LIGHT_STATE_ON);
    }
  } else if (s_num_buttons_down == 0) {
    prv_change_state(LIGHT_STATE_OFF);
  }

  pbl_mutex_unlock(&s_mutex);
}

void light_reset_user_controlled_by_task(PebbleTask task) {
  if (task == PebbleTask_App) {
    light_set_live_ambient(false);
    light_set_preview(0);
    light_set_lit_in_dark_modes(false);
    device_mode_set_touch_in_low_power(false);
  }
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);

  if (s_user_controlled_state && s_user_controlled_task == task) {
    s_user_controlled_state = false;

    if (s_num_buttons_down == 0) {
      prv_turn_off();
    }
  }

  pbl_mutex_unlock(&s_mutex);
}

void light_set_color_rgb888(uint32_t rgb) {
#ifdef CONFIG_BACKLIGHT_HAS_COLOR
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  s_app_rgb_override = rgb & 0x00FFFFFF;
  s_app_rgb_override_valid = true;
  if (s_light_state != LIGHT_STATE_OFF) {
    prv_apply_rgb_color();
  }
  pbl_mutex_unlock(&s_mutex);
#else
  (void)rgb;
#endif
}

void light_set_system_color(void) {
#ifdef CONFIG_BACKLIGHT_HAS_COLOR
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  if (s_app_rgb_override_valid) {
    s_app_rgb_override_valid = false;
    if (s_light_state != LIGHT_STATE_OFF) {
      prv_apply_rgb_color();
    }
  }
  pbl_mutex_unlock(&s_mutex);
#endif
}

void light_system_color_request(void) {
#ifdef CONFIG_BACKLIGHT_HAS_COLOR
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  if (s_color_preempt_refcount < UINT8_MAX) {
    s_color_preempt_refcount++;
  }
  if (s_color_preempt_refcount == 1 && s_light_state != LIGHT_STATE_OFF) {
    prv_apply_rgb_color();
  }
  pbl_mutex_unlock(&s_mutex);
#endif
}

void light_system_color_release(void) {
#ifdef CONFIG_BACKLIGHT_HAS_COLOR
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  if (s_color_preempt_refcount > 0) {
    s_color_preempt_refcount--;
    if (s_color_preempt_refcount == 0 && s_light_state != LIGHT_STATE_OFF) {
      prv_apply_rgb_color();
    }
  }
  pbl_mutex_unlock(&s_mutex);
#endif
}

void light_reset_to_timed_mode(void) {
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);

  if (s_user_controlled_state) {
    s_user_controlled_state = false;
    prv_als_prime_for_interaction();
    if (prv_light_allowed()) {
      prv_change_state(LIGHT_STATE_ON_TIMED);
    }
  }

  pbl_mutex_unlock(&s_mutex);
}

void light_toggle_enabled(void) {
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);

  // Toggling the setting is the user's only escape hatch if some path left
  // s_user_controlled_state stuck on. Clear it here so a subsequent button
  // release will actually start the auto-off timer.
  s_user_controlled_state = false;

  backlight_set_enabled(!backlight_is_enabled());
  if (prv_light_allowed()) {
    prv_change_state(LIGHT_STATE_ON_TIMED);
  } else {
    prv_turn_off();
  }
  pbl_mutex_unlock(&s_mutex);
}

void light_toggle_ambient_sensor_enabled(void) {
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  s_user_controlled_state = false;
  backlight_set_ambient_sensor_enabled(!backlight_is_ambient_sensor_enabled());
  if (prv_light_allowed() && !prv_als_is_light()) {
    prv_change_state(LIGHT_STATE_ON_TIMED);
  } else {
    prv_turn_off();
    // TODO: when the backlight has timed off or you're toggling from no ambient
    // (always light on buttons) to ambient, it turns on and immediately off if it's
    // bright out.
  }
  pbl_mutex_unlock(&s_mutex);
}

void light_allow(bool allowed) {
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  if (s_backlight_allowed && !allowed) {
    prv_change_state(LIGHT_STATE_OFF);
  }
  s_backlight_allowed = allowed;
  pbl_mutex_unlock(&s_mutex);
}

PBL_SYSCALL(bool, sys_light_is_on) {
  return light_is_on();
}

PBL_SYSCALL(void, sys_light_enable_interaction) {
  light_enable_interaction(false);
}

PBL_SYSCALL(void, sys_light_enable, (VAL, bool, enable)) {
  prv_enable(enable, device_mode_allows_auto_light());
}

PBL_SYSCALL(void, sys_light_enable_respect_settings, (VAL, bool, enable)) {
  light_enable_respect_settings(enable);
}

PBL_SYSCALL(void, sys_light_reset_to_timed_mode) {
  light_reset_to_timed_mode();
}

PBL_SYSCALL(void, sys_light_set_color_rgb888, (VAL, uint32_t, rgb)) {
  light_set_color_rgb888(rgb);
}

PBL_SYSCALL(void, sys_light_set_system_color) {
  light_set_system_color();
}

extern BacklightBehaviour backlight_get_behaviour(void);

uint8_t light_get_current_brightness_percent(void) {
  return s_target_brightness;
}

bool light_is_on(void) {
  return s_light_state != LIGHT_STATE_OFF;
}

bool light_is_lit_by_touch(void) {
  return light_is_on() && s_touch_lit;
}

static void prv_collect_backlight_stats(void) {
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);

  // Capture one final sample to account for time since last brightness change
  prv_update_intensity_analytics(s_current_brightness);

  // Calculate time-weighted average intensity using internally tracked on-time
  uint32_t avg_intensity_pct = 0;
  if (s_total_on_time_ms > 0) {
    // Calculate weighted average: sum(intensity × time) / total_time
    avg_intensity_pct = s_intensity_time_product_sum / s_total_on_time_ms;
  }

  PBL_ANALYTICS_SET_UNSIGNED(backlight_avg_intensity_pct, avg_intensity_pct);

  // Reset accumulators for next period
  s_intensity_time_product_sum = 0;
  s_total_on_time_ms = 0;
  s_last_intensity_sample_ticks = pbl_uptime_ticks();

  pbl_mutex_unlock(&s_mutex);
}
PBL_ANALYTICS_COLLECTOR_DEFINE(prv_collect_backlight_stats);

#if UNITTEST
struct pbl_delayed_work *light_test_get_timer(void) {
  return &s_timer;
}

const uint32_t LIGHT_SMOOTH_OFF_MS = SMOOTH_OFF_MS;

struct pbl_delayed_work *light_test_get_ramp_timer(void) {
  return &s_ramp_timer;
}
#endif
