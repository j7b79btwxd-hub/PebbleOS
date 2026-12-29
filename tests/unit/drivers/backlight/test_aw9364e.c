/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/drivers/backlight/aw9364e.h>
#include <pbl/util/size.h>

#include <fake_mutex.h>
#include <pbl_test.h>

// The chip, driven by its enable line. Time only moves in busy waits and between timers.

#define OFF_US 2500U

static uint32_t s_now_us;
static bool s_en;
static uint32_t s_low_since_us;
static uint8_t s_pulses; //!< latched, 0 when shut down
static uint32_t s_level_us[17];
static struct pbl_timer *s_timer;
static uint32_t s_timer_us;

static void prv_advance(uint32_t us) {
  while (us > 0U) {
    if (!s_en && s_now_us - s_low_since_us >= OFF_US) {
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
    s_pulses++;
    pbl_test_assert(s_pulses <= 16);
  } else if (!active && s_en) {
    s_low_since_us = s_now_us;
  }
  s_en = active;
  return 0;
}

void pbl_busy_wait_us(uint32_t us) {
  prv_advance(us);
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
  s_timer_us = s_now_us + delay.ticks * 1000000U / PBL_TICK_HZ;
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
    pbl_test_assert_eq(pbl_backlight_set_brightness(BL, s_cases[i].brightness), 0);
    pbl_test_assert_eq(s_pulses, s_cases[i].pulses);
    pbl_test_assert(!s_timer);
  }
  pbl_test_assert_eq(pbl_backlight_set_brightness(BL, 0), 0);
  prv_run(1000);
  pbl_test_assert_eq(s_pulses, 0);
}

PBL_TEST(aw9364e, dither_keeps_the_steps) {
  pbl_test_assert_eq(pbl_backlight_set_dither(BL, true), 0);
  pbl_test_assert_eq(s_pulses, 0);
  pbl_test_assert_eq(pbl_backlight_set_brightness(BL, 6), 0);
  pbl_test_assert_eq(s_pulses, 16);
  pbl_test_assert(!s_timer);
  pbl_test_assert_eq(pbl_backlight_set_brightness(BL, 12), 0);
  pbl_test_assert_eq(s_pulses, 15);
  pbl_test_assert(!s_timer);
}

PBL_TEST(aw9364e, dither_is_between_the_steps_and_never_dark) {
  pbl_test_assert_eq(pbl_backlight_set_dither(BL, true), 0);
  uint32_t last = 0;
  uint8_t last_level = 0;
  int num_levels = 0;
  // What a ceiling of 25% leaves
  for (uint8_t brightness = 1; brightness <= 25; brightness++) {
    pbl_test_assert_eq(pbl_backlight_set_brightness(BL, brightness), 0);
    const uint8_t level = pbl_backlight_get_level(BL, brightness);
    const uint32_t average = prv_measure();
    if (level != last_level) {
      pbl_test_assert(average > last + 10);
      num_levels++;
    }
    pbl_test_assert(average <= level * 100U / 3U + 1);
    // The current stops for the end of each shutdown only, longer here as the ticks round up
    pbl_test_assert(s_level_us[0] < 130000U);
    last = average;
    last_level = level;
  }
  pbl_test_assert_eq(num_levels, 10);
  pbl_test_assert_eq(last, 400);
}

PBL_TEST(aw9364e, dither_can_stop_at_any_time) {
  for (uint32_t ms = 0; ms < 20; ms++) {
    pbl_test_assert_eq(pbl_backlight_set_dither(BL, true), 0);
    pbl_test_assert_eq(pbl_backlight_set_brightness(BL, 8), 0);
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
        // Back to the step it was made from
        pbl_test_assert_eq(pbl_backlight_set_dither(BL, false), 0);
        pbl_test_assert_eq(s_pulses, 15);
        break;
      default:
        pbl_test_assert_eq(pbl_backlight_set_brightness(BL, 0), 0);
        prv_run(1000);
        pbl_test_assert_eq(s_pulses, 0);
        break;
    }
    pbl_test_assert(!s_timer);
    pbl_test_assert_eq(pbl_backlight_set_brightness(BL, 0), 0);
  }
}
