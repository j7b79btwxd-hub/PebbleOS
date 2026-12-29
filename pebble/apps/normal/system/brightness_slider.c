/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <stdio.h>
#include <string.h>

#include <pbl/util/math.h>

#include <pebble/applib/app_malloc.h>
#include <pebble/applib/graphics/fonts.h>
#include <pebble/applib/graphics/graphics.h>
#include <pebble/apps/system/brightness_slider.h>
#include <pebble/graphics/ui/input.h>
#include <pebble/graphics/ui/recognizer/touch_nav.h>
#include <pebble/graphics/ui/window.h>
#include <pebble/graphics/ui/window_manager.h>
#include <pebble/services/light.h>
#include <pebble/shell/prefs.h>
#include <pebble/shell/system_theme.h>
#include <pebble/ui/app_window_stack.h>
#include <pebble/ui/popup_frame.h>

#define MAX_LEVELS 20
//! With more steps than this, the bar is drawn in one piece
#define MAX_SEGMENTS 10

#define BAR_W   PBL_IF_ROUND_ELSE(156, 140)
#define BAR_H   34
#define VALUE_H 34
#define AUTO_W  104
#define AUTO_H  28
#define GAP     10
//! A finger may start this far from the bar
#define TOUCH_MARGIN 14
#define REPEAT_MS    100

typedef struct {
  Window window;
  PopupFrame frame;
  Layer layer;
  TouchNavWidgetNode touch_node;
  int16_t slide_start_x;
  uint8_t levels[MAX_LEVELS];
  uint8_t num_levels;
  uint8_t position; //!< 0 is off, then the levels from 1
  bool is_auto;
  bool changed;
  const BrightnessSliderConfig *config;
} BrightnessSlider;

/////////////////////
// Value

static uint8_t prv_get_position(const uint8_t *levels, uint8_t num_levels, uint8_t intensity) {
  if (intensity == 0) {
    return 0;
  }
  uint8_t i = 0;
  while (i + 1 < num_levels && levels[i] < intensity) {
    i++;
  }
  return i + 1;
}

uint8_t brightness_slider_get_percent(uint8_t intensity) {
  uint8_t levels[MAX_LEVELS];
  const uint8_t num_levels = light_get_levels(levels, MAX_LEVELS);
  return (uint8_t)(prv_get_position(levels, num_levels, intensity) * 100 / num_levels);
}

static void prv_show_brightness(const BrightnessSlider *slider) {
  if (slider->is_auto) {
    light_set_preview(0);
    light_enable_interaction(true);
  } else {
    // Off is shown as the dimmest, to still see the slider
    light_set_preview(slider->levels[PBL_MAX(slider->position, 1) - 1]);
  }
}

static void prv_set(BrightnessSlider *slider, int position, bool is_auto) {
  position = PBL_CLAMP(position, slider->config->has_off ? 0 : 1, slider->num_levels);
  if (is_auto) {
    // As bright as it gets in Auto
    position = prv_get_position(slider->levels, slider->num_levels, backlight_get_intensity());
  }
  if (position == slider->position && is_auto == slider->is_auto) {
    return;
  }
  slider->position = (uint8_t)position;
  slider->is_auto = is_auto;
  slider->changed = true;
  prv_show_brightness(slider);
  layer_mark_dirty(&slider->layer);
}

/////////////////////
// Drawing

static GRect prv_bar_rect(const BrightnessSlider *slider) {
  const GRect content = popup_frame_get_content(&slider->frame);
  const int16_t auto_h = slider->config->has_auto ? GAP + AUTO_H : 0;
  const int16_t top = content.origin.y + (content.size.h - VALUE_H - GAP - BAR_H - auto_h) / 2;
  return GRect(content.origin.x + (content.size.w - BAR_W) / 2, top + VALUE_H + GAP, BAR_W, BAR_H);
}

static GRect prv_auto_rect(const BrightnessSlider *slider) {
  const GRect bar = prv_bar_rect(slider);
  return GRect(bar.origin.x + (BAR_W - AUTO_W) / 2, bar.origin.y + BAR_H + GAP, AUTO_W, AUTO_H);
}

static void prv_draw_bar(const BrightnessSlider *slider, GContext *ctx) {
  const GRect bar = prv_bar_rect(slider);
  const bool dark = system_theme_is_dark_mode();
  const GColor empty = dark ? GColorDarkGray : GColorLightGray;
  graphics_context_set_fill_color(ctx, empty);
  graphics_fill_round_rect(ctx, &bar, BAR_H / 2, GCornersAll);

  // The filled part keeps the round ends of the bar
  GRect filled = bar;
  filled.size.w = BAR_W * slider->position / slider->num_levels;
  const bool full = (slider->position == slider->num_levels);
  graphics_context_set_fill_color(ctx, shell_prefs_get_theme_highlight_color());
  if (filled.size.w >= BAR_H) {
    graphics_fill_round_rect(ctx, &filled, BAR_H / 2, full ? GCornersAll : GCornersLeft);
  } else if (filled.size.w > 0) {
    // Too narrow for a round end: cut it out of one
    const GRect saved_clip = ctx->draw_state.clip_box;
    grect_clip(&ctx->draw_state.clip_box, &filled);
    graphics_fill_round_rect(ctx, &bar, BAR_H / 2, GCornersLeft);
    ctx->draw_state.clip_box = saved_clip;
  }

  if (slider->num_levels <= MAX_SEGMENTS) {
    graphics_context_set_fill_color(ctx, system_theme_get_bg_color());
    for (int16_t i = 1; i < slider->num_levels; i++) {
      const int16_t x = bar.origin.x + BAR_W * i / slider->num_levels;
      graphics_fill_rect(ctx, &GRect(x - 1, bar.origin.y, 2, BAR_H));
    }
  }
}

static void prv_draw_auto(const BrightnessSlider *slider, GContext *ctx) {
  const GRect rect = prv_auto_rect(slider);
  const GColor highlight = shell_prefs_get_theme_highlight_color();
  GColor text_color = system_theme_get_fg_color();
  if (slider->is_auto) {
    graphics_context_set_fill_color(ctx, highlight);
    graphics_fill_round_rect(ctx, &rect, AUTO_H / 2, GCornersAll);
    text_color = gcolor_legible_over(highlight);
  } else {
    graphics_context_set_stroke_color(ctx, text_color);
    graphics_context_set_stroke_width(ctx, 2);
    graphics_draw_round_rect(ctx, &rect, AUTO_H / 2);
  }
  graphics_context_set_text_color(ctx, text_color);
  graphics_draw_text(ctx, slider->is_auto ? "Auto: On" : "Auto: Off",
                     fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
                     GRect(rect.origin.x, rect.origin.y + 1, AUTO_W, 22),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);
}

static void prv_update_proc(Layer *layer, GContext *ctx) {
  const BrightnessSlider *slider = window_get_user_data(layer_get_window(layer));
  char value[8] = "Off";
  if (slider->is_auto) {
    strcpy(value, "Auto");
  } else if (slider->position > 0) {
    snprintf(value, sizeof(value), "%u%%", slider->position * 100U / slider->num_levels);
  }
  const GRect bar = prv_bar_rect(slider);
  graphics_context_set_text_color(ctx, system_theme_get_fg_color());
  graphics_draw_text(ctx, value, fonts_get_system_font(FONT_KEY_GOTHIC_28_BOLD),
                     GRect(bar.origin.x, bar.origin.y - GAP - VALUE_H, BAR_W, VALUE_H),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);
  prv_draw_bar(slider, ctx);
  if (slider->config->has_auto) {
    prv_draw_auto(slider, ctx);
  }
}

/////////////////////
// Buttons

static void prv_select(BrightnessSlider *slider) {
  if (slider->config->has_auto) {
    prv_set(slider, slider->position, !slider->is_auto);
  } else {
    app_window_stack_remove(&slider->window, true /* animated */);
  }
}

static void prv_click_up([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  BrightnessSlider *slider = context;
  prv_set(slider, slider->position + 1, false);
}

static void prv_click_down([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  BrightnessSlider *slider = context;
  prv_set(slider, slider->position - 1, false);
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
  const int32_t from_left = x - prv_bar_rect(slider).origin.x;
  // Off is left of the bar. The finger is on the step that it fills.
  const int position =
      (from_left <= 0) ? 0 : PBL_DIV_ROUND_UP(from_left * slider->num_levels, BAR_W);
  const uint8_t before = slider->position;
  prv_set(slider, position, false);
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
  if (slider->config->has_auto && grect_contains_point(&auto_rect, &point)) {
    graphics_input_haptic(GraphicsHaptic_TouchTick);
    prv_select(slider);
  } else if (prv_is_on_bar(slider, point)) {
    prv_move_to(slider, point.x);
  }
}

static bool prv_slide_can_start(void *widget, GPoint point) {
  BrightnessSlider *slider = widget;
  slider->slide_start_x = point.x;
  return prv_is_on_bar(slider, point);
}

static void prv_slide_update(void *widget, int16_t delta_x) {
  BrightnessSlider *slider = widget;
  prv_move_to(slider, slider->slide_start_x + delta_x);
}

static void prv_slide_end(void *widget, int16_t delta_x, [[maybe_unused]] int16_t velocity_x) {
  // 0 if the slide was cancelled
  if (delta_x != 0) {
    prv_slide_update(widget, delta_x);
  }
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
  prv_show_brightness(slider);
}

static void prv_unload(Window *window) {
  BrightnessSlider *slider = window_get_user_data(window);
#ifdef CONFIG_TOUCH
  touch_nav_registry_remove(window_manager_get_touch_nav_state(), TouchNavWidgetType_Scroll,
                            &slider->touch_node);
#endif
  if (slider->changed) {
    const uint8_t position = slider->position;
    slider->config->save(position ? slider->levels[position - 1] : 0, slider->is_auto);
  }
  light_set_preview(0);
  popup_frame_deinit(&slider->frame);
  layer_deinit(&slider->layer);
  app_free(slider);
}

void brightness_slider_push(const char *title, KinoReel *icon, uint8_t intensity, bool is_auto,
                            const BrightnessSliderConfig *config) {
  BrightnessSlider *slider = app_zalloc_check(sizeof(*slider));
  slider->config = config;
  slider->num_levels = light_get_levels(slider->levels, MAX_LEVELS);
  slider->position = prv_get_position(slider->levels, slider->num_levels, intensity);
  slider->is_auto = is_auto;

  Window *window = &slider->window;
  window_init(window, WINDOW_NAME("Brightness"));
  window_set_user_data(window, slider);
  window_set_window_handlers(window, &(WindowHandlers){.load = prv_load, .unload = prv_unload});
  window_set_click_config_provider_with_context(window, prv_click_config, slider);
  popup_frame_init(&slider->frame, &window_get_root_layer(window)->bounds, POPUP_FRAME_HEADER_H,
                   title, icon);
  app_window_stack_push(window, true /* animated */);
}
