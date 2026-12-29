/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pebble/ui/hold_effect.h>

//! A tap ends before this
#define DELAY_MS 130
//! Grown when the first long press can happen, which is the one of the buttons
#define GROW_MS (400 - DELAY_MS)
#define POP_MS  100

static void prv_set_amount(HoldEffect *effect, uint8_t amount) {
  if (effect->amount != amount) {
    effect->amount = amount;
    layer_mark_dirty(effect->layer);
  }
}

static void prv_update(Animation *animation, const AnimationProgress progress) {
  HoldEffect *effect = animation_get_context(animation);
  const uint8_t max = effect->popping ? effect->popped_from : 100;
  const uint8_t amount = (uint8_t)(progress * max / ANIMATION_NORMALIZED_MAX);
  prv_set_amount(effect, effect->popping ? max - amount : amount);
}

static void prv_stopped(Animation *animation, bool finished, void *context) {
  HoldEffect *effect = context;
  if (effect->animation != animation) {
    return;
  }
  effect->animation = nullptr;
  if (!effect->popping) {
    return;
  }
  const HoldEffectCallback callback = effect->callback;
  hold_effect_stop(effect);
  if (finished && callback) {
    callback(effect->context);
  }
}

static bool prv_animate(HoldEffect *effect, uint32_t delay_ms, uint32_t duration_ms,
                        AnimationCurve curve) {
  static const AnimationImplementation s_impl = {.update = prv_update};
  Animation *animation = animation_create();
  if (!animation) {
    return false;
  }
  effect->animation = animation;
  animation_set_implementation(animation, &s_impl);
  animation_set_handlers(animation, (AnimationHandlers){.stopped = prv_stopped}, effect);
  animation_set_delay(animation, delay_ms);
  animation_set_duration(animation, duration_ms);
  animation_set_curve(animation, curve);
  animation_schedule(animation);
  return true;
}

void hold_effect_start(HoldEffect *effect, Layer *layer) {
  hold_effect_stop(effect);
  effect->layer = layer;
  prv_animate(effect, DELAY_MS, GROW_MS, AnimationCurveEaseOut);
}

void hold_effect_release(HoldEffect *effect) {
  if (effect->popping) {
    return;
  }
  const uint8_t amount = effect->amount;
  hold_effect_stop(effect);
  if (amount == 0) {
    return;
  }
  effect->popping = true;
  effect->popped_from = amount;
  effect->amount = amount;
  if (!prv_animate(effect, 0, POP_MS, AnimationCurveEaseIn)) {
    hold_effect_stop(effect);
  }
}

void hold_effect_fire(HoldEffect *effect, Layer *layer, HoldEffectCallback callback,
                      void *context) {
  effect->layer = layer;
  hold_effect_release(effect);
  if (!effect->popping) {
    callback(context);
    return;
  }
  effect->callback = callback;
  effect->context = context;
}

void hold_effect_stop(HoldEffect *effect) {
  Animation *animation = effect->animation;
  effect->animation = nullptr;
  effect->popping = false;
  effect->callback = nullptr;
  if (animation) {
    animation_unschedule(animation);
  }
  prv_set_amount(effect, 0);
}
