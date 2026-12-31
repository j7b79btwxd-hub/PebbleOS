/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "touch_test.h"

#ifdef CONFIG_TOUCH

#include <errno.h>
#include <stdio.h>

#include <pbl/drivers/input/touch.h>
#include <pbl/i18n/i18n.h>
#include <pbl/kernel/time.h>

#include <pebble/applib/app_malloc.h>
#include <pebble/applib/app_timer.h>
#include <pebble/applib/graphics/fonts.h>
#include <pebble/applib/touch_service.h>
#include <pebble/shell/prefs.h>
#include <pebble/ui/ui.h>

#define PROBE_MS 100U
//! Asking the sensor might keep it awake, so ask less often after a while
#define SLOW_PROBE_AFTER_MS 4000U
#define SLOW_PROBE_MS       3000U
//! The sensor must be silent twice in a row
#define SILENT_PROBES 2

//! Wider than a finger
#define RING_RADIUS 45

typedef enum {
  SensorTouched,
  SensorAwake,
  SensorResting,
  SensorUnknown, //!< It can't tell
} SensorState;

typedef struct {
  Window window; //!< Must be first: the base layer is cast back to this struct.
  AppTimer *timer;
  SensorState state;
  GPoint finger;
  bool has_finger;
  uint8_t chip_rest_s; //!< What the sensor says it uses, 0 until it answers
  uint8_t silent_probes;
  uint64_t lift_ticks; //!< 0 before the first touch
  uint64_t silent_ticks;
  uint32_t rest_ms; //!< Measured, 0 if it is not known
} TouchTestData;

static uint32_t prv_ms_since_lift(const TouchTestData *data, uint64_t ticks) {
  return pbl_ticks_to_ms(ticks - data->lift_ticks);
}

static void prv_probe(void *context);

static void prv_schedule_probe(TouchTestData *data) {
  const bool slow = data->lift_ticks != 0 && data->silent_probes == 0 &&
                    prv_ms_since_lift(data, pbl_uptime_ticks()) > SLOW_PROBE_AFTER_MS;
  data->timer = app_timer_register(slow ? SLOW_PROBE_MS : PROBE_MS, prv_probe, data);
}

static void prv_stop_probe(TouchTestData *data) {
  if (data->timer) {
    app_timer_cancel(data->timer);
    data->timer = nullptr;
  }
}

static void prv_probe(void *context) {
  TouchTestData *data = context;
  const SensorState old_state = data->state;
  const uint8_t old_rest_s = data->chip_rest_s;
  uint8_t rest_s;

  data->timer = nullptr;
  const int ret = pbl_touch_read_rest_time(TOUCH, &rest_s);
  if (ret == 0) {
    data->state = SensorAwake;
    data->chip_rest_s = rest_s;
    data->silent_probes = 0;
  } else if (ret == -EAGAIN) {
    if (data->silent_probes == 0) {
      data->silent_ticks = pbl_uptime_ticks();
    }
    data->silent_probes++;
  } else {
    data->state = SensorUnknown;
  }

  if (data->silent_probes >= SILENT_PROBES) {
    // Only a touch wakes it up from there
    data->state = SensorResting;
    data->rest_ms = data->lift_ticks ? prv_ms_since_lift(data, data->silent_ticks) : 0;
  } else if (ret != -ENOTSUP && ret != -ENODEV) {
    prv_schedule_probe(data);
  }

  if (data->state != old_state || data->chip_rest_s != old_rest_s) {
    layer_mark_dirty(&data->window.layer);
  }
}

static void prv_restart_probe(TouchTestData *data) {
  prv_stop_probe(data);
  data->silent_probes = 0;
  prv_schedule_probe(data);
}

static void prv_touch_handler(const TouchEvent *event, void *context) {
  TouchTestData *data = context;
  if (event->type == TouchEvent_Liftoff) {
    // Its coordinates mean nothing
    data->state = SensorAwake;
    data->lift_ticks = pbl_uptime_ticks();
    prv_restart_probe(data);
  } else {
    prv_stop_probe(data);
    data->state = SensorTouched;
    data->rest_ms = 0;
    data->finger = GPoint(event->x, event->y);
    data->has_finger = true;
  }
  layer_mark_dirty(&data->window.layer);
}

static const char *prv_get_label(SensorState state, GColor *color) {
  switch (state) {
    case SensorTouched:
      *color = GColorGreen;
      return pbl_i18n_noop("Touch");
    case SensorAwake:
      *color = GColorYellow;
      return pbl_i18n_noop("Awake");
    case SensorResting:
      *color = GColorRed;
      return pbl_i18n_noop("Resting");
    default:
      *color = GColorLightGray;
      return pbl_i18n_noop("Unknown");
  }
}

static void prv_draw_crosshairs(GContext *ctx, const GRect *bounds, GPoint p) {
  graphics_context_set_stroke_color(ctx, GColorBlack);
  graphics_context_set_stroke_width(ctx, 3);
  graphics_draw_line(ctx, GPoint(0, p.y), GPoint(bounds->size.w, p.y));
  graphics_draw_line(ctx, GPoint(p.x, 0), GPoint(p.x, bounds->size.h));
  graphics_draw_circle(ctx, p, RING_RADIUS);
}

static void prv_draw_line(GContext *ctx, const GRect *bounds, int16_t y, const char *font_key,
                          const char *text) {
  graphics_draw_text(ctx, text, fonts_get_system_font(font_key), GRect(0, y, bounds->size.w, 32),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);
}

static void prv_update_proc(Layer *layer, GContext *ctx) {
  static_assert(offsetof(Window, layer) == 0, "");
  static_assert(offsetof(TouchTestData, window) == 0, "");
  TouchTestData *data = (TouchTestData *)layer;
  const GRect *bounds = &layer->bounds;
  char text[40];

  GColor color;
  const char *label = pbl_i18n_get(prv_get_label(data->state, &color), data);
  graphics_context_set_fill_color(ctx, color);
  graphics_fill_rect(ctx, bounds);
  if (data->has_finger) {
    prv_draw_crosshairs(ctx, bounds, data->finger);
  }

  graphics_context_set_text_color(ctx, GColorBlack);
  prv_draw_line(ctx, bounds, 24, FONT_KEY_GOTHIC_28_BOLD, label);
  if (data->rest_ms != 0) {
    snprintf(text, sizeof(text), pbl_i18n_get("after %u.%u s", data),
             (unsigned int)(data->rest_ms / 1000), (unsigned int)(data->rest_ms % 1000 / 100));
    prv_draw_line(ctx, bounds, 54, FONT_KEY_GOTHIC_24_BOLD, text);
  }

  const int16_t bottom = bounds->size.h;
  snprintf(text, sizeof(text), pbl_i18n_get("Wanted: %u s", data),
           touch_has_quick_rest() ? 1U : 2U);
  prv_draw_line(ctx, bounds, bottom - 72, FONT_KEY_GOTHIC_18_BOLD, text);
  if (data->chip_rest_s != 0) {
    snprintf(text, sizeof(text), pbl_i18n_get("Sensor: %u s", data), data->chip_rest_s);
  } else {
    snprintf(text, sizeof(text), "%s", pbl_i18n_get("Sensor: ?", data));
  }
  prv_draw_line(ctx, bounds, bottom - 52, FONT_KEY_GOTHIC_18_BOLD, text);
}

static void prv_select_click(ClickRecognizerRef recognizer, void *context) {
  TouchTestData *data = context;
  touch_enable_quick_rest(!touch_has_quick_rest());
  // A resting sensor only takes it at the next touch
  data->chip_rest_s = 0;
  data->rest_ms = 0;
  if (data->state != SensorTouched) {
    prv_restart_probe(data);
  }
  layer_mark_dirty(&data->window.layer);
}

static void prv_click_config_provider(void *context) {
  window_single_click_subscribe(BUTTON_ID_SELECT, prv_select_click);
}

static void prv_appear(Window *window) {
  TouchTestData *data = window_get_user_data(window);
  data->state = SensorUnknown;
  data->lift_ticks = 0;
  data->rest_ms = 0;
  // Also keeps touch navigation out of this window
  touch_service_subscribe(prv_touch_handler, data);
  prv_restart_probe(data);
}

static void prv_disappear(Window *window) {
  prv_stop_probe(window_get_user_data(window));
  touch_service_unsubscribe();
}

static void prv_unload(Window *window) {
  TouchTestData *data = window_get_user_data(window);
  pbl_i18n_free_all(data);
  window_deinit(window);
  app_free(data);
}

void settings_touch_test_push(void) {
  TouchTestData *data = app_zalloc_check(sizeof(*data));
  Window *window = &data->window;
  window_init(window, WINDOW_NAME("Touch Test"));
  window_set_user_data(window, data);
  layer_set_update_proc(&window->layer, prv_update_proc);
  window_set_click_config_provider_with_context(window, prv_click_config_provider, data);
  window_set_window_handlers(window, &(WindowHandlers){
                                       .appear = prv_appear,
                                       .disappear = prv_disappear,
                                       .unload = prv_unload,
                                     });
  app_window_stack_push(window, true /* animated */);
}

#endif // CONFIG_TOUCH
