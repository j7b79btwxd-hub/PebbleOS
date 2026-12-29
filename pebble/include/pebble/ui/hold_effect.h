/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <stdint.h>

#include <pebble/graphics/animation/animation.h>
#include <pebble/graphics/ui/layer.h>

typedef void (*HoldEffectCallback)(void *context);

//! An item grows while it is held down, and pops back once the press ends
typedef struct HoldEffect {
  Animation *animation;
  Layer *layer;   //!< drawn again as the amount changes
  uint8_t amount; //!< 0 to 100, how far the item has grown
  uint8_t popped_from;
  bool popping;
  HoldEffectCallback callback;
  void *context;
} HoldEffect;

//! Start with the finger or the button that goes down. A short press shows nothing.
void hold_effect_start(HoldEffect *effect, Layer *layer);

//! The finger or the button goes up, or a long press comes next
void hold_effect_release(HoldEffect *effect);

//! The long press happens
//! @param callback Called once the item has its normal size again
void hold_effect_fire(HoldEffect *effect, Layer *layer, HoldEffectCallback callback, void *context);

//! Back to the normal size at once, without a callback
void hold_effect_stop(HoldEffect *effect);
