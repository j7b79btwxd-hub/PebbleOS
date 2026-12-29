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

// Dithering shows a step for one or two thirds of a cycle, and the next dimmer one for the rest.
// The LED keeps driving for most of the shutdown that raises the current again, so the shutdown
// takes the last third, on the dimmer step. 9 ms is 111 Hz.
#define DITHER_THIRDS   3U
#define DITHER_THIRD_MS 3U
#define MIN_LEVEL       DITHER_THIRDS
#define MAX_LEVEL       (AW9364E_MAX_PULSES * DITHER_THIRDS)

static_assert(DITHER_THIRD_MS * 1000U >= AW9364E_OFF_TIME_US, "the chip has time to shut down");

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
                            enum pbl_backlight_aw9364e_phase phase, uint8_t thirds) {
  state->phase = phase;
  pbl_timer_start(&state->timer, PBL_MSEC(thirds * DITHER_THIRD_MS));
}

// Thirds of a cycle on the brighter step, 0 for a level that is a step by itself
static uint8_t prv_high_thirds(const struct pbl_backlight_aw9364e_state *state) {
  return state->level % DITHER_THIRDS;
}

static void prv_dither_restart(const struct pbl_backlight_aw9364e *dev) {
  (void)pbl_gpio_set(&dev->enable, false);
  prv_start_phase(dev->state, PBL_BACKLIGHT_AW9364E_RESTART, 1U);
}

static void prv_dither_timer(struct pbl_timer *timer) {
  struct pbl_backlight_aw9364e_state *state =
      PBL_CONTAINER_OF(timer, struct pbl_backlight_aw9364e_state, timer);
  const struct pbl_backlight_aw9364e *dev = state->dev;
  const uint8_t high_thirds = prv_high_thirds(state);

  switch (state->phase) {
    case PBL_BACKLIGHT_AW9364E_HIGH:
      prv_send_pulses(dev, 1U, false);
      state->pulse_count++;
      if (high_thirds + 1U < DITHER_THIRDS) {
        prv_start_phase(state, PBL_BACKLIGHT_AW9364E_LOW, DITHER_THIRDS - 1U - high_thirds);
      } else {
        prv_dither_restart(dev);
      }
      break;
    case PBL_BACKLIGHT_AW9364E_LOW:
      prv_dither_restart(dev);
      break;
    case PBL_BACKLIGHT_AW9364E_RESTART:
      state->pulse_count--;
      prv_send_pulses(dev, state->pulse_count, true);
      prv_start_phase(state, PBL_BACKLIGHT_AW9364E_HIGH, high_thirds);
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

// 0 = off, otherwise thirds of a step, from MIN_LEVEL to MAX_LEVEL
static uint8_t prv_get_level(const struct pbl_backlight *bl, uint8_t brightness) {
  if (brightness == 0U) {
    return 0U;
  }

  if (!prv_get(bl)->state->dither) {
    return DITHER_THIRDS *
           PBL_DIV_ROUND_UP(brightness * AW9364E_MAX_PULSES, PBL_BACKLIGHT_BRIGHTNESS_MAX);
  }

  return PBL_MAX(PBL_DIV_ROUND_UP(brightness * MAX_LEVEL, PBL_BACKLIGHT_BRIGHTNESS_MAX), MIN_LEVEL);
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

static int prv_set_brightness(const struct pbl_backlight *bl, uint8_t brightness) {
  const struct pbl_backlight_aw9364e *dev = prv_get(bl);
  struct pbl_backlight_aw9364e_state *state = dev->state;
  const uint8_t level = prv_get_level(bl, brightness);

  if (level == state->level) {
    return 0;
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
    return 0;
  }

  if (restarting) {
    // The chip may have shut down already
    state->pulse_count = 0U;
  }
  // Of the two steps, start on the brighter one
  prv_set_pulse_count(dev, AW9364E_MAX_PULSES + 1U - PBL_DIV_ROUND_UP(level, DITHER_THIRDS));
  if (prv_high_thirds(state) != 0U) {
    prv_start_phase(state, PBL_BACKLIGHT_AW9364E_HIGH, prv_high_thirds(state));
  }

  return 0;
}

static int prv_set_dither(const struct pbl_backlight *bl, bool enable) {
  prv_get(bl)->state->dither = enable;
  return prv_set_brightness(bl, bl->state->brightness);
}

// No refresh: re-applying the state needs a 2.5ms shutdown, which would
// visibly blink the backlight on every wake with unchanged brightness.
const struct pbl_backlight_ops pbl_backlight_aw9364e_ops = {
  .init = prv_init,
  .set_brightness = prv_set_brightness,
  .get_level = prv_get_level,
  .set_dither = prv_set_dither,
};

#include PBL_DT_INSTANCES(awinic_aw9364e)
