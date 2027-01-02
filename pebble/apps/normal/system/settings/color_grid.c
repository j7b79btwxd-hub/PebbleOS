/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "color_grid.h"

#include <stdio.h>
#include <stdlib.h>

#include <pbl/util/size.h>

#include <pebble/applib/app_malloc.h>
#include <pebble/applib/graphics/fonts.h>
#include <pebble/applib/graphics/graphics.h>
#include <pebble/applib/graphics/text.h>
#include <pebble/applib/touch_service.h>
#include <pebble/ui/ui.h>

#define NUM_COLORS  64
#define OPAQUE_ARGB 0xC0

//! The grid has 2 x 2 blocks, one for each level of red. In a block, green goes down, blue right.
#define BLOCK_SIDE 4
#define BLOCK_GAP  4
#define CELL_SIDE  PBL_IF_RECT_ELSE(23, 21)
#define GRID_SIDE  (2 * BLOCK_SIDE * CELL_SIDE + BLOCK_GAP)

#define REPEAT_MS    100
#define SWIPE_MIN_PX 30

#define SQUARE_SIDE 20
#define SQUARE_GAP  16

//! The color index is its ARGB8 code without the alpha bits
#define COLOR_NAME(id, name) [GColor##id##ARGB8 & 0x3F] = name

//! Names of the SDK, not translated so that they can be looked up
static const char *const s_names[] = {
  COLOR_NAME(Black, "Black"),
  COLOR_NAME(OxfordBlue, "Oxford Blue"),
  COLOR_NAME(DukeBlue, "Duke Blue"),
  COLOR_NAME(Blue, "Blue"),
  COLOR_NAME(DarkGreen, "Dark Green"),
  COLOR_NAME(MidnightGreen, "Midnight Green"),
  COLOR_NAME(CobaltBlue, "Cobalt Blue"),
  COLOR_NAME(BlueMoon, "Blue Moon"),
  COLOR_NAME(IslamicGreen, "Islamic Green"),
  COLOR_NAME(JaegerGreen, "Jaeger Green"),
  COLOR_NAME(TiffanyBlue, "Tiffany Blue"),
  COLOR_NAME(VividCerulean, "Vivid Cerulean"),
  COLOR_NAME(Green, "Green"),
  COLOR_NAME(Malachite, "Malachite"),
  COLOR_NAME(MediumSpringGreen, "Medium Spring Green"),
  COLOR_NAME(Cyan, "Cyan"),
  COLOR_NAME(BulgarianRose, "Bulgarian Rose"),
  COLOR_NAME(ImperialPurple, "Imperial Purple"),
  COLOR_NAME(Indigo, "Indigo"),
  COLOR_NAME(ElectricUltramarine, "Electric Ultramarine"),
  COLOR_NAME(ArmyGreen, "Army Green"),
  COLOR_NAME(DarkGray, "Dark Gray"),
  COLOR_NAME(Liberty, "Liberty"),
  COLOR_NAME(VeryLightBlue, "Very Light Blue"),
  COLOR_NAME(KellyGreen, "Kelly Green"),
  COLOR_NAME(MayGreen, "May Green"),
  COLOR_NAME(CadetBlue, "Cadet Blue"),
  COLOR_NAME(PictonBlue, "Picton Blue"),
  COLOR_NAME(BrightGreen, "Bright Green"),
  COLOR_NAME(ScreaminGreen, "Screamin Green"),
  COLOR_NAME(MediumAquamarine, "Medium Aquamarine"),
  COLOR_NAME(ElectricBlue, "Electric Blue"),
  COLOR_NAME(DarkCandyAppleRed, "Dark Candy Apple Red"),
  COLOR_NAME(JazzberryJam, "Jazzberry Jam"),
  COLOR_NAME(Purple, "Purple"),
  COLOR_NAME(VividViolet, "Vivid Violet"),
  COLOR_NAME(WindsorTan, "Windsor Tan"),
  COLOR_NAME(RoseVale, "Rose Vale"),
  COLOR_NAME(Purpureus, "Purpureus"),
  COLOR_NAME(LavenderIndigo, "Lavender Indigo"),
  COLOR_NAME(Limerick, "Limerick"),
  COLOR_NAME(Brass, "Brass"),
  COLOR_NAME(LightGray, "Light Gray"),
  COLOR_NAME(BabyBlueEyes, "Baby Blue Eyes"),
  COLOR_NAME(SpringBud, "Spring Bud"),
  COLOR_NAME(Inchworm, "Inchworm"),
  COLOR_NAME(MintGreen, "Mint Green"),
  COLOR_NAME(Celeste, "Celeste"),
  COLOR_NAME(Red, "Red"),
  COLOR_NAME(Folly, "Folly"),
  COLOR_NAME(FashionMagenta, "Fashion Magenta"),
  COLOR_NAME(Magenta, "Magenta"),
  COLOR_NAME(Orange, "Orange"),
  COLOR_NAME(SunsetOrange, "Sunset Orange"),
  COLOR_NAME(BrilliantRose, "Brilliant Rose"),
  COLOR_NAME(ShockingPink, "Shocking Pink"),
  COLOR_NAME(ChromeYellow, "Chrome Yellow"),
  COLOR_NAME(Rajah, "Rajah"),
  COLOR_NAME(Melon, "Melon"),
  COLOR_NAME(RichBrilliantLavender, "Rich Brilliant Lavender"),
  COLOR_NAME(Yellow, "Yellow"),
  COLOR_NAME(Icterine, "Icterine"),
  COLOR_NAME(PastelYellow, "Pastel Yellow"),
  COLOR_NAME(White, "White"),
};
static_assert(PBL_ARRAY_SIZE(s_names) == NUM_COLORS, "");

typedef struct {
  Window grid_window;
  Window color_window;
  uint8_t selected;
  bool hide_info; //!< Only the color, without anything over it
#ifdef CONFIG_TOUCH
  GPoint touch_start;
  GPoint touch_last;
  bool is_touched;
#endif
} ColorGridData;

static GColor prv_get_color(uint8_t index) {
  return (GColor){.argb = OPAQUE_ARGB | index};
}

static void prv_draw_text(GContext *ctx, const GRect *bounds, int16_t y, const char *font_key,
                          const char *text) {
  graphics_draw_text(ctx, text, fonts_get_system_font(font_key), GRect(0, y, bounds->size.w, 32),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);
}

static GRect prv_get_cell(const GRect *bounds, uint8_t index) {
  const GColor color = prv_get_color(index);
  const int16_t left = (bounds->size.w - GRID_SIDE) / 2;
  // A rectangular screen has its free space below the grid
  const int16_t top = PBL_IF_RECT_ELSE(left, (bounds->size.h - GRID_SIDE) / 2);
  const int16_t block = BLOCK_SIDE * CELL_SIDE + BLOCK_GAP;
  return GRect(left + (color.r % 2) * block + color.b * CELL_SIDE,
               top + (color.r / 2) * block + color.g * CELL_SIDE, CELL_SIDE, CELL_SIDE);
}

static void prv_fill_frame(GContext *ctx, const GRect *cell, int16_t outset, GColor color) {
  graphics_context_set_fill_color(ctx, color);
  graphics_fill_rect(ctx, &GRect(cell->origin.x - outset, cell->origin.y - outset,
                                 cell->size.w + 2 * outset, cell->size.h + 2 * outset));
}

static void prv_grid_update_proc(Layer *layer, GContext *ctx) {
  const ColorGridData *data = window_get_user_data(layer_get_window(layer));
  const GRect *bounds = &layer->bounds;

  graphics_context_set_fill_color(ctx, GColorBlack);
  graphics_fill_rect(ctx, bounds);
  for (uint8_t i = 0; i < NUM_COLORS; i++) {
    const GRect cell = prv_get_cell(bounds, i);
    prv_fill_frame(ctx, &cell, 0, prv_get_color(i));
  }
  // Black would not show on the background
  graphics_context_set_stroke_color(ctx, GColorDarkGray);
  const GRect first = prv_get_cell(bounds, 0);
  graphics_draw_rect(ctx, &first);

  const GRect cell = prv_get_cell(bounds, data->selected);
  prv_fill_frame(ctx, &cell, 3, GColorWhite);
  prv_fill_frame(ctx, &cell, 1, GColorBlack);
  prv_fill_frame(ctx, &cell, 0, prv_get_color(data->selected));

  const GRect last = prv_get_cell(bounds, NUM_COLORS - 1);
  graphics_context_set_text_color(ctx, GColorWhite);
  prv_draw_text(ctx, bounds, grect_get_max_y(&last) + PBL_IF_RECT_ELSE(1, -1),
                PBL_IF_RECT_ELSE(FONT_KEY_GOTHIC_24_BOLD, FONT_KEY_GOTHIC_18_BOLD),
                s_names[data->selected]);
}

static void prv_draw_square(GContext *ctx, int16_t x, int16_t y, GColor color) {
  graphics_context_set_stroke_color(ctx, color);
  graphics_draw_rect(ctx, &GRect(x, y, SQUARE_SIDE, SQUARE_SIDE));
  graphics_draw_rect(ctx, &GRect(x + 1, y + 1, SQUARE_SIDE - 2, SQUARE_SIDE - 2));
}

static void prv_color_update_proc(Layer *layer, GContext *ctx) {
  const ColorGridData *data = window_get_user_data(layer_get_window(layer));
  const GRect *bounds = &layer->bounds;
  const GColor color = prv_get_color(data->selected);

  graphics_context_set_fill_color(ctx, color);
  graphics_fill_rect(ctx, bounds);
  if (data->hide_info) {
    return;
  }

  const int16_t top = bounds->size.h / 2 - 74;
  const unsigned int red = color.r * 0x55;
  const unsigned int green = color.g * 0x55;
  const unsigned int blue = color.b * 0x55;
  char text[24];

  graphics_context_set_text_color(ctx, gcolor_legible_over(color));
  prv_draw_text(ctx, bounds, top, FONT_KEY_GOTHIC_24_BOLD, s_names[data->selected]);
  snprintf(text, sizeof(text), "#%02X%02X%02X", red, green, blue);
  prv_draw_text(ctx, bounds, top + 28, FONT_KEY_GOTHIC_28_BOLD, text);
  snprintf(text, sizeof(text), "RGB %u, %u, %u", red, green, blue);
  prv_draw_text(ctx, bounds, top + 62, FONT_KEY_GOTHIC_18_BOLD, text);
  snprintf(text, sizeof(text), "ARGB8 0x%02X", color.argb);
  prv_draw_text(ctx, bounds, top + 84, FONT_KEY_GOTHIC_18_BOLD, text);

  const int16_t left = (bounds->size.w - 2 * SQUARE_SIDE - SQUARE_GAP) / 2;
  prv_draw_square(ctx, left, top + 118, GColorBlack);
  prv_draw_square(ctx, left + SQUARE_SIDE + SQUARE_GAP, top + 118, GColorWhite);
}

static void prv_move(Window *window, int step) {
  ColorGridData *data = window_get_user_data(window);
  data->selected = (data->selected + NUM_COLORS + step) % NUM_COLORS;
  layer_mark_dirty(&window->layer);
}

static void prv_select(Window *window) {
  ColorGridData *data = window_get_user_data(window);
  if (window == &data->grid_window) {
    data->hide_info = false;
    app_window_stack_push(&data->color_window, true /* animated */);
  } else {
    data->hide_info = !data->hide_info;
    layer_mark_dirty(&window->layer);
  }
}

static void prv_up_handler(ClickRecognizerRef recognizer, void *context) {
  prv_move(context, -1);
}

static void prv_down_handler(ClickRecognizerRef recognizer, void *context) {
  prv_move(context, 1);
}

static void prv_select_handler(ClickRecognizerRef recognizer, void *context) {
  prv_select(context);
}

static void prv_click_config_provider(void *context) {
  window_single_repeating_click_subscribe(BUTTON_ID_UP, REPEAT_MS, prv_up_handler);
  window_single_repeating_click_subscribe(BUTTON_ID_DOWN, REPEAT_MS, prv_down_handler);
  window_single_click_subscribe(BUTTON_ID_SELECT, prv_select_handler);
}

#ifdef CONFIG_TOUCH
static void prv_handle_tap(Window *window, GPoint point) {
  ColorGridData *data = window_get_user_data(window);
  if (window == &data->grid_window) {
    uint8_t index;
    for (index = 0; index < NUM_COLORS; index++) {
      const GRect cell = prv_get_cell(&window->layer.bounds, index);
      if (grect_contains_point(&cell, &point)) {
        break;
      }
    }
    if (index == NUM_COLORS) {
      return;
    }
    data->selected = index;
    layer_mark_dirty(&window->layer);
  }
  prv_select(window);
}

static void prv_handle_swipe(Window *window, int dx, int dy) {
  const ColorGridData *data = window_get_user_data(window);
  if (abs(dx) > abs(dy)) {
    if (dx > 0) {
      app_window_stack_remove(window, true /* animated */);
    }
  } else if (window == &data->color_window) {
    prv_move(window, (dy < 0) ? 1 : -1);
  }
}

static void prv_touch_handler(const TouchEvent *event, void *context) {
  Window *window = context;
  ColorGridData *data = window_get_user_data(window);
  if (event->type != TouchEvent_Liftoff) {
    data->touch_last = GPoint(event->x, event->y);
    if (event->type == TouchEvent_Touchdown) {
      data->touch_start = data->touch_last;
      data->is_touched = !event->non_navigational;
    }
    return;
  }
  // The coordinates of a liftoff mean nothing
  if (!data->is_touched) {
    return;
  }
  data->is_touched = false;
  const int dx = data->touch_last.x - data->touch_start.x;
  const int dy = data->touch_last.y - data->touch_start.y;
  if (abs(dx) >= SWIPE_MIN_PX || abs(dy) >= SWIPE_MIN_PX) {
    prv_handle_swipe(window, dx, dy);
  } else {
    prv_handle_tap(window, data->touch_start);
  }
}
#endif

static void prv_appear(Window *window) {
#ifdef CONFIG_TOUCH
  ColorGridData *data = window_get_user_data(window);
  data->is_touched = false;
  touch_service_subscribe(prv_touch_handler, window);
#endif
}

static void prv_disappear(Window *window) {
#ifdef CONFIG_TOUCH
  touch_service_unsubscribe();
#endif
}

static void prv_grid_unload(Window *window) {
  ColorGridData *data = window_get_user_data(window);
  window_deinit(&data->color_window);
  window_deinit(&data->grid_window);
  app_free(data);
}

static void prv_init_window(ColorGridData *data, Window *window, LayerUpdateProc update_proc,
                            WindowHandler unload) {
  window_set_user_data(window, data);
  layer_set_update_proc(&window->layer, update_proc);
  window_set_click_config_provider_with_context(window, prv_click_config_provider, window);
  window_set_window_handlers(window, &(WindowHandlers){
                                       .appear = prv_appear,
                                       .disappear = prv_disappear,
                                       .unload = unload,
                                     });
}

void settings_color_grid_push(void) {
  ColorGridData *data = app_zalloc_check(sizeof(*data));
  window_init(&data->grid_window, WINDOW_NAME("Color Grid"));
  window_init(&data->color_window, WINDOW_NAME("Color"));
  prv_init_window(data, &data->grid_window, prv_grid_update_proc, prv_grid_unload);
  prv_init_window(data, &data->color_window, prv_color_update_proc, nullptr);
  app_window_stack_push(&data->grid_window, true /* animated */);
}
