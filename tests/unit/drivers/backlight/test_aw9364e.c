/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/drivers/backlight/aw9364e.h>
#include <pbl/util/size.h>

#include <fake_mutex.h>
#include <pbl_test.h>

// The chip, driven by its enable line. Time only moves in busy waits and between timers.

//! The chip shuts down 0.8 to 2.5 ms after its enable line goes low
static uint32_t s_off_us;

static uint32_t s_now_us;
static bool s_en;
static uint32_t s_low_since_us;
static uint8_t s_pulses; //!< latched, 0 when shut down
static uint32_t s_level_us[17];
static struct pbl_timer *s_timer;
static uint32_t s_timer_us;

static void prv_advance(uint32_t us) {
  while (us > 0U) {
    if (!s_en && s_now_us - s_low_since_us >= s_off_us) {
      s_pulses = 0;
    }
    s_level_us[s_pulses]++;
    s_now_us++;
    us--;
  }
}

int pbl_gpio_configure(const struct pbl_gpio *gpio, uint32_t flags) {
  return 0;
}

int pbl_gpio_set(const struct pbl_gpio *gpio, bool active) {
  if (active && !s_en) {
    // Undefined between the longest pulse and the longest shutdown
    const uint32_t low_us = s_now_us - s_low_since_us;
    pbl_test_assert(s_pulses == 0 || low_us <= 500U);
    pbl_test_assert(s_pulses != 0 || s_low_since_us == 0 || low_us >= 2500U);
    // Wraps around to the brightest step
    s_pulses = s_pulses % 16U + 1U;
  } else if (!active && s_en) {
    s_low_since_us = s_now_us;
  }
  s_en = active;
  return 0;
}

void pbl_busy_wait_us(uint32_t us) {
  prv_advance(us);
}

uint64_t pbl_uptime_us(void) {
  return s_now_us;
}

void pbl_irq_lock(void) {
}

void pbl_irq_unlock(void) {
}

void pbl_timer_init(struct pbl_timer *timer, pbl_timer_fn_t fn) {
  timer->fn = fn;
}

void pbl_timer_start(struct pbl_timer *timer, pbl_timeout_t delay) {
  s_timer = timer;
  // In whole milliseconds, as on the watch
  s_timer_us = s_now_us + (uint32_t)PBL_DIV_ROUND_CLOSEST(delay.ticks * 1000U, PBL_TICK_HZ) * 1000U;
}

void pbl_timer_stop(struct pbl_timer *timer) {
  s_timer = nullptr;
}

static void prv_run(uint32_t us) {
  const uint32_t end_us = s_now_us + us;
  while (s_timer && s_timer_us <= end_us) {
    struct pbl_timer *timer = s_timer;
    if (s_timer_us > s_now_us) {
      prv_advance(s_timer_us - s_now_us);
    }
    s_timer = nullptr;
    timer->fn(timer);
  }
  if (end_us > s_now_us) {
    prv_advance(end_us - s_now_us);
  }
}

PBL_BACKLIGHT_AW9364E_DEFINE(s_chip, {});
#define BL (&s_chip)

//! @return Average step over a second, in hundredths: 100 is the dimmest step
static uint32_t prv_measure(void) {
  for (size_t i = 0; i < PBL_ARRAY_SIZE(s_level_us); i++) {
    s_level_us[i] = 0;
  }
  prv_run(1000000U);
  uint64_t sum = 0;
  for (uint32_t pulses = 1; pulses <= 16; pulses++) {
    sum += (uint64_t)s_level_us[pulses] * (17U - pulses);
  }
  return (uint32_t)(sum / 10000U);
}

PBL_TEST_SETUP(aw9364e) {
  s_now_us = 0;
  s_off_us = 2500U;
  s_low_since_us = 0;
  s_en = false;
  s_pulses = 0;
  s_timer = nullptr;
  s_chip_device_state = (struct pbl_device_state){0};
  s_chip_backlight_state.brightness = 0;
  s_chip_aw9364e_state = (struct pbl_backlight_aw9364e_state){0};
  pbl_test_assert_eq(pbl_device_init(&BL->dev), 0);
}

PBL_TEST_TEARDOWN(aw9364e) {
  fake_mutex_reset(true);
}

PBL_TEST(aw9364e, steps_without_dither) {
  static const struct {
    uint8_t brightness;
    uint8_t pulses;
  } s_cases[] = {{6, 16}, {12, 15}, {25, 13}, {18, 14}, {100, 1}, {1, 16}};
  for (size_t i = 0; i < PBL_ARRAY_SIZE(s_cases); i++) {
    const uint32_t dark_us = s_level_us[0];
    pbl_test_assert_eq(pbl_backlight_set_brightness(BL, s_cases[i].brightness), 0);
    // Only turning on starts from a shutdown
    pbl_test_assert(i == 0 || s_level_us[0] == dark_us);
    pbl_test_assert_eq(s_pulses, s_cases[i].pulses);
    pbl_test_assert(!s_timer);
  }
  pbl_test_assert_eq(pbl_backlight_set_brightness(BL, 0), 0);
  prv_run(1000);
  pbl_test_assert_eq(s_pulses, 0);
}

PBL_TEST(aw9364e, dither_keeps_the_steps) {
  for (uint8_t step = 1; step <= 4; step++) {
    pbl_test_assert_eq(pbl_backlight_set_dithered(BL, step * 625U), 0);
    pbl_test_assert_eq(s_pulses, 17 - step);
    pbl_test_assert(!s_timer);
  }
}

static void prv_check_slider_levels(void) {
  // Intensities of light_get_levels(), with a ceiling of 25%
  static const uint8_t s_fine[] = {3,  4,  6,  7,  8,  10, 11, 13, 14, 15, 17,
                                   18, 19, 21, 22, 24, 25, 28, 31, 33, 36, 39,
                                   42, 44, 47, 50, 56, 61, 67, 75, 83, 92, 100};
  uint32_t last = 0;
  for (size_t i = 0; i < PBL_ARRAY_SIZE(s_fine); i++) {
    const uint16_t brightness = s_fine[i] * 25U;
    const uint16_t level = pbl_backlight_get_dithered_level(BL, brightness);
    pbl_test_assert_eq(pbl_backlight_set_dithered(BL, brightness), 0);
    const uint32_t average = prv_measure();
    // With the slowest shutdown, the levels just below the dimmest step are as bright as it
    const bool may_be_equal = (s_off_us == 2500U && (level == 17U || level == 18U));
    pbl_test_assert(average > last || (may_be_equal && average == last));
    if (level > 18U) {
      // Never dark, and what the level says, in 18ths of a step
      const uint32_t expected = level * 100U / 18U;
      pbl_test_assert_eq(s_level_us[0], 0);
      pbl_test_assert(average + 5U >= expected && average <= expected + 5U);
    }
    last = average;
  }
  pbl_test_assert_eq(last, 400);
}

PBL_TEST(aw9364e, dither_levels_rise_with_a_slow_shutdown) {
  prv_check_slider_levels();
}

PBL_TEST(aw9364e, dither_levels_rise_with_a_fast_shutdown) {
  s_off_us = 800U;
  prv_check_slider_levels();
}

PBL_TEST(aw9364e, dither_can_stop_at_any_time) {
  // Between the steps, then below them with and without time on the step
  static const uint16_t s_levels[] = {800, 375, 175, 200, 75, 600};
  for (uint32_t i = 0; i < 240; i++) {
    const uint32_t ms = i / 6;
    pbl_test_assert_eq(pbl_backlight_set_dithered(BL, s_levels[i % 6]), 0);
    pbl_test_assert(s_timer != nullptr);
    prv_run(ms * 1000U + 500U);
    switch (ms % 4) {
      case 0:
        pbl_test_assert_eq(pbl_backlight_set_brightness(BL, 6), 0);
        pbl_test_assert_eq(s_pulses, 16);
        break;
      case 1:
        pbl_test_assert_eq(pbl_backlight_set_brightness(BL, 25), 0);
        pbl_test_assert_eq(s_pulses, 13);
        break;
      case 2:
        pbl_test_assert_eq(pbl_backlight_set_dithered(BL, 625), 0);
        pbl_test_assert_eq(s_pulses, 16);
        break;
      default:
        pbl_test_assert_eq(pbl_backlight_set_dithered(BL, 0), 0);
        prv_run(1000);
        pbl_test_assert_eq(s_pulses, 0);
        break;
    }
    pbl_test_assert(!s_timer);
    pbl_test_assert_eq(pbl_backlight_set_brightness(BL, 0), 0);
  }
}

PBL_TEST(aw9364e, late_shutdown_is_long_enough) {
  // 6 ms on, then a shutdown of 3 ms
  pbl_test_assert_eq(pbl_backlight_set_dithered(BL, 550), 0);
  prv_run(6500);
  pbl_test_assert(!s_en);
  s_timer_us -= 1000U;
  // pbl_gpio_set() checks the time
  prv_run(5000);
  pbl_test_assert_eq(s_pulses, 16);
  pbl_test_assert_eq(pbl_backlight_set_dithered(BL, 0), 0);
}
