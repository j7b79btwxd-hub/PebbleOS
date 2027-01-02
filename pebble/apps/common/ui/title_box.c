/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/i18n/i18n.h>
#include <pbl/kernel/compiler.h>
#include <pbl/util/math.h>

#include <pebble/applib/graphics/fonts.h>
#include <pebble/applib/graphics/graphics.h>
#include <pebble/shell/system_theme.h>
#include <pebble/ui/title_box.h>

//! Time to notice the box, then to read it
#define NOTICE_MS      500
#define READ_CHAR_MS   60
#define MIN_SHOW_MS    1000
#define MAX_SHOW_MS    8000
#define TEXT_BOX_W     190
#define PADDING_BOTTOM 4
#define BORDER_W       2
#define PADDING_X      10
#define CORNER         6
#define TEXT_H         24
#define BOX_H          (TEXT_H + 4 * BORDER_W)
#define THIN_BOX_H     24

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
  TitleBox *title_box = (TitleBox *)layer;
  const char *title_text = pbl_i18n_get(title_box->title, title_box);
  const char *text = title_box->text ? pbl_i18n_get(title_box->text, title_box) : nullptr;
  const GSize size = layer->bounds.size;
  int16_t w = TEXT_BOX_W;
  const int16_t title_h = title_box->center_y ? THIN_BOX_H : BOX_H;
  int16_t h = title_h;
  int16_t text_h = 0;
  if (text) {
    // A fixed width, that the text wraps in
    text_h = prv_draw_text(ctx, text, FONT_KEY_GOTHIC_18,
                           GRect(0, 0, TEXT_BOX_W - 2 * PADDING_X, size.h), false /* draw */);
    h += text_h + PADDING_BOTTOM;
  } else {
    const GSize title = graphics_text_layout_get_max_used_size(
        ctx, title_text, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
        GRect(0, 0, size.w, TEXT_H), GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter,
        nullptr);
    w = title.w + 2 * (PADDING_X + 2 * BORDER_W);
  }
  // A third of the room above and two thirds below, so a bit higher than the center
  const int16_t y = title_box->center_y ? title_box->center_y - h / 2 : (size.h - h) / 3;
  const GRect box = GRect((size.w - w) / 2, y, w, h);
  title_box->frame = box;
  // The outer border sets it apart from the list
  const GColor background = system_theme_get_bg_color();
  const GColor foreground = system_theme_get_fg_color();
  prv_fill(ctx, &box, 0, background);
  prv_fill(ctx, &box, BORDER_W, foreground);
  prv_fill(ctx, &box, 2 * BORDER_W, background);
  graphics_context_set_text_color(ctx, foreground);
  const int16_t top = box.origin.y + 2 * BORDER_W - 1 - (BOX_H - title_h) / 2;
  prv_draw_text(ctx, title_text, FONT_KEY_GOTHIC_18_BOLD,
                GRect(box.origin.x, top, box.size.w, TEXT_H), true /* draw */);
  if (text) {
    prv_draw_text(
        ctx, text, FONT_KEY_GOTHIC_18,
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
  if (box->hidden) {
    // Last, as it may free the box
    box->hidden(box->context);
  }
}

void title_box_init(TitleBox *box, Layer *root) {
  const GSize size = root->bounds.size;
  layer_init(&box->layer, &GRect(0, 0, size.w, size.h));
  layer_set_update_proc(&box->layer, prv_update_proc);
  layer_set_contains_point_override(&box->layer, prv_contains_no_point);
  layer_set_hidden(&box->layer, true);
  layer_add_child(root, &box->layer);
}

static uint32_t prv_get_show_ms(const char *title, const char *text) {
  const size_t length = pbl_i18n_get_length(title) + (text ? pbl_i18n_get_length(text) : 0);
  return PBL_CLAMP(NOTICE_MS + length * READ_CHAR_MS, MIN_SHOW_MS, MAX_SHOW_MS);
}

void title_box_show(TitleBox *box, const char *title, const char *text) {
  if (box->timer) {
    app_timer_cancel(box->timer);
  }
  box->title = title;
  box->text = text;
  box->timer = app_timer_register(prv_get_show_ms(title, text), prv_hide, box);
  layer_set_hidden(&box->layer, false);
  layer_mark_dirty(&box->layer);
}

bool title_box_dismiss(TitleBox *box) {
  if (!box->timer) {
    return false;
  }
  app_timer_cancel(box->timer);
  prv_hide(box);
  return true;
}

bool title_box_dismiss_at(TitleBox *box, GPoint point) {
  return grect_contains_point(&box->frame, &point) && title_box_dismiss(box);
}

void title_box_deinit(TitleBox *box) {
  if (box->timer) {
    app_timer_cancel(box->timer);
    box->timer = nullptr;
  }
  pbl_i18n_free_all(box);
  layer_deinit(&box->layer);
}
