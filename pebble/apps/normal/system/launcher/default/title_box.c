/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "title_box.h"

#include <pbl/kernel/compiler.h>

#include <pebble/applib/graphics/fonts.h>
#include <pebble/applib/graphics/graphics.h>
#include <pebble/shell/system_theme.h>

#define SHOW_MS   1000
#define BORDER_W  2
#define PADDING_X 10
#define CORNER    6
#define TEXT_H    24
#define BOX_H     (TEXT_H + 4 * BORDER_W)

static void prv_fill(GContext *ctx, const GRect *box, int16_t inset, GColor color) {
  graphics_context_set_fill_color(ctx, color);
  const GRect rect = grect_inset(*box, GEdgeInsets(inset));
  graphics_fill_round_rect(ctx, &rect, CORNER - inset, GCornersAll);
}

static void prv_update_proc(Layer *layer, GContext *ctx) {
  const TitleBox *title_box = (const TitleBox *)layer;
  const GSize size = layer->bounds.size;
  const GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
  const GSize text = graphics_text_layout_get_max_used_size(
      ctx, title_box->title, font, GRect(0, 0, size.w, TEXT_H), GTextOverflowModeTrailingEllipsis,
      GTextAlignmentCenter, nullptr);
  const int16_t w = text.w + 2 * (PADDING_X + 2 * BORDER_W);
  const GRect box = GRect((size.w - w) / 2, 0, w, size.h);
  // The outer border sets it apart from the list
  const GColor background = system_theme_get_bg_color();
  const GColor foreground = system_theme_get_fg_color();
  prv_fill(ctx, &box, 0, background);
  prv_fill(ctx, &box, BORDER_W, foreground);
  prv_fill(ctx, &box, 2 * BORDER_W, background);
  graphics_context_set_text_color(ctx, foreground);
  graphics_draw_text(ctx, title_box->title, font, GRect(0, 2 * BORDER_W - 1, size.w, TEXT_H),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);
}

static bool prv_contains_no_point([[maybe_unused]] const Layer *layer,
                                  [[maybe_unused]] const GPoint *point) {
  return false;
}

static void prv_hide(void *context) {
  TitleBox *box = context;
  box->timer = nullptr;
  layer_set_hidden(&box->layer, true);
}

void title_box_init(TitleBox *box, Layer *root) {
  const GSize size = root->bounds.size;
  layer_init(&box->layer, &GRect(0, size.h / 3 - BOX_H / 2, size.w, BOX_H));
  layer_set_update_proc(&box->layer, prv_update_proc);
  layer_set_contains_point_override(&box->layer, prv_contains_no_point);
  layer_set_hidden(&box->layer, true);
  layer_add_child(root, &box->layer);
}

void title_box_show(TitleBox *box, const char *title) {
  if (box->timer) {
    app_timer_cancel(box->timer);
  }
  box->title = title;
  box->timer = app_timer_register(SHOW_MS, prv_hide, box);
  layer_set_hidden(&box->layer, false);
  layer_mark_dirty(&box->layer);
}

void title_box_deinit(TitleBox *box) {
  if (box->timer) {
    app_timer_cancel(box->timer);
    box->timer = nullptr;
  }
  layer_deinit(&box->layer);
}
