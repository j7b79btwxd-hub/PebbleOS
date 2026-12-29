/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/util/math.h>

#include <pebble/applib/graphics/graphics.h>
#include <pebble/graphics/ui/recognizer/touch_nav.h>
#include <pebble/ui/hold_effect.h>

//! A tap ends before this
#define DELAY_MS 130

static void prv_update(Animation *animation, const AnimationProgress progress) {
  HoldEffect *effect = animation_get_context(animation);
  effect->amount = (uint8_t)(progress * 100 / ANIMATION_NORMALIZED_MAX);
  layer_mark_dirty(effect->layer);
}

static void prv_stopped(Animation *animation, [[maybe_unused]] bool finished, void *context) {
  HoldEffect *effect = context;
  if (effect->animation == animation) {
    effect->animation = nullptr;
  }
}

void hold_effect_start(HoldEffect *effect, Layer *layer) {
  static const AnimationImplementation s_impl = {.update = prv_update};
  hold_effect_stop(effect);
  effect->layer = layer;
  Animation *animation = animation_create();
  if (!animation) {
    return;
  }
  effect->animation = animation;
  animation_set_implementation(animation, &s_impl);
  animation_set_handlers(animation, (AnimationHandlers){.stopped = prv_stopped}, effect);
  animation_set_delay(animation, DELAY_MS);
  animation_set_duration(animation, TOUCH_NAV_LONG_PRESS_MS - DELAY_MS);
  animation_set_curve(animation, AnimationCurveEaseOut);
  animation_schedule(animation);
}

void hold_effect_stop(HoldEffect *effect) {
  Animation *animation = effect->animation;
  effect->animation = nullptr;
  if (animation) {
    animation_unschedule(animation);
  }
  if (effect->amount > 0) {
    effect->amount = 0;
    layer_mark_dirty(effect->layer);
  }
}

#if PBL_COLOR
//! Two steps lighter below black text, one step darker below white text
static uint8_t prv_shade(uint8_t channel, bool lighter) {
  return lighter ? PBL_MIN(channel + 2, 3) : PBL_MAX(channel - 1, 0);
}
#endif

void hold_effect_fill_row(const HoldEffect *effect, GContext *ctx, const GRect *row, GColor color) {
  if (effect->amount == 0) {
    return;
  }
#if PBL_COLOR
  // White can only get darker, black only lighter
  bool lighter = gcolor_equal(gcolor_legible_over(color), GColorBlack);
  if (gcolor_equal(color, GColorWhite) || gcolor_equal(color, GColorBlack)) {
    color = lighter ? GColorLightGray : GColorDarkGray;
  } else {
    color = (GColor){
      .a = 3,
      .r = prv_shade(color.r, lighter),
      .g = prv_shade(color.g, lighter),
      .b = prv_shade(color.b, lighter)
    };
  }
#else
  color = GColorLightGray;
#endif
  const int16_t w = (int16_t)(row->size.w * effect->amount / 100);
  graphics_context_set_fill_color(ctx, color);
  graphics_fill_rect(ctx,
                     &GRect(row->origin.x + (row->size.w - w) / 2, row->origin.y, w, row->size.h));
}
