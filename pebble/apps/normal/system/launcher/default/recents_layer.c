/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "recents_layer.h"

#include <stddef.h>
#include <string.h>

#include <pbl/util/math.h>

#include <pebble/applib/graphics/fonts.h>
#include <pebble/applib/graphics/graphics.h>
#include <pebble/graphics/animation/gdraw_command_transforms.h>
#include <pebble/graphics/draw/gcontext.h>
#include <pebble/process_management/app_install_manager.h>
#include <pebble/process_management/app_manager.h>
#include <pebble/services/clock.h>
#include <pebble/shell/prefs.h>
#include <pebble/shell/system_theme.h>
#include <pebble/ui/kino/reel_pdci.h>
#include <pebble/ui/kino/reel_tint.h>
#include <pebble/ui/popup_frame.h>
#include <pebble/ui/separator.h>

#define THUMB_W RECENT_APPS_THUMB_W
#define THUMB_H RECENT_APPS_THUMB_H
//! Icons that are drawings are made smaller, to fit in a title bar
#define ICON_SIZE     21
#define ICON_SIZE_MAX 25
//! Line below the title bar of a card
#define CARD_LINE_H 2
//! The time at the top, and the border above the menu
#define TIME_H   22
#define BORDER_H 3

#if PBL_ROUND
//! A card is a circle, with the screenshot at its center
#define CARD_W     168
#define CARD_H     CARD_W
#define THUMB_LEFT ((CARD_W - THUMB_W) / 2)
#define THUMB_TOP  THUMB_LEFT
//! Top of the first newer card, once an older one is selected: most of its title is above the menu
#define NEWER_TOP 215
//! And of the ones before it, which are out of the way
#define NEWER_HIDDEN_TOP 270
//! Depth of the band with the icon and name at the top of a card
#define CARD_BAND_H 44
//! With a rounded separator, whose arc is as curved for a card as the launcher's for the display
#define CARD_ROUNDED_BAND_H 50
#define CARD_ARC_RADIUS     97
//! How far the menu moves down when the stack opens
#define MENU_SHIFT 150
//! Where the menu rests, while its first row is selected and otherwise
#define REST_TOP 27
#define REST_MIN 0
//! The text that is there without recent apps
#define EMPTY_TOP   40
#define EMPTY_INSET 44
//! What stays at the top when the menu scrolls: the time and the separator
#define STICKY_H 30
//! A straight separator bends into the arc over this distance, until only the time is left
#define MORPH_H 28
#else
//! A card is a rectangle, with a title bar above the screenshot
#define CARD_W           120
#define CARD_H           152
#define CARD_CORNER      8
#define CARD_BAND_H      28
#define THUMB_LEFT       ((CARD_W - THUMB_W) / 2)
#define THUMB_TOP        CARD_BAND_H
#define NEWER_TOP        194
#define NEWER_HIDDEN_TOP 240
#define MENU_SHIFT       218
#define REST_TOP         78
#define REST_MIN         STICKY_H
#define EMPTY_TOP        22
#define EMPTY_INSET      16
#define STICKY_H         26
#endif

//! Width of the outline of the selected card
#define SELECTION_W 5
#define HALO_W      2

#define HUNDRED      100
#define ANIMATION_MS 180

//! Screen y of the top of the first row, where the menu starts hiding the cards
static int16_t prv_menu_layer_top(const LauncherMenuLayer *menu) {
  const ScrollLayer *scroll = &menu->menu_layer.scroll_layer;
  GRect frame;
  layer_get_global_frame(&scroll->layer, &frame);
  return frame.origin.y + scroll_layer_get_content_offset((ScrollLayer *)scroll).y;
}

static int16_t prv_menu_top(const RecentsLayer *recents) {
  return prv_menu_layer_top(recents->menu);
}

//! How far the menu is scrolled away from its first row; the cards scroll with it
static int16_t prv_scrolled(const RecentsLayer *recents) {
#if PBL_ROUND
  // The first row rests at the center
  const LauncherMenuLayerStyle *style = launcher_menu_layer_get_style();
  const int16_t rest_top = (recents->layer.bounds.size.h - style->focused_cell_height) / 2;
#else
  const int16_t rest_top = 0;
#endif
  return rest_top + recents->menu->container_layer.frame.origin.y - prv_menu_top(recents);
}

//! How much of a card shows above the next one, by how far behind the front one it is. The title of
//! the first one is free, and the older they are the more they are hidden.
static int16_t prv_gap(int behind, bool open) {
  switch (behind) {
    case 1:
      // The ring around the selected card takes some
      return open ? PBL_IF_ROUND_ELSE(38, 31) : PBL_IF_ROUND_ELSE(33, 24);
    case 2:
      return open ? PBL_IF_ROUND_ELSE(20, 13) : PBL_IF_ROUND_ELSE(16, 6);
    default:
      return PBL_IF_ROUND_ELSE(8, 4);
  }
}

//! The stack from a card on: the oldest is always just below the time
static int16_t prv_stack_top(const RecentsLayer *recents, int index, int front, bool open) {
  int16_t top = TIME_H;
  for (int behind = index - front + 1; behind < recents->count - front; behind++) {
    top += prv_gap(behind, open);
  }
  return top;
}

//! As the menu scrolls up the cards pile up below the time
static int16_t prv_card_top_closed(const RecentsLayer *recents, int index) {
  const int16_t top = prv_stack_top(recents, index, 0, false /* open */);
  return PBL_MAX(top - prv_scrolled(recents), TIME_H);
}

static int16_t prv_card_top_selected(const RecentsLayer *recents, int index, int selected) {
  if (index < selected) {
    return (index == selected - 1) ? NEWER_TOP : NEWER_HIDDEN_TOP;
  }
  const int16_t top = prv_stack_top(recents, index, selected, true /* open */);
  // Without older cards that need the room, the selected one is at the center
  return (index == selected) ? PBL_MAX(top, (recents->layer.bounds.size.h - CARD_H) / 2) : top;
}

static int16_t prv_card_top(const RecentsLayer *recents, int index) {
  const int from = recents->position / HUNDRED;
  const int to = PBL_MIN(from + 1, recents->count - 1);
  const int32_t from_top = prv_card_top_selected(recents, index, from);
  const int32_t to_top = prv_card_top_selected(recents, index, to);
  const int32_t open = from_top + (to_top - from_top) * (recents->position % HUNDRED) / HUNDRED;
  const int32_t closed = prv_card_top_closed(recents, index);
  return (int16_t)(closed + (open - closed) * recents->open_amount / HUNDRED);
}

#if PBL_ROUND
//! @return The row of a card where the arc of its title bar meets its outline
static int16_t prv_card_arc_top(void) {
  const int32_t arc_center = CARD_ROUNDED_BAND_H - CARD_ARC_RADIUS;
  const int32_t card_r = CARD_W / 2;
  const int32_t d = card_r - arc_center;
  return (int16_t)(arc_center +
                   (CARD_ARC_RADIUS * CARD_ARC_RADIUS - card_r * card_r + d * d) / (2 * d));
}

static void prv_draw_card_band(GContext *ctx, int16_t left, int16_t top, int16_t band_h,
                               GColor color) {
  const bool rounded = separator_is_rounded();
  const int16_t middle = left + CARD_W / 2;
  const int16_t full_h = rounded ? prv_card_arc_top() : band_h;
  graphics_context_set_fill_color(ctx, color);
  for (int16_t y = 0; y < full_h; y++) {
    if (!rounded && y == band_h - CARD_LINE_H) {
      graphics_context_set_fill_color(ctx, separator_get_line_color());
    }
    const int16_t half = recent_apps_circle_half_width(CARD_W, y);
    graphics_fill_rect(ctx, &GRect(middle - half, top + y, 2 * half, 1));
  }
  if (!rounded) {
    return;
  }
  // Below, the arc is inside of the card
  const GRect saved_clip = ctx->draw_state.clip_box;
  const GRect arc = GRect(left, top + full_h, CARD_W, band_h - full_h);
  grect_clip(&ctx->draw_state.clip_box, &arc);
  separator_fill_header(ctx, middle, top + band_h, CARD_ARC_RADIUS, color);
  separator_draw_line(ctx, middle, top + band_h, CARD_ARC_RADIUS, CARD_LINE_H + 1,
                      separator_get_line_color());
  ctx->draw_state.clip_box = saved_clip;
}

static void prv_fill_card(GContext *ctx, int16_t left, int16_t top) {
  graphics_fill_circle(ctx, GPoint(left + CARD_W / 2, top + CARD_W / 2), CARD_W / 2 - 1);
}

//! @param grow How far the middle of the line is outside of the card
static void prv_draw_card_outline(GContext *ctx, int16_t left, int16_t top, int16_t grow) {
  graphics_draw_circle(ctx, GPoint(left + CARD_W / 2, top + CARD_W / 2), CARD_W / 2 + grow);
}
#else
static void prv_draw_card_band(GContext *ctx, int16_t left, int16_t top, int16_t band_h,
                               GColor color) {
  graphics_context_set_fill_color(ctx, color);
  graphics_fill_round_rect(ctx, &GRect(left, top, CARD_W, band_h), CARD_CORNER, GCornersTop);
  graphics_context_set_fill_color(ctx, separator_get_line_color());
  graphics_fill_rect(ctx, &GRect(left, top + band_h - CARD_LINE_H, CARD_W, CARD_LINE_H));
}

static void prv_fill_card(GContext *ctx, int16_t left, int16_t top) {
  graphics_fill_round_rect(ctx, &GRect(left, top, CARD_W, CARD_H), CARD_CORNER, GCornersAll);
}

static void prv_draw_card_outline(GContext *ctx, int16_t left, int16_t top, int16_t grow) {
  const GRect rect = grect_inset(GRect(left, top, CARD_W, CARD_H), GEdgeInsets(-grow));
  graphics_draw_round_rect(ctx, &rect, CARD_CORNER + grow);
}
#endif

//! Mix a row of a screenshot with what is around it, in a checkerboard
static void prv_dim_row(uint8_t *row, int16_t y) {
  for (int16_t x = y & 1; x < THUMB_W; x += 2) {
    if (row[x] != GColorClearARGB8) {
      row[x] = GColorDarkGrayARGB8;
    }
  }
}

static void prv_draw_card(GContext *ctx, const RecentCard *card, int16_t left, int16_t top,
                          bool selected) {
  const GColor band_color = system_theme_get_bg_color();
  const GColor text_color = system_theme_get_fg_color();
  graphics_context_set_fill_color(ctx, GColorDarkGray);
  prv_fill_card(ctx, left, top);

  // Screenshot, one row at a time as it is stored compressed
  static uint8_t s_row[THUMB_W];
  RecentAppsThumbReader reader;
  const GBitmap row_bitmap = {
    .addr = s_row,
    .row_size_bytes = THUMB_W,
    .info.format = GBitmapFormat8Bit,
    .info.version = GBITMAP_VERSION_CURRENT,
    .bounds = GRect(0, 0, THUMB_W, 1),
  };
#if PBL_ROUND
  const int16_t band_h = separator_is_rounded() ? CARD_ROUNDED_BAND_H : CARD_BAND_H;
  // The sides of a rounded title bar show more of the screenshot
  const int16_t first_row = separator_is_rounded() ? prv_card_arc_top() : band_h;
#else
  const int16_t band_h = CARD_BAND_H;
  const int16_t first_row = THUMB_TOP;
#endif
  graphics_context_set_compositing_mode(ctx, GCompOpSet);
  if (recent_apps_thumb_open(card->recent_index, &reader)) {
    // Rows below the clip box do not show, and the ones above still have to be read
    const GRect *clip = &ctx->draw_state.clip_box;
    const int16_t end = PBL_MIN(THUMB_TOP + THUMB_H, grect_get_max_y(clip) - top);
    for (int16_t y = THUMB_TOP; y < end; y++) {
      recent_apps_thumb_read_row(&reader, s_row);
      if (y >= first_row) {
        if (!selected) {
          prv_dim_row(s_row, y);
        }
        const GRect row_rect = GRect(left + THUMB_LEFT, top + y, THUMB_W, 1);
        graphics_draw_bitmap_in_rect(ctx, &row_bitmap, &row_rect);
      }
    }
  }

  prv_draw_card_band(ctx, left, top, band_h, band_color);

  graphics_context_set_stroke_color(ctx, GColorBlack);
  graphics_context_set_stroke_width(ctx, 3);
  prv_draw_card_outline(ctx, left, top, -1);
  if (selected) {
    // A white halo around it, to stand out from any background
    graphics_context_set_stroke_color(ctx, GColorWhite);
    graphics_context_set_stroke_width(ctx, HALO_W + 1);
    prv_draw_card_outline(ctx, left, top, 1 + SELECTION_W + HALO_W / 2);
    graphics_context_set_stroke_color(ctx, shell_prefs_get_theme_highlight_color());
    graphics_context_set_stroke_width(ctx, SELECTION_W);
    prv_draw_card_outline(ctx, left, top, 1 + SELECTION_W / 2);
  }

  // Icon and name, centered together in the band
  const int16_t middle_y = top + (band_h - CARD_LINE_H) / 2 + 1;
  const GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD);
  const GSize icon = card->icon ? kino_reel_get_size(card->icon) : GSizeZero;
  const int16_t icon_w = card->icon ? icon.w + 4 : 0;
  const int16_t max_band_w =
      PBL_IF_ROUND_ELSE(2 * recent_apps_circle_half_width(CARD_W, 16), CARD_W);
  const int16_t max_text_w = max_band_w - icon_w - 10;
  const GSize text_size = graphics_text_layout_get_max_used_size(
      ctx, card->name, font, GRect(0, 0, max_text_w, 18), GTextOverflowModeTrailingEllipsis,
      GTextAlignmentLeft, nullptr);
  const int16_t x = left + (CARD_W - icon_w - text_size.w) / 2;
  if (card->icon) {
    const GPoint origin = GPoint(x, middle_y - icon.h / 2);
    kino_reel_draw_tinted(card->icon, ctx, origin, text_color);
  }
  graphics_context_set_text_color(ctx, text_color);
  graphics_draw_text(ctx, card->name, font, GRect(x + icon_w, middle_y - 9, text_size.w + 1, 18),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, nullptr);
}

static GColor prv_background_color(void) {
  return system_theme_is_dark_mode() ? GColorDarkGray : GColorLightGray;
}

static void prv_fill_background(const RecentsLayer *recents, GContext *ctx, const GRect *rect) {
  if (recents->open) {
    popup_frame_fill_accent_tint(ctx, rect);
    return;
  }
  graphics_context_set_fill_color(ctx, prv_background_color());
  graphics_fill_rect(ctx, rect);
}

static void prv_draw_time(GContext *ctx, int16_t width) {
  char time[10];
  clock_copy_time_string(time, sizeof(time));
  graphics_context_set_text_color(ctx, system_theme_get_fg_color());
  graphics_draw_text(ctx, time, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
                     GRect(0, 0, width, TIME_H), GTextOverflowModeTrailingEllipsis,
                     GTextAlignmentCenter, nullptr);
}

static void prv_draw_empty(const RecentsLayer *recents, GContext *ctx) {
  const int16_t width = recents->layer.bounds.size.w;
  const int16_t inset = EMPTY_INSET;
  const GRect saved_clip = ctx->draw_state.clip_box;
  const GRect below_time = GRect(0, TIME_H, width, recents->layer.bounds.size.h);
  grect_clip(&ctx->draw_state.clip_box, &below_time);
  graphics_context_set_text_color(ctx, system_theme_get_fg_color());
  graphics_draw_text(ctx, "Recently opened apps will display here",
                     fonts_get_system_font(FONT_KEY_GOTHIC_18),
                     GRect(inset, EMPTY_TOP - prv_scrolled(recents), width - 2 * inset, 44),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);
  ctx->draw_state.clip_box = saved_clip;
}

//! @return How round the separator is, in hundredths
static int32_t prv_curve([[maybe_unused]] int16_t bottom) {
  if (separator_is_rounded()) {
    return HUNDRED;
  }
#if PBL_ROUND
  return PBL_CLAMP((STICKY_H + MORPH_H - bottom) * HUNDRED / MORPH_H, 0, HUNDRED);
#else
  return 0;
#endif
}

//! @return Half the width of a circle at some distance from its lowest point
static int32_t prv_half_chord(int32_t radius, int32_t distance) {
  return (distance <= 0) ? 0 : integer_sqrt(distance * (2 * radius - distance));
}

//! The separator between straight and rounded, and the background of the menu below it
static void prv_draw_bent_separator(GContext *ctx, int16_t width, int16_t bottom, int32_t curve,
                                    GColor line_color) {
  const int32_t radius = SEPARATOR_RADIUS * HUNDRED / curve;
  const int16_t middle = width / 2;
  for (int16_t i = 0; i < bottom; i++) {
    const int16_t outer = (int16_t)PBL_MIN(prv_half_chord(radius, i + 1), middle);
    const int16_t inner =
        (int16_t)PBL_MIN(prv_half_chord(radius - BORDER_H, i + 1 - BORDER_H), middle);
    if (inner == middle) {
      break;
    }
    const int16_t y = bottom - 1 - i;
    graphics_context_set_fill_color(ctx, system_theme_get_bg_color());
    graphics_fill_rect(ctx, &GRect(0, y, middle - outer, 1));
    graphics_fill_rect(ctx, &GRect(middle + outer, y, middle - outer, 1));
    graphics_context_set_fill_color(ctx, line_color);
    graphics_fill_rect(ctx, &GRect(middle - outer, y, outer - inner, 1));
    graphics_fill_rect(ctx, &GRect(middle + inner, y, outer - inner, 1));
  }
}

//! The time alone, over the rows that scroll below it
static void prv_draw_sticky(const RecentsLayer *recents, GContext *ctx) {
  const int16_t width = recents->layer.bounds.size.w;
  if (prv_curve(STICKY_H) == HUNDRED) {
    separator_fill_header(ctx, width / 2, STICKY_H, SEPARATOR_RADIUS, prv_background_color());
  } else {
    prv_fill_background(recents, ctx, &GRect(0, 0, width, STICKY_H));
  }
}

//! What is between the top of the display and the separator
static void prv_draw_content(const RecentsLayer *recents, GContext *ctx, int16_t bottom,
                             int32_t curve) {
  const int16_t width = recents->layer.bounds.size.w;
  prv_fill_background(recents, ctx, &GRect(0, 0, width, bottom));
  if (recents->count == 0) {
    prv_draw_empty(recents, ctx);
  }
  for (int i = recents->count - 1; i >= 0; i--) {
    const int16_t top = prv_card_top(recents, i);
    const bool covered = i > 0 && prv_card_top(recents, i - 1) == top;
    if (top < bottom && !covered) {
      prv_draw_card(ctx, &recents->cards[i], (width - CARD_W) / 2, top,
                    recents->open && i == recents->selected);
    }
  }
  if (curve == HUNDRED) {
    separator_fill_outside(ctx, width / 2, bottom, system_theme_get_bg_color());
  }
}

static void prv_update_proc(Layer *layer, GContext *ctx) {
  const RecentsLayer *recents = (const RecentsLayer *)layer;
  const int16_t width = layer->bounds.size.w;
  const int16_t menu_top = prv_menu_top(recents);
  const int16_t bottom = PBL_MAX(menu_top, STICKY_H);
  // Black, or white in dark mode
  const GColor line_color = system_theme_get_fg_color();
  const int32_t curve = prv_curve(bottom);

  // The menu's first row covers the cards
  const GRect saved_clip = ctx->draw_state.clip_box;
  const GRect header = GRect(0, 0, width, bottom);
  grect_clip(&ctx->draw_state.clip_box, &header);
  if (menu_top >= STICKY_H) {
    prv_draw_content(recents, ctx, bottom, curve);
  } else {
    prv_draw_sticky(recents, ctx);
  }
  if (curve == HUNDRED) {
    separator_draw_line(ctx, width / 2, bottom, SEPARATOR_RADIUS, BORDER_H, line_color);
  } else if (curve > 0) {
    prv_draw_bent_separator(ctx, width, bottom, curve, line_color);
  } else {
    graphics_context_set_fill_color(ctx, line_color);
    graphics_fill_rect(ctx, &GRect(0, bottom - BORDER_H, width, BORDER_H));
  }
  prv_draw_time(ctx, width);
  ctx->draw_state.clip_box = saved_clip;
}

/////////////////////
// Opening and stepping

//! @return The menu makes more room while its first row is selected
static bool prv_can_preview(const RecentsLayer *recents) {
#if PBL_ROUND
  // The first row, at half of the display, leaves enough for one app
  return recents->count > 1;
#else
  return true;
#endif
}

static bool prv_wants_preview(const RecentsLayer *recents) {
  return recents->menu_at_top && prv_can_preview(recents);
}

static void prv_place_menu(RecentsLayer *recents) {
  const int32_t rest = REST_MIN + (REST_TOP - REST_MIN) * recents->preview_amount / HUNDRED;
  recents->menu->resting_offset = (int16_t)rest;
  Layer *container = &recents->menu->container_layer;
  GRect frame = container->frame;
  frame.origin.y = (int16_t)(rest + (MENU_SHIFT - rest) * recents->open_amount / HUNDRED);
  layer_set_frame(container, &frame);
  layer_mark_dirty(&recents->layer);
}

static void prv_animation_update(Animation *animation, const AnimationProgress progress) {
  RecentsLayer *recents = animation_get_context(animation);
  const int32_t amount = (int32_t)progress * HUNDRED / ANIMATION_NORMALIZED_MAX;
  const int32_t open_to = recents->open ? HUNDRED : 0;
  const int32_t position_to = recents->selected * HUNDRED;
  recents->open_amount =
      (int16_t)(recents->open_from + (open_to - recents->open_from) * amount / HUNDRED);
  recents->position =
      (int16_t)(recents->position_from + (position_to - recents->position_from) * amount / HUNDRED);

  const int32_t preview_to = prv_wants_preview(recents) ? HUNDRED : 0;
  recents->preview_amount =
      (int16_t)(recents->preview_from + (preview_to - recents->preview_from) * amount / HUNDRED);
  prv_place_menu(recents);
}

static void prv_animation_stopped(Animation *animation, [[maybe_unused]] bool finished,
                                  void *context) {
  RecentsLayer *recents = context;
  if (recents->animation == animation) {
    recents->animation = nullptr;
  }
}

static void prv_animate(RecentsLayer *recents) {
  static const AnimationImplementation s_impl = {.update = prv_animation_update};
  if (recents->animation) {
    animation_unschedule(recents->animation);
  }
  recents->open_from = recents->open_amount;
  recents->position_from = recents->position;
  recents->preview_from = recents->preview_amount;
  Animation *animation = animation_create();
  recents->animation = animation;
  animation_set_implementation(animation, &s_impl);
  animation_set_duration(animation, ANIMATION_MS);
  animation_set_curve(animation, AnimationCurveEaseOut);
  animation_set_handlers(animation, (AnimationHandlers){.stopped = prv_animation_stopped}, recents);
  animation_schedule(animation);
}

//! Only one thing looks selected: a card, or a row of the menu
static void prv_hide_menu_highlight(RecentsLayer *recents, bool hide) {
  MenuLayer *menu_layer = &recents->menu->menu_layer;
  if (hide) {
    memcpy(recents->menu_highlight, menu_layer->highlight_colors, sizeof(recents->menu_highlight));
    recents->menu_highlight_follows_theme = menu_layer->highlight_colors_follow_theme;
    memcpy(menu_layer->highlight_colors, menu_layer->normal_colors,
           sizeof(menu_layer->normal_colors));
    menu_layer->highlight_colors_follow_theme = false;
  } else {
    memcpy(menu_layer->highlight_colors, recents->menu_highlight, sizeof(recents->menu_highlight));
    menu_layer->highlight_colors_follow_theme = recents->menu_highlight_follows_theme;
  }
  recents->menu->selection_hidden = hide;
}

bool recents_layer_set_open(RecentsLayer *recents, bool open) {
  if (recents->count == 0) {
    return false;
  }
  if (recents->open != open) {
    recents->open = open;
    prv_hide_menu_highlight(recents, open);
    recents->selected = 0;
    prv_animate(recents);
    recents->open_changed(open, recents->context);
  }
  return true;
}

void recents_layer_set_menu_at_top(RecentsLayer *recents, bool at_top) {
  if (recents->menu_at_top == at_top) {
    return;
  }
  recents->menu_at_top = at_top;
  if (prv_can_preview(recents)) {
    prv_animate(recents);
  }
}

void recents_layer_step(RecentsLayer *recents, bool older) {
  if (!older && recents->selected == 0) {
    recents_layer_set_open(recents, false);
    return;
  }
  if (older && recents->selected + 1 >= recents->count) {
    return;
  }
  recents->selected = (uint8_t)(recents->selected + (older ? 1 : -1));
  prv_animate(recents);
}

static void prv_launch(const RecentCard *card) {
  app_manager_put_launch_app_event(&(AppLaunchEventConfig){
    .id = card->id,
    .common.reason = APP_LAUNCH_USER,
    .common.button = BUTTON_ID_SELECT,
  });
}

void recents_layer_launch_selected(RecentsLayer *recents) {
  if (recents->count > 0) {
    prv_launch(&recents->cards[recents->selected]);
  }
}

/////////////////////
// Touch

static bool prv_contains_point(const Layer *layer, const GPoint *point) {
  const RecentsLayer *recents = (const RecentsLayer *)layer;
  return recents->open || point->y < prv_menu_top(recents);
}

//! The touch search stops at the menu if it takes a point, so it has to leave the cards' ones
static bool prv_menu_contains_point(const Layer *layer, const GPoint *point) {
  static_assert(offsetof(LauncherMenuLayer, container_layer) == 0, "layer is the menu");
  const LauncherMenuLayer *menu = (const LauncherMenuLayer *)layer;
  return !menu->selection_hidden && point->y >= prv_menu_layer_top(menu);
}

static void prv_tap(GPoint point, void *context) {
  RecentsLayer *recents = context;
  if (point.y >= prv_menu_top(recents)) {
    recents_layer_set_open(recents, false);
    return;
  }
  // Newer cards are on top, so they are hit first
  for (int i = 0; i < recents->count; i++) {
    const int32_t dx = point.x - recents->layer.bounds.size.w / 2;
    const int32_t dy = point.y - (prv_card_top(recents, i) + CARD_H / 2);
#if PBL_ROUND
    const bool hit = dx * dx + dy * dy <= (CARD_W / 2) * (CARD_W / 2);
#else
    const bool hit = PBL_ABS(dx) <= CARD_W / 2 && PBL_ABS(dy) <= CARD_H / 2;
#endif
    if (hit) {
      prv_launch(&recents->cards[i]);
      return;
    }
  }
}

static void prv_swipe(SwipeDirection direction, void *context) {
  RecentsLayer *recents = context;
  // As for a menu, the finger moves the content: down shows what is above, the older cards
  if (recents->open) {
    if (direction == SwipeDirection_Right) {
      recents_layer_set_open(recents, false);
    } else if (direction != SwipeDirection_Left) {
      recents_layer_step(recents, direction == SwipeDirection_Down);
    }
  } else if (direction == SwipeDirection_Down) {
    recents_layer_set_open(recents, true);
  } else if (direction == SwipeDirection_Up) {
    menu_layer_set_selected_next(&recents->menu->menu_layer, false /* up */, MenuRowAlignCenter,
                                 true /* animated */);
  } else if (direction == SwipeDirection_Right) {
    recents->back(recents->context);
  }
}

/////////////////////
// Setup

//! Load an icon in a size that fits in a title bar. Only drawings can be resized, not bitmaps.
static KinoReel *prv_load_icon(const AppMenuNode *node) {
  KinoReel *icon = kino_reel_create_with_resource_system(node->app_num, node->icon_resource_id);
  GDrawCommandImage *image = icon ? kino_reel_get_gdraw_command_image(icon) : nullptr;
  if (!image) {
    return icon;
  }
  const GSize size = gdraw_command_image_get_bounds_size(image);
  const int16_t largest = PBL_MAX(size.w, size.h);
  if (largest <= ICON_SIZE) {
    return icon;
  }
  // Resize a copy: the image itself can be in read-only flash
  GDrawCommandImage *copy = gdraw_command_image_clone(image);
  kino_reel_destroy(icon);
  if (!copy) {
    return nullptr;
  }
  gdraw_command_image_scale(copy,
                            GSize(size.w * ICON_SIZE / largest, size.h * ICON_SIZE / largest));
  return kino_reel_pdci_create(copy, true /* take_ownership */);
}

static void prv_load_cards(RecentsLayer *recents, AppMenuDataSource *data_source) {
  const uint16_t num_apps = app_menu_data_source_get_count(data_source);
  for (size_t i = 0; i < recent_apps_count(); i++) {
    Uuid uuid;
    if (!recent_apps_get(i, &uuid)) {
      break;
    }
    // Apps that are gone, or that the launcher does not list, get no card
    for (uint16_t row = 0; row < num_apps; row++) {
      const AppMenuNode *node = app_menu_data_source_get_node_at_index(data_source, row);
      if (!uuid_equal(&node->uuid, &uuid)) {
        continue;
      }
      RecentCard *card = &recents->cards[recents->count++];
      card->id = node->install_id;
      card->recent_index = (uint8_t)i;
      strncpy(card->name, node->name, sizeof(card->name) - 1);
      if (node->icon_resource_id != 0) {
        card->icon = prv_load_icon(node);
      }
      break;
    }
  }
}

void recents_layer_init(RecentsLayer *recents, LauncherMenuLayer *menu,
                        AppMenuDataSource *data_source) {
  *recents = (RecentsLayer){
    .menu = menu,
    .tap_area = {.tap = prv_tap, .swipe = prv_swipe, .context = recents},
  };
  layer_init(&recents->layer, &menu->container_layer.frame);
  layer_set_update_proc(&recents->layer, prv_update_proc);
  prv_load_cards(recents, data_source);
  recents->menu_at_top = true;
#if !PBL_ROUND
  // The menu is below the time, so it has less room
  GRect menu_frame = menu->menu_layer.scroll_layer.layer.frame;
  menu_frame.size.h -= REST_MIN;
  scroll_layer_set_frame(&menu->menu_layer.scroll_layer, menu_frame);
#endif
  if (prv_wants_preview(recents)) {
    recents->preview_amount = HUNDRED;
    prv_place_menu(recents);
  }
  if (recents->count > 0) {
    layer_set_contains_point_override(&recents->layer, prv_contains_point);
    layer_set_contains_point_override(&menu->container_layer, prv_menu_contains_point);
    tap_area_init(&recents->tap_area, &recents->layer);
  }
}

void recents_layer_deinit(RecentsLayer *recents) {
  if (recents->animation) {
    animation_unschedule(recents->animation);
  }
  tap_area_deinit(&recents->tap_area);
  for (size_t i = 0; i < recents->count; i++) {
    kino_reel_destroy(recents->cards[i].icon);
  }
  layer_deinit(&recents->layer);
}
