/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stdint.h>

//! An automatic brightness curve made from the levels that the user likes in a few places

#define LIGHT_CURVE_MAX_POINTS 10

typedef struct LightCurvePoint {
  uint16_t lux;
  uint8_t intensity; //!< 1 to 100 percent
  uint8_t unused;
} LightCurvePoint;

//! Stored as is
typedef struct LightCurve {
  uint8_t count;
  uint8_t unused;
  LightCurvePoint points[LIGHT_CURVE_MAX_POINTS]; //!< from the darkest place
} LightCurve;

typedef uint8_t (*LightCurveBase)(uint32_t lux);

//! Add a point. It replaces the one for about the same light, or the closest one if there are
//! LIGHT_CURVE_MAX_POINTS already.
void light_curve_add(LightCurve *curve, uint32_t lux, uint8_t intensity);

void light_curve_remove(LightCurve *curve, uint8_t index);

//! Between two points, the intensity follows the logarithm of the light, as the eye does. Darker
//! than the first point or brighter than the last, it follows the base curve, scaled to meet them.
//! @return 1 to 100 percent
uint8_t light_curve_get_intensity(const LightCurve *curve, uint32_t lux, LightCurveBase base);
