/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/util/math.h>

#include <pbl_test.h>
#include <pebble/services/light_curve.h>

static LightCurve s_curve;

//! 10% in the dark, 100% from 250 lux
static uint8_t prv_base(uint32_t lux) {
  return (uint8_t)(10 + 90 * PBL_MIN(lux, 250) / 250);
}

static uint8_t prv_get(uint32_t lux) {
  return light_curve_get_intensity(&s_curve, lux, prv_base);
}

PBL_TEST_SETUP(light_curve) {
  s_curve = (LightCurve){0};
}

PBL_TEST(light_curve, empty_is_the_base) {
  pbl_test_assert_eq(prv_get(0), 10);
  pbl_test_assert_eq(prv_get(1000), 100);
}

PBL_TEST(light_curve, one_point_scales_the_base) {
  light_curve_add(&s_curve, 50, 56); // twice the base
  pbl_test_assert_eq(prv_get(50), 56);
  pbl_test_assert_eq(prv_get(0), 20);
  pbl_test_assert_eq(prv_get(250), 100);
  pbl_test_assert_eq(prv_get(UINT32_MAX), 100);
}

PBL_TEST(light_curve, goes_through_the_points) {
  light_curve_add(&s_curve, 255, 80);
  light_curve_add(&s_curve, 0, 5);
  light_curve_add(&s_curve, 15, 40);
  pbl_test_assert_eq(s_curve.count, 3);
  pbl_test_assert_eq(prv_get(0), 5);
  pbl_test_assert_eq(prv_get(15), 40);
  pbl_test_assert_eq(prv_get(255), 80);
  // Halfway for the eye: 63 + 1 is 4 times 15 + 1, and a quarter of 255 + 1
  pbl_test_assert_eq(prv_get(63), 60);

  uint8_t last = 0;
  for (uint32_t lux = 0; lux < 2000; lux++) {
    pbl_test_assert(prv_get(lux) >= last);
    last = prv_get(lux);
  }
}

PBL_TEST(light_curve, about_the_same_light_replaces) {
  light_curve_add(&s_curve, 100, 40);
  light_curve_add(&s_curve, 105, 70);
  pbl_test_assert_eq(s_curve.count, 1);
  pbl_test_assert_eq(s_curve.points[0].lux, 105);
  pbl_test_assert_eq(s_curve.points[0].intensity, 70);
  light_curve_add(&s_curve, 0, 10);
  light_curve_add(&s_curve, 1, 12);
  pbl_test_assert_eq(s_curve.count, 3);
}

PBL_TEST(light_curve, stays_sorted_when_full) {
  for (uint32_t i = 0; i < LIGHT_CURVE_MAX_POINTS; i++) {
    light_curve_add(&s_curve, 1U << i, 10 + i);
  }
  pbl_test_assert_eq(s_curve.count, LIGHT_CURVE_MAX_POINTS);
  light_curve_add(&s_curve, 90, 99);
  light_curve_add(&s_curve, 100000, 100);
  pbl_test_assert_eq(s_curve.count, LIGHT_CURVE_MAX_POINTS);
  pbl_test_assert_eq(prv_get(90), 99);
  for (uint8_t i = 1; i < s_curve.count; i++) {
    pbl_test_assert(s_curve.points[i - 1].lux < s_curve.points[i].lux);
  }
}

PBL_TEST(light_curve, remove) {
  light_curve_add(&s_curve, 1, 10);
  light_curve_add(&s_curve, 10, 20);
  light_curve_add(&s_curve, 100, 30);
  light_curve_remove(&s_curve, 1);
  light_curve_remove(&s_curve, 5);
  pbl_test_assert_eq(s_curve.count, 2);
  pbl_test_assert_eq(s_curve.points[1].lux, 100);
}
