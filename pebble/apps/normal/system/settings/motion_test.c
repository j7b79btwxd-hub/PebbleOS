/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "motion_test.h"

#include "window.h"

#ifdef CONFIG_SENSOR_ACCEL

#include <stdio.h>
#include <stdlib.h>

#include <pbl/i18n/i18n.h>
#include <pbl/util/math.h>
#include <pbl/util/size.h>
#include <pbl/util/trig.h>

#include <pebble/applib/accel_service.h>
#include <pebble/applib/app_malloc.h>
#include <pebble/applib/graphics/fonts.h>
#include <pebble/applib/ui/vibes.h>
#include <pebble/apps/system/settings/menu.h>
#include <pebble/services/accel_manager.h>
#include <pebble/services/light.h>
#include <pebble/shell/prefs.h>
#include <pebble/shell/system_theme.h>
#include <pebble/ui/ui.h>

#define SAMPLE_RATE        ACCEL_SAMPLING_25HZ
#define SAMPLES_PER_UPDATE 5
//! How long a peak stays on screen, in updates
#define PEAK_UPDATES 15

typedef struct {
  int32_t value;
  uint8_t updates_left;
} Peak;

typedef struct {
  Window window; //!< Must be first: the base layer is cast back to this struct.
  AccelRawData last;
  bool has_last;
  int32_t last_change;
  Peak change; //!< between two samples, in mg
  Peak speed;  //!< in degrees per second
  RaiseInfo start;
  uint32_t raises;
} MotionTestData;

//! Set while the window is on screen, as the samples come without a context
static MotionTestData *s_data;

static int32_t prv_mm_s2_to_mg(int32_t mm_s2) {
  return (mm_s2 * 100 + 490) / 981;
}

static void prv_peak_add(Peak *peak, int32_t value) {
  if (value >= peak->value) {
    *peak = (Peak){.value = value, .updates_left = PEAK_UPDATES};
  }
}

static void prv_peak_age(Peak *peak) {
  if (peak->updates_left > 0) {
    peak->updates_left--;
  } else {
    peak->value = 0;
  }
}

//! atan2 of values that may not fit in 16 bits
static int32_t prv_atan2(int32_t y, int32_t x) {
  while (abs(y) > INT16_MAX || abs(x) > INT16_MAX) {
    y /= 2;
    x /= 2;
  }
  return atan2_lookup((int16_t)y, (int16_t)x);
}

//! Angle of one axis out of the plane of the two others, from -90 to 90
static int32_t prv_axis_deg(int32_t axis, int32_t a, int32_t b) {
  const int32_t angle =
      PBL_TRIGANGLE_TO_DEG(prv_atan2(abs(axis), integer_sqrt((int64_t)a * a + b * b)));
  return (axis < 0) ? -angle : angle;
}

static int32_t prv_turn_deg_s(const AccelRawData *a, const AccelRawData *b) {
  const int32_t cx = a->y * b->z - a->z * b->y;
  const int32_t cy = a->z * b->x - a->x * b->z;
  const int32_t cz = a->x * b->y - a->y * b->x;
  const int32_t dot = a->x * b->x + a->y * b->y + a->z * b->z;
  const int32_t cross = integer_sqrt((int64_t)cx * cx + (int64_t)cy * cy + (int64_t)cz * cz);
  return PBL_TRIGANGLE_TO_DEG((int64_t)prv_atan2(cross, dot) * SAMPLE_RATE);
}

static void prv_data_handler(AccelRawData *samples, uint32_t num_samples, uint64_t timestamp) {
  MotionTestData *data = s_data;
  if (!data) {
    return;
  }
  prv_peak_age(&data->change);
  prv_peak_age(&data->speed);
  for (uint32_t i = 0; i < num_samples; i++) {
    const AccelRawData *cur = &samples[i];
    if (data->has_last) {
      const int32_t change =
          PBL_MAX(PBL_MAX(abs(cur->x - data->last.x), abs(cur->y - data->last.y)),
                  abs(cur->z - data->last.z));
      // Like the accelerometer, which wants the change to last for two samples
      prv_peak_add(&data->change, PBL_MIN(change, data->last_change));
      prv_peak_add(&data->speed, prv_turn_deg_s(&data->last, cur));
      data->last_change = change;
    }
    data->last = *cur;
    data->has_last = true;
  }

  // The display can't be seen while the arm is down
  const uint32_t raises = light_get_raise_info().raises;
  if (raises != data->raises) {
    data->raises = raises;
    vibes_short_pulse();
  }
  layer_mark_dirty(&data->window.layer);
}

//! What the detection makes of the position
static const char *prv_get_verdict(const RaiseInfo *info, const RaiseTuning *tuning, int32_t tilt,
                                   int32_t side, int32_t z, GColor *color) {
  *color = GColorLightGray;
  if (!info->enabled) {
    return pbl_i18n_noop("Raise is off");
  }
  if (info->holding) {
    *color = GColorGreen;
    return pbl_i18n_noop("Raised");
  }
  if (z > 100) {
    return pbl_i18n_noop("Facing down");
  }
  if (tilt < tuning->tilt_min) {
    return pbl_i18n_noop("Too flat");
  }
  if (abs(side) > tuning->side_max) {
    return pbl_i18n_noop("Too sideways");
  }
  *color = GColorChromeYellow;
  if (info->in_view) {
    return info->light_blocked ? pbl_i18n_noop("Raised, no light") : pbl_i18n_noop("Lower first");
  }
  return pbl_i18n_noop("In position");
}

static void prv_draw_row(GContext *ctx, GRect *row, const char *label, const char *value) {
  GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_18);
  GFont bold = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
  graphics_draw_text(ctx, label, font, *row, GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft,
                     nullptr);
  graphics_draw_text(ctx, value, bold, *row, GTextOverflowModeTrailingEllipsis, GTextAlignmentRight,
                     nullptr);
  row->origin.y += row->size.h;
}

//! The change on a scale, with a mark for the movement trigger and one for a shake
static void prv_draw_gauge(GContext *ctx, GRect frame, int32_t value, int32_t trigger,
                           int32_t shake) {
  const int32_t max = PBL_MAX(shake * 5 / 4, 500);
  const GColor fg = system_theme_get_fg_color();
  GRect bar = frame;
  bar.size.w = (int16_t)(PBL_MIN(value, max) * frame.size.w / max);
  graphics_context_set_fill_color(ctx, value >= shake     ? GColorRed
                                       : value >= trigger ? GColorGreen
                                                          : GColorLightGray);
  graphics_fill_rect(ctx, &bar);
  graphics_context_set_stroke_color(ctx, fg);
  graphics_draw_rect(ctx, &frame);
  graphics_context_set_fill_color(ctx, fg);
  const int32_t marks[] = {trigger, shake};
  for (size_t i = 0; i < PBL_ARRAY_SIZE(marks); i++) {
    const GRect mark = GRect(frame.origin.x + marks[i] * frame.size.w / max - 1, frame.origin.y - 3,
                             2, frame.size.h + 6);
    graphics_fill_rect(ctx, &mark);
  }
}

static void prv_update_proc(Layer *layer, GContext *ctx) {
  static_assert(offsetof(Window, layer) == 0, "");
  static_assert(offsetof(MotionTestData, window) == 0, "");
  MotionTestData *data = (MotionTestData *)layer;
  const GRect *bounds = &layer->bounds;
  const RaiseTuning tuning = backlight_get_raise_tuning();
  const RaiseInfo info = light_get_raise_info();
  const int32_t x = data->last.x;
  const int32_t y = data->last.y;
  const int32_t z = data->last.z;
  const int32_t tilt = prv_axis_deg(-y, x, z);
  const int32_t side = prv_axis_deg(x, y, z);
  const int32_t total = integer_sqrt((int64_t)x * x + y * y + z * z);
  const int32_t trigger = prv_mm_s2_to_mg(tuning.trigger * RAISE_TRIGGER_STEP_MM_S2);
  const int32_t shake = prv_mm_s2_to_mg(accel_manager_get_shake_threshold());

  graphics_context_set_fill_color(ctx, system_theme_get_bg_color());
  graphics_fill_rect(ctx, bounds);

  GColor color;
  const char *verdict = pbl_i18n_get(prv_get_verdict(&info, &tuning, tilt, side, z, &color), data);
  const int16_t header_h = PBL_IF_ROUND_ELSE(58, 34);
  graphics_context_set_fill_color(ctx, color);
  graphics_fill_rect(ctx, &GRect(0, 0, bounds->size.w, header_h));
  graphics_context_set_text_color(ctx, GColorBlack);
  graphics_draw_text(ctx, verdict, fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD),
                     GRect(0, header_h - 33, bounds->size.w, 30), GTextOverflowModeTrailingEllipsis,
                     GTextAlignmentCenter, nullptr);

  graphics_context_set_text_color(ctx, system_theme_get_fg_color());
  char text[40];
  const int16_t margin = PBL_IF_ROUND_ELSE(34, 8);
  GRect row = GRect(margin, header_h, bounds->size.w - 2 * margin, 21);

  snprintf(text, sizeof(text), "%d\u00b0 (min %d\u00b0)", (int)tilt, tuning.tilt_min);
  prv_draw_row(ctx, &row, pbl_i18n_get("Tilt", data), text);
  snprintf(text, sizeof(text), "%d\u00b0 (max %d\u00b0)", (int)abs(side), tuning.side_max);
  prv_draw_row(ctx, &row, pbl_i18n_get("Side", data), text);
  snprintf(text, sizeof(text), "%d\u00b0/s", (int)data->speed.value);
  prv_draw_row(ctx, &row, pbl_i18n_get("Speed", data), text);
  snprintf(text, sizeof(text), "%d.%02d G", (int)(total / 1000), (int)(total % 1000 / 10));
  prv_draw_row(ctx, &row, pbl_i18n_get("Force", data), text);
  const int32_t change = data->change.value;
  snprintf(text, sizeof(text), "%d.%02d G", (int)(change / 1000), (int)(change % 1000 / 10));
  prv_draw_row(ctx, &row, pbl_i18n_get("Change", data), text);

  prv_draw_gauge(ctx, GRect(row.origin.x, row.origin.y + 6, row.size.w, 8), change, trigger, shake);
  row.origin.y += 18;

  const int16_t inset = PBL_IF_ROUND_ELSE(20, 0);
  row.origin.x += inset;
  row.size.w -= 2 * inset;
  snprintf(text, sizeof(text), "%d / %d / %d", (int)(info.movements - data->start.movements),
           (int)(info.raises - data->start.raises), (int)(info.shakes - data->start.shakes));
  graphics_draw_text(ctx, pbl_i18n_get("Moves / Raises / Shakes", data),
                     fonts_get_system_font(FONT_KEY_GOTHIC_14), row,
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);
  row.origin.y += 14;
  graphics_draw_text(ctx, text, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD), row,
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);
}

// Settings of the detection
////////////////////////////

typedef enum {
  TuningItemTilt,
  TuningItemSide,
  TuningItemTrigger,
#ifdef CONFIG_ACCEL_SENSITIVITY
  TuningItemShake,
#endif
  TuningItemReset,
  TuningItem_Count,
} TuningItem;

typedef struct {
  SettingsCallbacks callbacks;
  char text[24];
} TuningData;

//! The next of a few values, back to the first after the last
static uint8_t prv_next(const uint8_t *values, size_t count, uint8_t current) {
  for (size_t i = 0; i < count; i++) {
    if (values[i] > current) {
      return values[i];
    }
  }
  return values[0];
}

static void prv_tuning_draw_row(SettingsCallbacks *context, GContext *ctx, const Layer *cell_layer,
                                uint16_t row, bool selected) {
  TuningData *data = (TuningData *)context;
  const RaiseTuning tuning = backlight_get_raise_tuning();
  const char *title = nullptr;
  const char *subtitle = data->text;
  int32_t mg;

  switch ((TuningItem)row) {
    case TuningItemTilt:
      title = pbl_i18n_noop("Least Tilt");
      snprintf(data->text, sizeof(data->text), "%d\u00b0", tuning.tilt_min);
      break;
    case TuningItemSide:
      title = pbl_i18n_noop("Most Side Tilt");
      snprintf(data->text, sizeof(data->text), "%d\u00b0", tuning.side_max);
      break;
    case TuningItemTrigger:
      title = pbl_i18n_noop("Movement Trigger");
      mg = prv_mm_s2_to_mg(tuning.trigger * RAISE_TRIGGER_STEP_MM_S2);
      snprintf(data->text, sizeof(data->text), "%d.%02d G", (int)(mg / 1000),
               (int)(mg % 1000 / 10));
      break;
#ifdef CONFIG_ACCEL_SENSITIVITY
    case TuningItemShake:
      title = pbl_i18n_noop("Shake Trigger");
      mg = prv_mm_s2_to_mg(accel_manager_get_shake_threshold());
      snprintf(data->text, sizeof(data->text), "%d.%02d G", (int)(mg / 1000),
               (int)(mg % 1000 / 10));
      break;
#endif
    default:
      title = pbl_i18n_noop("Reset Raise");
      subtitle = nullptr;
      break;
  }
  menu_cell_basic_draw(ctx, cell_layer, pbl_i18n_get(title, data), subtitle, nullptr);
}

static void prv_tuning_select_click(SettingsCallbacks *context, uint16_t row) {
  static const uint8_t s_tilts[] = {6, 9, 12, 15, 20, 25, 30, 40};
  static const uint8_t s_sides[] = {15, 20, 25, 30, 40, 50, 60};
  static const uint8_t s_triggers[] = {1, 2, 3, 4, 6, RAISE_TRIGGER_MAX};
  RaiseTuning tuning = backlight_get_raise_tuning();

  switch ((TuningItem)row) {
    case TuningItemTilt:
      tuning.tilt_min = prv_next(s_tilts, PBL_ARRAY_SIZE(s_tilts), tuning.tilt_min);
      break;
    case TuningItemSide:
      tuning.side_max = prv_next(s_sides, PBL_ARRAY_SIZE(s_sides), tuning.side_max);
      break;
    case TuningItemTrigger:
      tuning.trigger = prv_next(s_triggers, PBL_ARRAY_SIZE(s_triggers), tuning.trigger);
      break;
#ifdef CONFIG_ACCEL_SENSITIVITY
    case TuningItemShake: {
      // The values of Motion Sensitivity
      static const uint8_t s_sensitivities[] = {10, 25, 40, 55, 70, 85, 100};
      shell_prefs_set_motion_sensitivity(prv_next(s_sensitivities, PBL_ARRAY_SIZE(s_sensitivities),
                                                  shell_prefs_get_motion_sensitivity()));
      settings_menu_mark_dirty(SettingsMenuItemDisplay);
      return;
    }
#endif
    default:
      tuning = RAISE_TUNING_DEFAULT;
      break;
  }
  backlight_set_raise_tuning(tuning);
  settings_menu_mark_dirty(SettingsMenuItemDisplay);
}

static uint16_t prv_tuning_num_rows(SettingsCallbacks *context) {
  return TuningItem_Count;
}

static void prv_tuning_deinit(SettingsCallbacks *context) {
  pbl_i18n_free_all(context);
  app_free(context);
}

static void prv_tuning_push(void) {
  TuningData *data = app_zalloc_check(sizeof(*data));
  data->callbacks = (SettingsCallbacks){
    .deinit = prv_tuning_deinit,
    .draw_row = prv_tuning_draw_row,
    .select_click = prv_tuning_select_click,
    .num_rows = prv_tuning_num_rows,
  };
  app_window_stack_push(settings_window_create_with_title(SettingsMenuItemDisplay,
                                                          pbl_i18n_noop("Raise"), &data->callbacks),
                        true /* animated */);
}

// Window
/////////

static void prv_reset(MotionTestData *data) {
  data->start = light_get_raise_info();
  data->raises = data->start.raises;
  data->change = (Peak){0};
  data->speed = (Peak){0};
  data->has_last = false;
  data->last_change = 0;
}

static void prv_reset_click(ClickRecognizerRef recognizer, void *context) {
  prv_reset(context);
}

static void prv_select_click(ClickRecognizerRef recognizer, void *context) {
  prv_tuning_push();
}

static void prv_click_config_provider(void *context) {
  window_single_click_subscribe(BUTTON_ID_UP, prv_reset_click);
  window_single_click_subscribe(BUTTON_ID_DOWN, prv_reset_click);
  window_single_click_subscribe(BUTTON_ID_SELECT, prv_select_click);
}

static void prv_appear(Window *window) {
  s_data = window_get_user_data(window);
  prv_reset(s_data);
  accel_raw_data_service_subscribe(SAMPLES_PER_UPDATE, prv_data_handler);
  accel_service_set_sampling_rate(SAMPLE_RATE);
}

static void prv_disappear(Window *window) {
  accel_data_service_unsubscribe();
  s_data = nullptr;
}

static void prv_unload(Window *window) {
  MotionTestData *data = window_get_user_data(window);
  pbl_i18n_free_all(data);
  window_deinit(window);
  app_free(data);
}

void settings_motion_test_push(void) {
  MotionTestData *data = app_zalloc_check(sizeof(*data));
  Window *window = &data->window;
  window_init(window, WINDOW_NAME("Motion Test"));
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

#endif // CONFIG_SENSOR_ACCEL
