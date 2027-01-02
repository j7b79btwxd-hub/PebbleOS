/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/util/math.h>

#include <pebble/graphics/ui/window_manager.h>
#include <pebble/ui/tap_area.h>

#ifdef CONFIG_TOUCH
//! Finger travel that counts as a vertical swipe
#define SWIPE_MIN_PX 20

static void prv_tap(void *w, GPoint point) {
  const TapArea *area = w;
  area->tap(point, area->context);
}

static void prv_long_press(void *w, GPoint point) {
  const TapArea *area = w;
  area->long_press(point, area->context);
}

static void prv_swipe(void *w, SwipeDirection direction) {
  const TapArea *area = w;
  area->swipe(direction, area->context);
}

// Touch navigation reports vertical movement as a pan, for widgets that scroll
static void prv_pan_snap(void *w, [[maybe_unused]] GPoint base, GPoint delta,
                         [[maybe_unused]] GPoint velocity) {
  if (PBL_ABS(delta.y) >= SWIPE_MIN_PX) {
    prv_swipe(w, delta.y > 0 ? SwipeDirection_Down : SwipeDirection_Up);
  }
}

static void prv_nop([[maybe_unused]] void *w) {
}

static GPointReturn prv_get_base([[maybe_unused]] void *w) {
  return GPointZero;
}

static void prv_pan_update([[maybe_unused]] void *w, [[maybe_unused]] GPoint base,
                           [[maybe_unused]] GPoint delta) {
}

#define OPS                                                                              \
  .pan_started = prv_nop, .get_base_offset = prv_get_base, .pan_update = prv_pan_update, \
  .pan_snap = prv_pan_snap, .pan_cancel = prv_nop, .tap = prv_tap, .swipe = prv_swipe

static bool prv_trace_can_start(void *w, GPoint point) {
  const TapArea *area = w;
  return area->trace_can_start(point, area->context);
}

static void prv_trace(void *w, GPoint point, bool lifted) {
  const TapArea *area = w;
  area->trace(point, lifted, area->context);
}

static const TouchNavWidgetOps s_ops = {OPS};
static const TouchNavWidgetOps s_long_press_ops = {OPS, .long_press = prv_long_press};
//! With a long press too
static const TouchNavWidgetOps s_trace_ops = {
  OPS,
  .long_press = prv_long_press,
  .trace_can_start = prv_trace_can_start,
  .trace = prv_trace,
};

void tap_area_init(TapArea *area, Layer *layer) {
  touch_nav_registry_add(window_manager_get_touch_nav_state(), TouchNavWidgetType_Scroll,
                         &area->node, layer,
                         area->trace_can_start ? &s_trace_ops
                         : area->long_press    ? &s_long_press_ops
                                               : &s_ops,
                         area);
}

void tap_area_deinit(TapArea *area) {
  touch_nav_registry_remove(window_manager_get_touch_nav_state(), TouchNavWidgetType_Scroll,
                            &area->node);
}
#else
void tap_area_init([[maybe_unused]] TapArea *area, [[maybe_unused]] Layer *layer) {
}

void tap_area_deinit([[maybe_unused]] TapArea *area) {
}
#endif
