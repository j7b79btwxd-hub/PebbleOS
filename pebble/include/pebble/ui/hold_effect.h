/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <stdint.h>

#include <pebble/applib/graphics/gtypes.h>
#include <pebble/graphics/animation/animation.h>
#include <pebble/graphics/ui/layer.h>

//! Shows that an item is held down, until the long press happens
typedef struct HoldEffect {
  Animation *animation;
  uint8_t amount; //!< 0 to 100, the last one when the long press happens
  Layer *layer;   //!< drawn again as the amount changes
} HoldEffect;

//! Start with the finger or the button that goes down. A short press shows nothing.
void hold_effect_start(HoldEffect *effect, Layer *layer);

void hold_effect_stop(HoldEffect *effect);

//! Fill a row from its middle, as far as the hold went, before its content is drawn
//! @param color What the row is filled with, and what is on it stays readable
void hold_effect_fill_row(const HoldEffect *effect, GContext *ctx, const GRect *row, GColor color);
