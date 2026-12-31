/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/kernel/compiler.h>

#include <pebble/applib/graphics/fonts.h>
#include <pebble/applib/graphics/graphics.h>
#include <pebble/shell/system_theme.h>
#include <pebble/ui/title_box.h>

#define SHOW_MS        1000
#define SHOW_TEXT_MS   3000
#define TEXT_BOX_W     190
#define PADDING_BOTTOM 4
#define BORDER_W       2
#define PADDING_X      10
#define CORNER         6
#define TEXT_H         24
#define BOX_H          (TEXT_H + 4 * BORDER_W)

static void prv_fill(GContext *ctx, const GRect *box, int16_t inset, GColor color) {
  graphics_context_set_fill_color(ctx, color);
  const GRect rect = grect_inset(*box, GEdgeInsets(inset));
  graphics_fill_round_rect(ctx, &rect, CORNER - inset, GCornersAll);
}

static int16_t prv_draw_text(GContext *ctx, const char *text, const char *font_key, GRect rect,
                             bool draw) {
  const GFont font = fonts_get_system_font(font_key);
  if (draw) {
    graphics_draw_text(ctx, text, font, rect, GTextOverflowModeTrailingEllipsis,
                       GTextAlignmentCenter, nullptr);
  }
  return graphics_text_layout_get_max_used_size(ctx, text, font, rect,
                                                GTextOverflowModeTrailingEllipsis,
                                                GTextAlignmentCenter, nullptr)
      .h;
}

static void prv_update_proc(Layer *layer, GContext *ctx) {
  const TitleBox *title_box = (const TitleBox *)layer;
  const GSize size = layer->bounds.size;
  GRect box;
  int16_t text_h = 0;
  if (title_box->text) {
    // A fixed width, that the text wraps in
    text_h = prv_draw_text(ctx, title_box->text, FONT_KEY_GOTHIC_18,
                           GRect(0, 0, TEXT_BOX_W - 2 * PADDING_X, size.h), false /* draw */);
    const int16_t h = BOX_H + text_h + PADDING_BOTTOM;
    box = GRect((size.w - TEXT_BOX_W) / 2, (size.h - h) / 2, TEXT_BOX_W, h);
  } else {
    const GSize title = graphics_text_layout_get_max_used_size(
        ctx, title_box->title, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
        GRect(0, 0, size.w, TEXT_H), GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter,
        nullptr);
    const int16_t w = title.w + 2 * (PADDING_X + 2 * BORDER_W);
    box = GRect((size.w - w) / 2, size.h / 3 - BOX_H / 2, w, BOX_H);
  }
  // The outer border sets it apart from the list
  const GColor background = system_theme_get_bg_color();
  const GColor foreground = system_theme_get_fg_color();
  prv_fill(ctx, &box, 0, background);
  prv_fill(ctx, &box, BORDER_W, foreground);
  prv_fill(ctx, &box, 2 * BORDER_W, background);
  graphics_context_set_text_color(ctx, foreground);
  const int16_t top = box.origin.y + 2 * BORDER_W - 1;
  prv_draw_text(ctx, title_box->title, FONT_KEY_GOTHIC_18_BOLD,
                GRect(box.origin.x, top, box.size.w, TEXT_H), true /* draw */);
  if (title_box->text) {
    prv_draw_text(
        ctx, title_box->text, FONT_KEY_GOTHIC_18,
        GRect(box.origin.x + PADDING_X, top + TEXT_H - 2, box.size.w - 2 * PADDING_X, text_h + 4),
        true /* draw */);
  }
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
  layer_init(&box->layer, &GRect(0, 0, size.w, size.h));
  layer_set_update_proc(&box->layer, prv_update_proc);
  layer_set_contains_point_override(&box->layer, prv_contains_no_point);
  layer_set_hidden(&box->layer, true);
  layer_add_child(root, &box->layer);
}

static void prv_show(TitleBox *box, const char *title, const char *text, uint32_t time_ms) {
  if (box->timer) {
    app_timer_cancel(box->timer);
  }
  box->title = title;
  box->text = text;
  box->timer = app_timer_register(time_ms, prv_hide, box);
  layer_set_hidden(&box->layer, false);
  layer_mark_dirty(&box->layer);
}

void title_box_show(TitleBox *box, const char *title) {
  prv_show(box, title, nullptr, SHOW_MS);
}

void title_box_show_text(TitleBox *box, const char *title, const char *text) {
  prv_show(box, title, text, SHOW_TEXT_MS);
}

void title_box_deinit(TitleBox *box) {
  if (box->timer) {
    app_timer_cancel(box->timer);
    box->timer = nullptr;
  }
  layer_deinit(&box->layer);
}
