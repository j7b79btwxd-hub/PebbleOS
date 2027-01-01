/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include <pbl/i18n/i18n.h>
#include <pbl/util/math.h>

#include <pebble/applib/app_malloc.h>
#include <pebble/applib/app_timer.h>
#include <pebble/applib/graphics/fonts.h>
#include <pebble/applib/graphics/graphics.h>
#include <pebble/apps/system/brightness_slider.h>
#include <pebble/graphics/ui/input.h>
#include <pebble/graphics/ui/recognizer/pan.h>
#include <pebble/graphics/ui/recognizer/touch_nav.h>
#include <pebble/graphics/ui/window.h>
#include <pebble/graphics/ui/window_manager.h>
#include <pebble/services/light.h>
#include <pebble/shell/prefs.h>
#include <pebble/shell/system_theme.h>
#include <pebble/ui/app_window_stack.h>
#include <pebble/ui/popup_frame.h>
#include <pebble/ui/popup_menu.h>

#define MAX_LEVELS LIGHT_MAX_FINE_LEVELS
//! With more hardware levels than this, they are not marked
#define MAX_MARKS 10

//! From the center of the handle at off to the one at the brightest
#define BAR_W    PBL_IF_ROUND_ELSE(160, 136)
#define BAR_H    30
#define HANDLE_R 12
#define LINE_H   4
#define LIT_H    12
#define MARK_W   3
//! The line starts a bit before off, to show its mark
#define LINE_EXTRA 8
#define VALUE_H    34
#define AUTO_W     104
#define AUTO_H     28
#define GAP        10
//! A finger may start this far from the bar
#define TOUCH_MARGIN 16
#define REPEAT_MS    100
#define LIVE_MS      200

typedef struct {
  Window window;
  PopupFrame frame;
  Layer layer;
  TouchNavWidgetNode touch_node;
  int16_t slide_start_x;
  uint8_t levels[MAX_LEVELS];
  uint8_t num_levels;
  uint8_t marks[MAX_LEVELS]; //!< positions of the hardware levels
  uint8_t num_marks;
  uint8_t position;     //!< of the handle: 0 is off, then the levels from 1. The maximum in Auto.
  uint8_t max_position; //!< of the handle in Auto
  uint8_t saved_max_position;
  uint8_t lit; //!< intensity shown now, below the handle when Auto chose it
  bool is_auto;
  bool off_confirmed; //!< The user agreed to turn the light off
  bool changed;
  // With a live ambient light
  bool has_lux;
  bool submitting; //!< once the last measure is done
  uint32_t lux;
  AppTimer *live_timer;
  const BrightnessSliderConfig *config;
} BrightnessSlider;

/////////////////////
// Value

static uint8_t prv_get_position(const uint8_t *levels, uint8_t num_levels, uint8_t intensity) {
  if (intensity == 0) {
    return 0;
  }
  // By the light it gives, as several intensities can look the same
  const uint8_t percent = light_get_output_percent(intensity);
  uint8_t i = 0;
  while (i + 1 < num_levels && light_get_output_percent(levels[i]) < percent) {
    i++;
  }
  return i + 1;
}

uint8_t brightness_slider_get_percent(uint8_t intensity) {
  uint8_t levels[MAX_LEVELS];
  const uint8_t num_levels = light_get_levels(levels, MAX_LEVELS);
  const uint8_t position = prv_get_position(levels, num_levels, intensity);
  return position ? light_get_output_percent(levels[position - 1]) : 0;
}

static void prv_init_marks(BrightnessSlider *slider) {
  uint8_t levels[MAX_LEVELS];
  const uint8_t count = light_get_hardware_levels(levels, MAX_LEVELS);
  if (count > MAX_MARKS) {
    return;
  }
  for (uint8_t i = 0; i < count; i++) {
    slider->marks[i] = prv_get_position(slider->levels, slider->num_levels, levels[i]);
  }
  slider->num_marks = count;
}

static uint8_t prv_get_intensity(const BrightnessSlider *slider) {
  return slider->position ? slider->levels[slider->position - 1] : 0;
}

//! Let Auto choose, and show what it chose below the maximum
static void prv_show_auto(BrightnessSlider *slider) {
  light_set_preview(0);
  light_enable_interaction(true);
  slider->lit = light_get_current_brightness_percent();
}

//! Light the display at the handle. It stays at the dimmest until the user agrees to turn it off.
static void prv_show_handle(BrightnessSlider *slider) {
  slider->lit = prv_get_intensity(slider);
  light_set_preview(slider->lit             ? slider->lit
                    : slider->off_confirmed ? LIGHT_PREVIEW_OFF
                                            : light_get_readable_intensity());
}

static void prv_save(BrightnessSlider *slider) {
  if (slider->config->submit) {
    return;
  }
  if (slider->position == 0 && !slider->off_confirmed) {
    slider->position = 1;
  }
  if (slider->config->has_auto && slider->max_position != slider->saved_max_position) {
    backlight_set_intensity(slider->levels[slider->max_position - 1]);
    slider->saved_max_position = slider->max_position;
  }
  if (slider->changed) {
    slider->config->save(prv_get_intensity(slider), slider->is_auto);
    slider->changed = false;
  }
}

static void prv_move(BrightnessSlider *slider, int position) {
  const bool can_be_off = slider->config->has_off && !slider->is_auto;
  position = PBL_CLAMP(position, can_be_off ? 0 : 1, slider->num_levels);
  if (position == slider->position) {
    return;
  }
  slider->position = (uint8_t)position;
  slider->off_confirmed = false;
  if (slider->is_auto) {
    slider->max_position = slider->position;
  }
  slider->changed = true;
  prv_show_handle(slider);
  layer_mark_dirty(&slider->layer);
}

static void prv_toggle_auto(BrightnessSlider *slider) {
  slider->is_auto = !slider->is_auto;
  slider->changed = true;
  if (slider->is_auto) {
    slider->position = slider->max_position;
    // Saved now, for Auto to use it
    prv_save(slider);
    prv_show_auto(slider);
  } else {
    prv_show_handle(slider);
  }
  layer_mark_dirty(&slider->layer);
}

/////////////////////
// Live ambient light

static void prv_live_tick(void *context) {
  BrightnessSlider *slider = context;
  slider->live_timer = nullptr;
  uint32_t lux;
  if (light_get_live_ambient(&lux)) {
    if (slider->submitting) {
      slider->config->submit(lux, prv_get_intensity(slider));
      app_window_stack_remove(&slider->window, true /* animated */);
      return;
    }
    if (!slider->has_lux && !slider->changed) {
      slider->position =
          prv_get_position(slider->levels, slider->num_levels, slider->config->suggest(lux));
      prv_show_handle(slider);
    }
    if (!slider->has_lux || lux != slider->lux) {
      layer_mark_dirty(&slider->layer);
    }
    slider->has_lux = true;
    slider->lux = lux;
  }
  slider->live_timer = app_timer_register(LIVE_MS, prv_live_tick, slider);
}

static void prv_submit(BrightnessSlider *slider) {
  if (slider->has_lux && !slider->submitting) {
    slider->submitting = true;
    light_measure_live_ambient();
    layer_mark_dirty(&slider->layer);
  }
}

/////////////////////
// Off

static const char *prv_get_off_label(uint16_t index, [[maybe_unused]] void *context) {
  return index == 0 ? pbl_i18n_noop("No, keep it on") : pbl_i18n_noop("Yes, turn it off");
}

static bool prv_select_off(uint16_t index, void *context) {
  BrightnessSlider *slider = context;
  slider->off_confirmed = (index == 1);
  return true;
}

//! Once the handle is released. Without a yes, it goes back to the dimmest when the popup closes.
static void prv_confirm_off(BrightnessSlider *slider) {
  static const PopupMenuConfig s_config = {
    .get_label = prv_get_off_label,
    .select = prv_select_off,
  };
  if (slider->position == 0 && !slider->off_confirmed &&
      app_window_stack_get_top_window() == &slider->window) {
    popup_menu_push(pbl_i18n_noop("Turn off backlight?"), nullptr, 2, &s_config, slider);
  }
}

/////////////////////
// Drawing

//! Below the slider: Auto, or the one that submits
static bool prv_has_button(const BrightnessSlider *slider) {
  return slider->config->has_auto || slider->config->submit;
}

static GRect prv_bar_rect(const BrightnessSlider *slider) {
  const GRect content = popup_frame_get_content(&slider->frame);
  const int16_t auto_h = prv_has_button(slider) ? GAP + AUTO_H : 0;
  const int16_t top = content.origin.y + (content.size.h - VALUE_H - GAP - BAR_H - auto_h) / 2;
  return GRect(content.origin.x + (content.size.w - BAR_W) / 2, top + VALUE_H + GAP, BAR_W, BAR_H);
}

static GRect prv_auto_rect(const BrightnessSlider *slider) {
  const GRect bar = prv_bar_rect(slider);
  return GRect(bar.origin.x + (BAR_W - AUTO_W) / 2, bar.origin.y + BAR_H + GAP, AUTO_W, AUTO_H);
}

static int16_t prv_get_x(const BrightnessSlider *slider, uint8_t position) {
  return prv_bar_rect(slider).origin.x + BAR_W * position / slider->num_levels;
}

static void prv_draw_line(GContext *ctx, int16_t from_x, int16_t to_x, int16_t center_y, int16_t h,
                          GColor color) {
  graphics_context_set_fill_color(ctx, color);
  graphics_fill_round_rect(ctx, &GRect(from_x, center_y - h / 2, to_x - from_x, h), h / 2,
                           GCornersAll);
}

static void prv_draw_mark(const BrightnessSlider *slider, GContext *ctx, uint8_t position) {
  const GRect bar = prv_bar_rect(slider);
  graphics_fill_rect(ctx, &GRect(prv_get_x(slider, position) - MARK_W / 2,
                                 bar.origin.y + (BAR_H - LIT_H) / 2, MARK_W, LIT_H));
}

static void prv_draw_bar(const BrightnessSlider *slider, GContext *ctx) {
  const GRect bar = prv_bar_rect(slider);
  const int16_t start_x = bar.origin.x - LINE_EXTRA;
  const GPoint handle = GPoint(prv_get_x(slider, slider->position), bar.origin.y + BAR_H / 2);
  const GColor highlight = shell_prefs_get_theme_highlight_color();
  prv_draw_line(ctx, start_x, bar.origin.x + BAR_W, handle.y, LINE_H,
                system_theme_is_dark_mode() ? GColorLightGray : GColorDarkGray);
  if (slider->lit > 0) {
    const uint8_t lit = prv_get_position(slider->levels, slider->num_levels, slider->lit);
    prv_draw_line(ctx, start_x, prv_get_x(slider, lit), handle.y, LIT_H, highlight);
  }

  graphics_context_set_fill_color(ctx, system_theme_get_bg_color());
  if (slider->num_marks > 0) {
    prv_draw_mark(slider, ctx, 0);
  }
  for (uint8_t i = 0; i < slider->num_marks; i++) {
    prv_draw_mark(slider, ctx, slider->marks[i]);
  }

  graphics_context_set_fill_color(ctx, system_theme_get_fg_color());
  graphics_fill_circle(ctx, handle, HANDLE_R);
  graphics_context_set_fill_color(ctx, highlight);
  graphics_fill_circle(ctx, handle, HANDLE_R - 3);
}

static void prv_draw_auto(const BrightnessSlider *slider, GContext *ctx) {
  const GRect rect = prv_auto_rect(slider);
  const GColor highlight = shell_prefs_get_theme_highlight_color();
  GColor text_color = system_theme_get_fg_color();
  if (slider->is_auto || slider->config->submit) {
    graphics_context_set_fill_color(ctx, highlight);
    graphics_fill_round_rect(ctx, &rect, AUTO_H / 2, GCornersAll);
    text_color = gcolor_legible_over(highlight);
  } else {
    graphics_context_set_stroke_color(ctx, text_color);
    graphics_context_set_stroke_width(ctx, 2);
    graphics_draw_round_rect(ctx, &rect, AUTO_H / 2);
  }
  graphics_context_set_text_color(ctx, text_color);
  const char *label = slider->is_auto ? pbl_i18n_noop("Auto: On") : pbl_i18n_noop("Auto: Off");
  if (slider->config->submit) {
    label = slider->submitting ? pbl_i18n_noop("Measuring") : pbl_i18n_noop("Add");
  }
  graphics_draw_text(ctx, pbl_i18n_get(label, slider),
                     fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
                     GRect(rect.origin.x, rect.origin.y + 1, AUTO_W, 22),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);
}

static void prv_update_proc(Layer *layer, GContext *ctx) {
  const BrightnessSlider *slider = window_get_user_data(layer_get_window(layer));
  const uint8_t percent = light_get_output_percent(prv_get_intensity(slider));
  const uint8_t lit_percent = light_get_output_percent(slider->lit);
  char value[32];
  if (slider->config->submit && !slider->has_lux) {
    snprintf(value, sizeof(value), "%s", pbl_i18n_get("Measuring", slider));
  } else if (slider->config->submit) {
    snprintf(value, sizeof(value), "%" PRIu32 " lux: %u%%", slider->lux, percent);
  } else if (slider->is_auto && (lit_percent == 0 || lit_percent == percent)) {
    snprintf(value, sizeof(value), pbl_i18n_get("Max %u%%", slider), percent);
  } else if (slider->is_auto) {
    snprintf(value, sizeof(value), pbl_i18n_get("%u%% (max %u%%)", slider), lit_percent, percent);
  } else if (percent > 0) {
    snprintf(value, sizeof(value), "%u%%", percent);
  } else {
    snprintf(value, sizeof(value), "%s", pbl_i18n_get("Off", slider));
  }
  const GRect content = popup_frame_get_content(&slider->frame);
  graphics_context_set_text_color(ctx, system_theme_get_fg_color());
  graphics_draw_text(ctx, value, fonts_get_system_font(FONT_KEY_GOTHIC_28_BOLD),
                     GRect(content.origin.x, prv_bar_rect(slider).origin.y - GAP - VALUE_H,
                           content.size.w, VALUE_H),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);
  prv_draw_bar(slider, ctx);
  if (prv_has_button(slider)) {
    prv_draw_auto(slider, ctx);
  }
}

/////////////////////
// Buttons

static void prv_select(BrightnessSlider *slider) {
  if (slider->config->submit) {
    prv_submit(slider);
  } else if (slider->config->has_auto) {
    prv_toggle_auto(slider);
  } else {
    app_window_stack_remove(&slider->window, true /* animated */);
  }
}

static void prv_click_up([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  BrightnessSlider *slider = context;
  prv_move(slider, slider->position + 1);
}

static void prv_click_down([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  BrightnessSlider *slider = context;
  prv_move(slider, slider->position - 1);
  prv_confirm_off(slider);
}

static void prv_click_select([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  prv_select(context);
}

static void prv_click_config([[maybe_unused]] void *context) {
  window_single_repeating_click_subscribe(BUTTON_ID_UP, REPEAT_MS, prv_click_up);
  window_single_repeating_click_subscribe(BUTTON_ID_DOWN, REPEAT_MS, prv_click_down);
  window_single_click_subscribe(BUTTON_ID_SELECT, prv_click_select);
}

/////////////////////
// Touch

#ifdef CONFIG_TOUCH
static void prv_move_to(BrightnessSlider *slider, int16_t x) {
  const int32_t from_left = PBL_MAX(x - prv_bar_rect(slider).origin.x, 0);
  const int position = (from_left * slider->num_levels + BAR_W / 2) / BAR_W;
  const uint8_t before = slider->position;
  prv_move(slider, position);
  if (slider->position != before) {
    graphics_input_haptic(GraphicsHaptic_TouchTick);
  }
}

static bool prv_is_on_bar(const BrightnessSlider *slider, GPoint point) {
  const GRect area = grect_inset(prv_bar_rect(slider), GEdgeInsets(-TOUCH_MARGIN));
  return grect_contains_point(&area, &point);
}

static void prv_tap(void *widget, GPoint point) {
  BrightnessSlider *slider = widget;
  const GRect auto_rect = prv_auto_rect(slider);
  if (prv_has_button(slider) && grect_contains_point(&auto_rect, &point)) {
    graphics_input_haptic(GraphicsHaptic_TouchTick);
    prv_select(slider);
  } else if (prv_is_on_bar(slider, point)) {
    prv_move_to(slider, point.x);
    prv_confirm_off(slider);
  }
}

static bool prv_slide_can_start(void *widget, GPoint point) {
  BrightnessSlider *slider = widget;
  slider->slide_start_x = point.x;
  return prv_is_on_bar(slider, point);
}

static void prv_slide_update(void *widget, [[maybe_unused]] int16_t delta_x) {
  BrightnessSlider *slider = widget;
  // delta_x leaves out the movement before the slide started, which would keep the handle behind
  const TouchNavState *state = window_manager_get_touch_nav_state();
  prv_move_to(slider,
              slider->slide_start_x + pan_recognizer_get_total_delta(state->widget_slide).x);
}

static void prv_slide_end(void *widget, int16_t delta_x, [[maybe_unused]] int16_t velocity_x) {
  // 0 if the slide was cancelled
  if (delta_x != 0) {
    prv_slide_update(widget, delta_x);
  }
  prv_confirm_off(widget);
}

static void prv_swipe([[maybe_unused]] void *widget, SwipeDirection direction) {
  if (direction == SwipeDirection_Right) {
    touch_nav_press_back(window_manager_get_touch_nav_state());
  }
}

static void prv_nop([[maybe_unused]] void *widget) {
}

static GPointReturn prv_get_base([[maybe_unused]] void *widget) {
  return GPointZero;
}

static void prv_pan_update([[maybe_unused]] void *widget, [[maybe_unused]] GPoint base,
                           [[maybe_unused]] GPoint delta) {
}

static void prv_pan_snap([[maybe_unused]] void *widget, [[maybe_unused]] GPoint base,
                         [[maybe_unused]] GPoint delta, [[maybe_unused]] GPoint velocity) {
}

static const TouchNavWidgetOps s_touch_ops = {
  .pan_started = prv_nop,
  .get_base_offset = prv_get_base,
  .pan_update = prv_pan_update,
  .pan_snap = prv_pan_snap,
  .pan_cancel = prv_nop,
  .tap = prv_tap,
  .swipe = prv_swipe,
  .slide_can_start = prv_slide_can_start,
  .slide_update = prv_slide_update,
  .slide_end = prv_slide_end,
};
#endif

/////////////////////
// Window

static void prv_load(Window *window) {
  BrightnessSlider *slider = window_get_user_data(window);
  Layer *root = window_get_root_layer(window);
  layer_add_child(root, &slider->frame.back);
  layer_init(&slider->layer, &root->bounds);
  layer_set_update_proc(&slider->layer, prv_update_proc);
  layer_add_child(root, &slider->layer);
  layer_add_child(root, &slider->frame.front);
#ifdef CONFIG_TOUCH
  touch_nav_registry_add(window_manager_get_touch_nav_state(), TouchNavWidgetType_Scroll,
                         &slider->touch_node, &slider->layer, &s_touch_ops, slider);
#endif
}

static void prv_appear(Window *window) {
  BrightnessSlider *slider = window_get_user_data(window);
  if (slider->position == 0 && !slider->off_confirmed) {
    // Back from the question without a yes
    slider->position = 1;
  }
  if (slider->is_auto) {
    prv_show_auto(slider);
  } else {
    prv_show_handle(slider);
  }
  if (slider->config->submit && !slider->live_timer) {
    light_set_live_ambient(true);
    slider->live_timer = app_timer_register(LIVE_MS, prv_live_tick, slider);
  }
}

static void prv_unload(Window *window) {
  BrightnessSlider *slider = window_get_user_data(window);
#ifdef CONFIG_TOUCH
  touch_nav_registry_remove(window_manager_get_touch_nav_state(), TouchNavWidgetType_Scroll,
                            &slider->touch_node);
#endif
  prv_save(slider);
  if (slider->live_timer) {
    app_timer_cancel(slider->live_timer);
  }
  light_set_live_ambient(false);
  light_set_preview(0);
  popup_frame_deinit(&slider->frame);
  layer_deinit(&slider->layer);
  pbl_i18n_free_all(slider);
  app_free(slider);
}

void brightness_slider_push(const char *title, KinoReel *icon, uint8_t intensity, bool is_auto,
                            const BrightnessSliderConfig *config) {
  BrightnessSlider *slider = app_zalloc_check(sizeof(*slider));
  slider->config = config;
  slider->num_levels = light_get_levels(slider->levels, MAX_LEVELS);
  slider->position = prv_get_position(slider->levels, slider->num_levels, intensity);
  slider->saved_max_position =
      prv_get_position(slider->levels, slider->num_levels, backlight_get_intensity());
  slider->max_position = slider->saved_max_position;
  prv_init_marks(slider);
  slider->is_auto = is_auto;
  slider->off_confirmed = (slider->position == 0);

  Window *window = &slider->window;
  window_init(window, WINDOW_NAME("Brightness"));
  window_set_user_data(window, slider);
  window_set_window_handlers(
      window, &(WindowHandlers){.load = prv_load, .appear = prv_appear, .unload = prv_unload});
  window_set_click_config_provider_with_context(window, prv_click_config, slider);
  popup_frame_init(&slider->frame, &window_get_root_layer(window)->bounds, POPUP_FRAME_HEADER_H,
                   pbl_i18n_get(title, slider), icon);
  app_window_stack_push(window, true /* animated */);
}
