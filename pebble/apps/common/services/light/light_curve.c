/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <stdlib.h>
#include <string.h>

#include <pbl/util/math.h>

#include <pebble/services/light_curve.h>

//! Points closer than a quarter of a doubling of the light are for the same place
#define SAME_LIGHT_Q8 64

//! log2(lux + 1) with 8 fractional bits, linear between the powers of two
static int32_t prv_log_q8(uint32_t lux) {
  const uint32_t value = PBL_MIN(lux, UINT16_MAX) + 1U;
  const int32_t whole = 31 - __builtin_clz(value);
  return whole * 256 + (int32_t)((value << 8) >> whole) - 256;
}

static int32_t prv_distance(const LightCurvePoint *point, uint32_t lux) {
  return abs(prv_log_q8(point->lux) - prv_log_q8(lux));
}

void light_curve_add(LightCurve *curve, uint32_t lux, uint8_t intensity) {
  const LightCurvePoint added = {
    .lux = (uint16_t)PBL_MIN(lux, UINT16_MAX),
    .intensity = PBL_CLAMP(intensity, 1, 100),
  };
  uint8_t closest = 0;
  uint8_t index = 0;
  for (uint8_t i = 0; i < curve->count; i++) {
    if (prv_distance(&curve->points[i], lux) < prv_distance(&curve->points[closest], lux)) {
      closest = i;
    }
    if (curve->points[i].lux < added.lux) {
      index = i + 1;
    }
  }
  if (curve->count == LIGHT_CURVE_MAX_POINTS ||
      (curve->count > 0 && prv_distance(&curve->points[closest], lux) < SAME_LIGHT_Q8)) {
    // No other point is in between, so they stay in order
    curve->points[closest] = added;
    return;
  }
  memmove(&curve->points[index + 1], &curve->points[index],
          (curve->count - index) * sizeof(curve->points[0]));
  curve->points[index] = added;
  curve->count++;
}

void light_curve_remove(LightCurve *curve, uint8_t index) {
  if (index >= curve->count) {
    return;
  }
  curve->count--;
  memmove(&curve->points[index], &curve->points[index + 1],
          (curve->count - index) * sizeof(curve->points[0]));
}

static uint8_t prv_scale_base(const LightCurvePoint *point, uint32_t lux, LightCurveBase base) {
  const uint32_t at_point = PBL_MAX(base(point->lux), 1U);
  const uint32_t scaled = (base(lux) * point->intensity + at_point / 2U) / at_point;
  return (uint8_t)PBL_CLAMP(scaled, 1U, 100U);
}

uint8_t light_curve_get_intensity(const LightCurve *curve, uint32_t lux, LightCurveBase base) {
  if (curve->count == 0) {
    return base(lux);
  }
  if (lux <= curve->points[0].lux) {
    return prv_scale_base(&curve->points[0], lux, base);
  }
  for (uint8_t i = 1; i < curve->count; i++) {
    const LightCurvePoint *from = &curve->points[i - 1];
    const LightCurvePoint *to = &curve->points[i];
    if (lux <= to->lux) {
      const int32_t start = prv_log_q8(from->lux);
      const int32_t length = prv_log_q8(to->lux) - start;
      return (uint8_t)(from->intensity +
                       (to->intensity - from->intensity) * (prv_log_q8(lux) - start) / length);
    }
  }
  return prv_scale_base(&curve->points[curve->count - 1], lux, base);
}
