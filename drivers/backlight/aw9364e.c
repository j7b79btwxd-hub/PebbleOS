/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/devicetree.h>
#include <pbl/drivers/backlight/aw9364e.h>
#include <pbl/drivers/backlight/driver.h>
#include <pbl/drivers/gpio.h>
#include <pbl/kernel/delay.h>
#include <pbl/kernel/irq.h>
#include <pbl/kernel/timer.h>
#include <pbl/util/math.h>
#include <pbl/util/misc.h>

// AW9364E 1-wire dimming protocol implementation
// The AW9364E uses pulse counting for brightness control:
// - 1 pulse = 20mA (brightest)
// - 16 pulses = 1.25mA (dimmest)
// Timing: THI > 0.5us, 0.5us < TLO < 500us
// Shutdown: EN low for > 2.5ms
// The protocol is asymmetric: extra pulses step the current further down
// without a restart, but raising the current requires a full shutdown
// followed by a fresh pulse train.

#define AW9364E_TON_US      20U
#define AW9364E_THI_US      1U
#define AW9364E_TLO_US      1U
#define AW9364E_MAX_PULSES  16U
#define AW9364E_OFF_TIME_US 2600U

// Levels are in 18ths of a step. Dithering repeats a cycle of 9 ms (111 Hz): some time on a step,
// the rest on the next dimmer one. The LED keeps driving for most of the shutdown that raises the
// current again, so the shutdown takes the last 3 ms, on the dimmer step. Below the dimmest step,
// the cycle is that step for a while, then a shutdown that lasts for the rest.
#define UNITS_PER_STEP     18U
#define UNITS_PER_MS       2U
#define DITHER_CYCLE_MS    9U
#define DITHER_RESTART_MS  3U
#define DITHER_MAX_HIGH_MS (DITHER_CYCLE_MS - DITHER_RESTART_MS)
#define MAX_LEVEL          (AW9364E_MAX_PULSES * UNITS_PER_STEP)
//! No time on the dimmest step but the 2.5 ms of the shutdown
#define MIN_DITHERED_LEVEL 5U
#define MAX_BELOW_STEP     15U

static_assert(DITHER_CYCLE_MS * UNITS_PER_MS == UNITS_PER_STEP, "a full cycle is a step");
static_assert(DITHER_RESTART_MS * 1000U >= AW9364E_OFF_TIME_US, "the chip has time to shut down");

static const struct pbl_backlight_aw9364e *prv_get(const struct pbl_backlight *bl) {
  return PBL_CONTAINER_OF(bl, const struct pbl_backlight_aw9364e, backlight);
}

//! Emit dimming pulses. A low period stretched past 500us puts the chip in
//! undefined territory (past 2.5ms it shuts down), so the train runs with
//! the scheduler and most interrupts masked; worst case is ~55us.
static void prv_send_pulses(const struct pbl_backlight_aw9364e *dev, uint8_t count,
                            bool from_shutdown) {
  pbl_irq_lock();
  for (uint8_t i = 0U; i < count; i++) {
    (void)pbl_gpio_set(&dev->enable, false);
    pbl_busy_wait_us(AW9364E_TLO_US);
    (void)pbl_gpio_set(&dev->enable, true);
    pbl_busy_wait_us((from_shutdown && i == 0U) ? AW9364E_TON_US : AW9364E_THI_US);
  }
  pbl_irq_unlock();
}

static void prv_start_phase(struct pbl_backlight_aw9364e_state *state,
                            enum pbl_backlight_aw9364e_phase phase, uint32_t ms) {
  state->phase = phase;
  pbl_timer_start(&state->timer, PBL_MSEC(ms));
}

static bool prv_is_below_steps(uint16_t level) {
  return level < UNITS_PER_STEP;
}

// Time of a cycle on the brighter step, 0 for a level that is a step by itself
static uint32_t prv_high_ms(uint16_t level) {
  return (prv_is_below_steps(level) ? level - MIN_DITHERED_LEVEL : level % UNITS_PER_STEP) /
         UNITS_PER_MS;
}

// Pulses for the brighter of the two steps
static uint8_t prv_high_pulses(uint16_t level) {
  return (uint8_t)(AW9364E_MAX_PULSES + 1U - PBL_DIV_ROUND_UP(level, UNITS_PER_STEP));
}

static void prv_dither_restart(const struct pbl_backlight_aw9364e *dev, uint32_t ms) {
  (void)pbl_gpio_set(&dev->enable, false);
  prv_start_phase(dev->state, PBL_BACKLIGHT_AW9364E_RESTART, ms);
}

// The brighter step is done
static void prv_dither_end_high(const struct pbl_backlight_aw9364e *dev) {
  struct pbl_backlight_aw9364e_state *state = dev->state;
  const uint32_t high_ms = prv_high_ms(state->level);

  if (prv_is_below_steps(state->level)) {
    prv_dither_restart(dev, DITHER_CYCLE_MS - high_ms);
    return;
  }

  prv_send_pulses(dev, 1U, false);
  state->pulse_count++;
  if (high_ms < DITHER_MAX_HIGH_MS) {
    prv_start_phase(state, PBL_BACKLIGHT_AW9364E_LOW, DITHER_MAX_HIGH_MS - high_ms);
  } else {
    prv_dither_restart(dev, DITHER_RESTART_MS);
  }
}

// The brighter step is latched
static void prv_dither_start_high(const struct pbl_backlight_aw9364e *dev) {
  const uint32_t high_ms = prv_high_ms(dev->state->level);

  if (high_ms != 0U) {
    prv_start_phase(dev->state, PBL_BACKLIGHT_AW9364E_HIGH, high_ms);
  } else {
    prv_dither_end_high(dev);
  }
}

static void prv_dither_timer(struct pbl_timer *timer) {
  struct pbl_backlight_aw9364e_state *state =
      PBL_CONTAINER_OF(timer, struct pbl_backlight_aw9364e_state, timer);
  const struct pbl_backlight_aw9364e *dev = state->dev;

  switch (state->phase) {
    case PBL_BACKLIGHT_AW9364E_HIGH:
      prv_dither_end_high(dev);
      break;
    case PBL_BACKLIGHT_AW9364E_LOW:
      prv_dither_restart(dev, DITHER_RESTART_MS);
      break;
    case PBL_BACKLIGHT_AW9364E_RESTART:
      state->pulse_count = prv_high_pulses(state->level);
      prv_send_pulses(dev, state->pulse_count, true);
      prv_dither_start_high(dev);
      break;
    case PBL_BACKLIGHT_AW9364E_STEADY:
      break;
  }
}

static int prv_init(const struct pbl_backlight *bl) {
  const struct pbl_backlight_aw9364e *dev = prv_get(bl);

  dev->state->dev = dev;
  pbl_timer_init(&dev->state->timer, prv_dither_timer);
  return pbl_gpio_configure(&dev->enable, PBL_GPIO_OUTPUT);
}

static uint8_t prv_get_level(const struct pbl_backlight *bl, uint8_t brightness) {
  return PBL_DIV_ROUND_UP(brightness * AW9364E_MAX_PULSES, PBL_BACKLIGHT_BRIGHTNESS_MAX);
}

// 0 = off, otherwise the level closest to the brightness
static uint16_t prv_get_dithered_level(const struct pbl_backlight *bl, uint16_t brightness) {
  if (brightness == 0U) {
    return 0U;
  }

  const uint32_t max = PBL_BACKLIGHT_DITHERED_MAX;
  const uint16_t units = (uint16_t)((brightness * MAX_LEVEL + max / 2U) / max);
  if (units <= MAX_BELOW_STEP + 1U) {
    // Odd ones only
    return PBL_CLAMP(units | 1U, MIN_DITHERED_LEVEL, MAX_BELOW_STEP);
  }

  const uint16_t step = units - units % UNITS_PER_STEP;
  const uint16_t between = units - step;
  const uint16_t max_between = DITHER_MAX_HIGH_MS * UNITS_PER_MS;
  if (step == 0U || between > (max_between + UNITS_PER_STEP) / 2U) {
    return step + UNITS_PER_STEP;
  }
  return step + PBL_MIN(between - between % UNITS_PER_MS, max_between);
}

// Latch a pulse count: 1 is the brightest, 16 the dimmest
static void prv_set_pulse_count(const struct pbl_backlight_aw9364e *dev, uint8_t pulse_count) {
  struct pbl_backlight_aw9364e_state *state = dev->state;

  if (pulse_count == state->pulse_count) {
    return;
  }

  if (state->pulse_count != 0U && pulse_count > state->pulse_count) {
    // Dimming: step down from the latched level, no blackout.
    prv_send_pulses(dev, pulse_count - state->pulse_count, false);
  } else {
    // Turning on or brightening: full shutdown, then re-train from scratch.
    (void)pbl_gpio_set(&dev->enable, false);
    pbl_busy_wait_us(AW9364E_OFF_TIME_US);
    prv_send_pulses(dev, pulse_count, true);
  }
  state->pulse_count = pulse_count;
}

static void prv_set_level(const struct pbl_backlight_aw9364e *dev, uint16_t level) {
  struct pbl_backlight_aw9364e_state *state = dev->state;

  if (level == state->level) {
    return;
  }

  // Nothing else drives the line once the timer is stopped
  pbl_timer_stop(&state->timer);
  const bool restarting = (state->phase == PBL_BACKLIGHT_AW9364E_RESTART);
  state->phase = PBL_BACKLIGHT_AW9364E_STEADY;
  state->level = level;

  if (level == 0U) {
    // The LED keeps driving until EN has been low for 2.5ms. Wait that out so
    // the backlight is dark on return; the light service resumes the ALS right
    // after this and would otherwise integrate the LED tail.
    (void)pbl_gpio_set(&dev->enable, false);
    pbl_busy_wait_us(AW9364E_OFF_TIME_US);
    state->pulse_count = 0U;
    return;
  }

  if (restarting) {
    // The chip may have shut down already
    state->pulse_count = 0U;
  }
  prv_set_pulse_count(dev, prv_high_pulses(level));
  if (level % UNITS_PER_STEP != 0U) {
    prv_dither_start_high(dev);
  }
}

static int prv_set_brightness(const struct pbl_backlight *bl, uint8_t brightness) {
  prv_set_level(prv_get(bl), prv_get_level(bl, brightness) * UNITS_PER_STEP);
  return 0;
}

static int prv_set_dithered(const struct pbl_backlight *bl, uint16_t brightness) {
  prv_set_level(prv_get(bl), prv_get_dithered_level(bl, brightness));
  return 0;
}

// No refresh: re-applying the state needs a 2.5ms shutdown, which would
// visibly blink the backlight on every wake with unchanged brightness.
const struct pbl_backlight_ops pbl_backlight_aw9364e_ops = {
  .init = prv_init,
  .set_brightness = prv_set_brightness,
  .get_level = prv_get_level,
  .set_dithered = prv_set_dithered,
  .get_dithered_level = prv_get_dithered_level,
};

#include PBL_DT_INSTANCES(awinic_aw9364e)
