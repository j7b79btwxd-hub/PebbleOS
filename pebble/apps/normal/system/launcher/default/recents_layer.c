/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "recents_layer.h"

#include <stddef.h>
#include <string.h>

#include <pbl/util/math.h>

#include <pebble/applib/app_malloc.h>
#include <pebble/applib/graphics/fonts.h>
#include <pebble/applib/graphics/graphics.h>
#include <pebble/graphics/animation/gdraw_command_transforms.h>
#include <pebble/graphics/draw/gcontext.h>
#include <pebble/graphics/draw/raw_image.h>
#include <pebble/graphics/ui/input.h>
#include <pebble/graphics/ui/menu_layer_private.h>
#include <pebble/graphics/ui/window_manager.h>
#include <pebble/process_management/app_install_manager.h>
#include <pebble/process_management/app_manager.h>
#include <pebble/services/clock.h>
#include <pebble/shell/prefs.h>
#include <pebble/shell/system_theme.h>
#include <pebble/ui/kino/reel_gbitmap.h>
#include <pebble/ui/kino/reel_pdci.h>
#include <pebble/ui/kino/reel_tint.h>
#include <pebble/ui/popup_frame.h>
#include <pebble/ui/separator.h>

#define THUMB_W RECENT_APPS_THUMB_W
#define THUMB_H RECENT_APPS_THUMB_H
//! Icons are made smaller to fit in a title bar: drawings, and bitmaps above the maximum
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
#define MENU_SHIFT 138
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
//! How much thicker the selection gets while the card is held down
#define HOLD_W 5
#define HALO_W 2

#define HUNDRED      100
#define ANIMATION_MS 180
#define TITLE_MS     1500

//! Position of the finger's movement, in hundredths: closed, then 0 for the first card
#define TRAVEL_CLOSED (-HUNDRED)
//! Time that a card goes on at the speed of the finger that let go
#define FLING_MS 120
//! Speed that goes at least to the next stop
#define FLICK_MIN_PX_S 250
//! Past the last card the movement is this many times smaller, up to a limit
#define PULL_DAMPING 3
#define PULL_MAX     24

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

//! @param rest_top Where the top of the menu is when it is not scrolled
static int16_t prv_scrolled_from(const RecentsLayer *recents, int16_t rest_top) {
  return rest_top + recents->menu->container_layer.frame.origin.y - prv_menu_top(recents);
}

//! How far the menu is scrolled away from its start; the cards scroll with it
static int16_t prv_scrolled(const RecentsLayer *recents) {
#if PBL_ROUND
  // The first app rests at the center, below the button
  const LauncherMenuLayerStyle *style = launcher_menu_layer_get_style();
  const int16_t rest_top =
      (recents->layer.bounds.size.h - style->focused_cell_height) / 2 - LAUNCHER_BUTTON_ROW_H;
#else
  const int16_t rest_top = 0;
#endif
  return PBL_MAX(prv_scrolled_from(recents, rest_top), 0);
}

//! How much of a card shows above the next one, by how far behind the front one it is. The title of
//! the first one is free, and the older they are the more they are hidden.
static int16_t prv_gap(int behind, bool open) {
  switch (behind) {
    case 1:
      // The ring around the selected card takes some
      return open ? PBL_IF_ROUND_ELSE(38, 31) : PBL_IF_ROUND_ELSE(27, 22);
    case 2:
      return open ? PBL_IF_ROUND_ELSE(20, 13) : PBL_IF_ROUND_ELSE(5, 4);
    default:
      return open ? PBL_IF_ROUND_ELSE(5, 4) : PBL_IF_ROUND_ELSE(3, 2);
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
  const int32_t shift = recents->cards[index].shift * recents->shift_amount / HUNDRED;
  return (int16_t)(closed + (open - closed) * recents->open_amount / HUNDRED + recents->pull +
                   shift);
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

//! @param hold How far the card is held down, 0 to 100
static void prv_draw_card(GContext *ctx, const RecentCard *card, int16_t left, int16_t top,
                          bool selected, uint8_t hold) {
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
  if (card->thumb) {
    recent_apps_thumb_open(card->thumb, card->thumb_len, &reader);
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
    // It grows inward, where there is room
    const int16_t grow = HOLD_W * hold / 100;
    graphics_context_set_stroke_width(ctx, (uint8_t)(SELECTION_W + grow));
    prv_draw_card_outline(ctx, left, top, 1 + (SELECTION_W - grow) / 2);
  }

  // Icon and name, centered together in the band
  const int16_t middle_y = top + (band_h - CARD_LINE_H) / 2 + 1;
  const GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD);
  const GSize icon = card->icon ? kino_reel_get_size(card->icon) : GSizeZero;
  const int16_t icon_w = card->icon ? icon.w + 4 : 0;
  // Room on both sides of the middle, inside of the border
#if PBL_ROUND
  const int16_t icon_y = middle_y - icon.h / 2 - top;
  const int16_t right_w = recent_apps_circle_half_width(CARD_W, 16) - 5;
  const int16_t left_w = card->icon ? recent_apps_circle_half_width(CARD_W, icon_y) - 4 : right_w;
#else
  const int16_t right_w = CARD_W / 2 - 5;
  const int16_t left_w = right_w;
#endif
  const int16_t max_text_w = left_w + right_w - icon_w;
  const GSize text_size = graphics_text_layout_get_max_used_size(
      ctx, card->name, font, GRect(0, 0, max_text_w, 18), GTextOverflowModeTrailingEllipsis,
      GTextAlignmentLeft, nullptr);
  const int16_t x = left + CARD_W / 2 - PBL_MIN((icon_w + text_size.w) / 2, left_w);
  if (card->icon) {
    const GPoint origin = GPoint(x, middle_y - icon.h / 2);
    // Never over the border, thicker when held, or the line
    const GRect saved_clip = ctx->draw_state.clip_box;
    const int16_t edge = 3 + 2 * hold / HUNDRED;
    GRect inside = GRect(left, top + edge, CARD_W, band_h - CARD_LINE_H - edge);
    gpoint_add_eq(&inside.origin, ctx->draw_state.drawing_box.origin);
    grect_clip(&ctx->draw_state.clip_box, &inside);
    kino_reel_draw_tinted(card->icon, ctx, origin, text_color);
    ctx->draw_state.clip_box = saved_clip;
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

static void prv_draw_time(const RecentsLayer *recents, GContext *ctx, int16_t width) {
  graphics_context_set_text_color(ctx, system_theme_get_fg_color());
  if (recents->title && prv_menu_top(recents) < STICKY_H) {
    graphics_draw_text(ctx, recents->title, fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD),
                       GRect(0, 4, width, TIME_H), GTextOverflowModeTrailingEllipsis,
                       GTextAlignmentCenter, nullptr);
    return;
  }
  char time[10];
  clock_copy_time_string(time, sizeof(time));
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

//! The highlight of the first row grows into the corners next to a rounded separator
static void prv_draw_held_corners(const RecentsLayer *recents, GContext *ctx, int16_t bottom) {
  GColor color;
  const int16_t grow = launcher_menu_layer_get_hold_growth(recents->menu, &color);
  if (grow == 0 || recents->menu->held_row != 0) {
    return;
  }
  const int16_t width = recents->layer.bounds.size.w;
  const GRect saved_clip = ctx->draw_state.clip_box;
  const GRect corners = GRect(0, bottom - grow, width, grow);
  grect_clip(&ctx->draw_state.clip_box, &corners);
  separator_fill_outside(ctx, width / 2, bottom, color);
  ctx->draw_state.clip_box = saved_clip;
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
      const int16_t slide_x = (i == recents->slide_card) ? recents->slide_x : 0;
      prv_draw_card(ctx, &recents->cards[i], (width - CARD_W) / 2 + slide_x, top,
                    recents->open && i == recents->selected,
                    i == recents->held_card ? recents->hold.amount : 0);
    }
  }
  if (curve == HUNDRED) {
    separator_fill_outside(ctx, width / 2, bottom, system_theme_get_bg_color());
    prv_draw_held_corners(recents, ctx, bottom);
  }
}

static void prv_update_proc(Layer *layer, GContext *ctx) {
  const RecentsLayer *recents = (const RecentsLayer *)layer;
  const int16_t width = layer->bounds.size.w;
  const int16_t menu_top = prv_menu_top(recents);
  const int16_t bottom = recents->hidden ? STICKY_H : PBL_MAX(menu_top, STICKY_H);
  // Black, or white in dark mode
  const GColor line_color = system_theme_get_fg_color();
  const int32_t curve = prv_curve(bottom);

  // The menu's first row covers the cards
  const GRect saved_clip = ctx->draw_state.clip_box;
  const GRect header = GRect(0, 0, width, bottom);
  grect_clip(&ctx->draw_state.clip_box, &header);
  if (menu_top >= STICKY_H && !recents->hidden) {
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
  prv_draw_time(recents, ctx, width);
  ctx->draw_state.clip_box = saved_clip;
}

/////////////////////
// Opening and stepping

//! @return The menu makes more room while its first row is selected
static bool prv_can_preview(const RecentsLayer *recents) {
  return !recents->hidden;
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
  if (!recents->dragging) {
    // Otherwise the finger has them
    const int32_t open_to = recents->open ? HUNDRED : 0;
    const int32_t position_to = recents->selected * HUNDRED;
    recents->open_amount =
        (int16_t)(recents->open_from + (open_to - recents->open_from) * amount / HUNDRED);
    recents->position = (int16_t)(recents->position_from +
                                  (position_to - recents->position_from) * amount / HUNDRED);
    recents->pull = (int16_t)(recents->pull_from - recents->pull_from * amount / HUNDRED);
  }
  recents->shift_amount = (int16_t)(HUNDRED - amount);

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
  recents->pull_from = recents->pull;
  for (int i = 0; i < recents->count; i++) {
    RecentCard *card = &recents->cards[i];
    card->shift = (int16_t)(card->shift * recents->shift_amount / HUNDRED);
  }
  recents->shift_amount = HUNDRED;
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

//! Give the selection to the cards or back to the menu, without moving anything
static void prv_change_open(RecentsLayer *recents, bool open) {
  if (recents->open != open) {
    recents->open = open;
    prv_hide_menu_highlight(recents, open);
    recents->selected = 0;
    recents->open_changed(open, recents->context);
  }
}

static void prv_options_callback(void *context) {
  RecentsLayer *recents = context;
  if (recents->held_card < recents->count) {
    recents->card_options(recents->held_card, recents->context);
  }
}

void recents_layer_open_options(RecentsLayer *recents, uint8_t card) {
  recents->held_card = card;
  hold_effect_fire(&recents->hold, &recents->layer, prv_options_callback, recents);
}

bool recents_layer_set_open(RecentsLayer *recents, bool open) {
  if (recents->count == 0) {
    return false;
  }
  if (recents->open != open) {
    prv_change_open(recents, open);
    prv_animate(recents);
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

static void prv_title_done(void *context) {
  RecentsLayer *recents = context;
  recents->title_timer = nullptr;
  recents->title = nullptr;
  layer_mark_dirty(&recents->layer);
}

void recents_layer_show_title(RecentsLayer *recents, const char *title) {
  if (recents->title_timer) {
    app_timer_cancel(recents->title_timer);
  }
  recents->title = title;
  recents->title_timer = app_timer_register(TITLE_MS, prv_title_done, recents);
  layer_mark_dirty(&recents->layer);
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
    .common.args = (const void *)(uintptr_t)card->place,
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

static bool prv_contains_no_point([[maybe_unused]] const Layer *layer,
                                  [[maybe_unused]] const GPoint *point) {
  return false;
}

//! The touch search stops at the menu if it takes a point, so it has to leave the cards' ones
static bool prv_menu_contains_point(const Layer *layer, const GPoint *point) {
  static_assert(offsetof(LauncherMenuLayer, container_layer) == 0, "layer is the menu");
  const LauncherMenuLayer *menu = (const LauncherMenuLayer *)layer;
  return !menu->selection_hidden && point->y >= prv_menu_layer_top(menu);
}

//! @return The card at a point of the screen, or -1
static int prv_find_card(const RecentsLayer *recents, GPoint point) {
  if (point.y >= prv_menu_top(recents)) {
    return -1;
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
      return i;
    }
  }
  return -1;
}

#ifdef CONFIG_TOUCH
// Sliding a card to a side removes it

//! Remove the card that slid out. The others go on from where they are to their new places.
static void prv_remove_slid(RecentsLayer *recents) {
  const int removed = recents->slide_card;
  int16_t tops[RECENT_APPS_MAX];
  for (int i = 0; i < recents->count; i++) {
    tops[i] = prv_card_top(recents, i);
  }
  recents->slide_x = 0;
  recents->slide_to = 0;
  recents_layer_remove(recents, recents->cards[removed].id);
  for (int i = 0; i < recents->count; i++) {
    recents->cards[i].shift = 0;
    recents->cards[i].shift = (int16_t)(tops[(i < removed) ? i : i + 1] - prv_card_top(recents, i));
  }
}

static void prv_slide_update_animation(Animation *animation, const AnimationProgress progress) {
  RecentsLayer *recents = animation_get_context(animation);
  recents->slide_x = interpolate_int16(progress, recents->slide_from, recents->slide_to);
  layer_mark_dirty(&recents->layer);
}

static void prv_slide_stopped(Animation *animation, [[maybe_unused]] bool finished, void *context) {
  RecentsLayer *recents = context;
  if (recents->slide_animation != animation) {
    return;
  }
  recents->slide_animation = nullptr;
  if (recents->slide_to != 0) {
    prv_remove_slid(recents);
  }
}

//! Get a slide out of the way of what comes next
static void prv_finish_slide(RecentsLayer *recents) {
  if (recents->slide_animation) {
    animation_unschedule(recents->slide_animation);
  }
  recents->slide_x = 0;
}

static bool prv_slide_can_start(void *widget, GPoint point) {
  RecentsLayer *recents = widget;
  const int card = recents->open ? prv_find_card(recents, point) : -1;
  if (card < 0) {
    return false;
  }
  recents->slide_card = (uint8_t)card;
  return true;
}

static bool prv_slides_out(int32_t x) {
  return PBL_ABS(x) >= CARD_W / 2;
}

static void prv_slide_update(void *widget, int16_t delta_x) {
  RecentsLayer *recents = widget;
  if (prv_slides_out(delta_x) != prv_slides_out(recents->slide_x)) {
    graphics_input_haptic(GraphicsHaptic_TouchTick);
  }
  recents->slide_x = delta_x;
  layer_mark_dirty(&recents->layer);
}

static void prv_slide_end(void *widget, int16_t delta_x, int16_t velocity_x) {
  static const AnimationImplementation s_impl = {.update = prv_slide_update_animation};
  RecentsLayer *recents = widget;
  const int32_t to = delta_x + velocity_x * FLING_MS / 1000;
  // A movement back at the end keeps the card
  const bool out = prv_slides_out(to) && (to > 0) == (delta_x > 0);
  const int16_t gone_x = (recents->layer.bounds.size.w + CARD_W) / 2 + SELECTION_W + HALO_W;
  recents->slide_from = delta_x;
  recents->slide_to = (int16_t)(!out ? 0 : (to > 0) ? gone_x : -gone_x);
  Animation *animation = animation_create();
  recents->slide_animation = animation;
  animation_set_implementation(animation, &s_impl);
  animation_set_duration(animation, ANIMATION_MS);
  animation_set_curve(animation, AnimationCurveEaseOut);
  animation_set_handlers(animation, (AnimationHandlers){.stopped = prv_slide_stopped}, recents);
  animation_schedule(animation);
}

static void prv_card_touchdown(void *widget) {
  prv_finish_slide(widget);
  menu_layer_touch_get_default_ops()->touchdown(&((RecentsLayer *)widget)->menu->menu_layer);
}

static void prv_tap(void *widget, GPoint point) {
  RecentsLayer *recents = widget;
  if (recents->locked) {
    return;
  }
  if (point.y >= prv_menu_top(recents)) {
    recents_layer_set_open(recents, false);
    return;
  }
  const int card = prv_find_card(recents, point);
  if (card >= 0) {
    prv_launch(&recents->cards[card]);
  }
}

static void prv_long_press(void *widget, GPoint point) {
  RecentsLayer *recents = widget;
  const int card = recents->locked ? -1 : prv_find_card(recents, point);
  if (card >= 0) {
    graphics_input_haptic(GraphicsHaptic_TouchTick);
    recents_layer_open_options(recents, (uint8_t)card);
  }
}

static void prv_swipe(void *widget, SwipeDirection direction) {
  RecentsLayer *recents = widget;
  if (direction != SwipeDirection_Right) {
    return;
  }
  if (recents->open) {
    recents_layer_set_open(recents, false);
  } else {
    recents->back(recents->context);
  }
}

// One movement goes through the rows of the menu, then opens the stack, then goes from card to
// card. It is measured in pixels from the closed stack: negative while the menu is scrolled.

//! @return How far the finger moves from one stop to the next: what is under it moves as much
static int32_t prv_step_px(const RecentsLayer *recents, int32_t from) {
  if (from == TRAVEL_CLOSED) {
    return MENU_SHIFT - recents->menu->resting_offset;
  }
  const int card = from / HUNDRED;
  return NEWER_TOP - prv_card_top_selected(recents, card, card);
}

static int32_t prv_last_stop(const RecentsLayer *recents) {
  return (recents->count - 1) * HUNDRED;
}

static int32_t prv_travel_to_px(const RecentsLayer *recents, int32_t travel) {
  int32_t px = 0;
  for (int32_t stop = TRAVEL_CLOSED; stop < travel; stop += HUNDRED) {
    px += prv_step_px(recents, stop) * PBL_MIN(travel - stop, HUNDRED) / HUNDRED;
  }
  return px;
}

//! @param rest_out What is left past the last card
static int32_t prv_px_to_travel(const RecentsLayer *recents, int32_t px, int32_t *rest_out) {
  int32_t travel = TRAVEL_CLOSED;
  px = PBL_MAX(px, 0);
  while (travel < prv_last_stop(recents)) {
    const int32_t step = prv_step_px(recents, travel);
    if (px < step) {
      *rest_out = 0;
      return travel + px * HUNDRED / step;
    }
    px -= step;
    travel += HUNDRED;
  }
  *rest_out = px;
  return travel;
}

//! @return How far down the finger can pull the menu before its first row is in place
static int32_t prv_menu_room(const RecentsLayer *recents) {
#if PBL_ROUND
  return prv_scrolled_from(recents, (recents->layer.bounds.size.h - LAUNCHER_BUTTON_ROW_H) / 2);
#else
  // The selection follows the finger, and the list only scrolls when it has to
  return recents->menu->menu_layer.selection.y;
#endif
}

static void prv_pan_started(void *widget) {
  RecentsLayer *recents = widget;
  recents->dragging = true;
  // Also where an animation was
  const int32_t travel =
      (recents->open_amount < HUNDRED) ? recents->open_amount - HUNDRED : recents->position;
  recents->drag_from = (int16_t)prv_travel_to_px(recents, travel);
  menu_layer_touch_get_default_ops()->pan_started(&recents->menu->menu_layer);
  recents->menu_room = (int16_t)((travel > TRAVEL_CLOSED) ? 0 : prv_menu_room(recents));
}

static GPointReturn prv_pan_base(void *widget) {
  const RecentsLayer *recents = widget;
  return menu_layer_touch_get_default_ops()->get_base_offset(&recents->menu->menu_layer);
}

//! @return The movement of the menu, which stops at its first row
static GPoint prv_menu_delta(const RecentsLayer *recents, GPoint delta) {
  const int32_t moved = recents->drag_from + delta.y;
  return GPoint(delta.x, (int16_t)PBL_MIN(moved, recents->menu_room));
}

//! @return What is left of the movement for the cards
static int32_t prv_cards_px(const RecentsLayer *recents, GPoint delta) {
  const int32_t px = recents->drag_from + delta.y - recents->menu_room;
  return recents->locked ? PBL_MIN(px, 0) : px;
}

static void prv_pan_update(void *widget, GPoint base, GPoint delta) {
  RecentsLayer *recents = widget;
  const TouchNavWidgetOps *menu_ops = menu_layer_touch_get_default_ops();
  menu_ops->pan_update(&recents->menu->menu_layer, base, prv_menu_delta(recents, delta));

  int32_t rest;
  const int32_t travel = prv_px_to_travel(recents, prv_cards_px(recents, delta), &rest);
  recents->open_amount = (int16_t)PBL_MIN(travel + HUNDRED, HUNDRED);
  recents->position = (int16_t)PBL_MAX(travel, 0);
  recents->pull = (int16_t)PBL_MIN(rest / PULL_DAMPING, PULL_MAX);

  // The nearest stop is selected
  const bool open = travel >= TRAVEL_CLOSED + HUNDRED / 2;
  const uint8_t selected = (uint8_t)((recents->position + HUNDRED / 2) / HUNDRED);
  if (open != recents->open || (open && selected != recents->selected)) {
    prv_change_open(recents, open);
    recents->selected = selected;
    graphics_input_haptic(GraphicsHaptic_TouchTick);
  }
  prv_place_menu(recents);
}

//! Go on to the nearest stop, or for a quick movement at least to the next one
static void prv_settle(RecentsLayer *recents, int32_t px, int32_t velocity) {
  int32_t rest;
  const int32_t from = prv_px_to_travel(recents, px, &rest);
  int32_t to = prv_px_to_travel(recents, px + velocity * FLING_MS / 1000, &rest);
  to = (to - TRAVEL_CLOSED + HUNDRED / 2) / HUNDRED * HUNDRED + TRAVEL_CLOSED;
  if (velocity >= FLICK_MIN_PX_S && to <= from) {
    to += HUNDRED;
  } else if (velocity <= -FLICK_MIN_PX_S && to >= from) {
    to -= HUNDRED;
  }
  to = PBL_CLAMP(to, TRAVEL_CLOSED, prv_last_stop(recents));
  prv_change_open(recents, to > TRAVEL_CLOSED);
  recents->selected = (uint8_t)(PBL_MAX(to, 0) / HUNDRED);
  prv_animate(recents);
}

static void prv_pan_snap(void *widget, GPoint base, GPoint delta, GPoint velocity) {
  RecentsLayer *recents = widget;
  const int32_t px = prv_cards_px(recents, delta);
  recents->dragging = false;
  // The menu takes the speed only if it has the movement
  menu_layer_touch_get_default_ops()->pan_snap(&recents->menu->menu_layer, base,
                                               prv_menu_delta(recents, delta),
                                               px > 0 ? GPointZero : velocity);
  prv_settle(recents, px, px > 0 ? velocity.y : 0);
}

static void prv_pan_cancel(void *widget) {
  RecentsLayer *recents = widget;
  recents->dragging = false;
  menu_layer_touch_get_default_ops()->pan_cancel(&recents->menu->menu_layer);
  prv_animate(recents);
}

// What the menu does by itself

static void prv_menu_touchdown(void *widget) {
  menu_layer_touch_get_default_ops()->touchdown(&((RecentsLayer *)widget)->menu->menu_layer);
}

static void prv_menu_tap(void *widget, GPoint point) {
  launcher_menu_layer_touch_tap(((RecentsLayer *)widget)->menu, point);
}

static void prv_menu_long_press(void *widget, GPoint point) {
  launcher_menu_layer_touch_long_press(((RecentsLayer *)widget)->menu, point);
}

static void prv_menu_hold(void *widget, GPoint point, bool held) {
  launcher_menu_layer_set_held(((RecentsLayer *)widget)->menu, point, held);
}

static void prv_card_hold(void *widget, GPoint point, bool held) {
  RecentsLayer *recents = widget;
  hold_effect_release(&recents->hold);
  const int card = held ? prv_find_card(recents, point) : -1;
  if (card >= 0) {
    recents->held_card = (uint8_t)card;
    hold_effect_start(&recents->hold, &recents->layer);
  }
}

static void prv_menu_swipe(void *widget, SwipeDirection direction) {
  menu_layer_touch_get_default_ops()->swipe(&((RecentsLayer *)widget)->menu->menu_layer, direction);
}

static bool prv_menu_slide_can_start(void *widget, GPoint point) {
  return launcher_menu_layer_slide_can_start(((RecentsLayer *)widget)->menu, point);
}

static void prv_menu_slide_update(void *widget, int16_t delta_x) {
  launcher_menu_layer_slide_update(((RecentsLayer *)widget)->menu, delta_x);
}

static void prv_menu_slide_end(void *widget, int16_t delta_x, int16_t velocity_x) {
  launcher_menu_layer_slide_end(((RecentsLayer *)widget)->menu, delta_x, velocity_x);
}

static const TouchNavWidgetOps s_card_ops = {
  .touchdown = prv_card_touchdown,
  .pan_started = prv_pan_started,
  .get_base_offset = prv_pan_base,
  .pan_update = prv_pan_update,
  .pan_snap = prv_pan_snap,
  .pan_cancel = prv_pan_cancel,
  .tap = prv_tap,
  .long_press = prv_long_press,
  .hold = prv_card_hold,
  .swipe = prv_swipe,
  .slide_can_start = prv_slide_can_start,
  .slide_update = prv_slide_update,
  .slide_end = prv_slide_end,
};

static const TouchNavWidgetOps s_menu_ops = {
  .touchdown = prv_menu_touchdown,
  .pan_started = prv_pan_started,
  .get_base_offset = prv_pan_base,
  .pan_update = prv_pan_update,
  .pan_snap = prv_pan_snap,
  .pan_cancel = prv_pan_cancel,
  .tap = prv_menu_tap,
  .long_press = prv_menu_long_press,
  .hold = prv_menu_hold,
  .swipe = prv_menu_swipe,
  .slide_can_start = prv_menu_slide_can_start,
  .slide_update = prv_menu_slide_update,
  .slide_end = prv_menu_slide_end,
};

//! Take the touches on the cards and the menu, or give the menu its own back
static void prv_set_touch(RecentsLayer *recents, bool enabled) {
  TouchNavState *state = window_manager_get_touch_nav_state();
  MenuLayer *menu_layer = &recents->menu->menu_layer;
  touch_nav_registry_remove(state, TouchNavWidgetType_Scroll, &recents->touch_node);
  if (enabled) {
    touch_nav_registry_add(state, TouchNavWidgetType_Scroll, &recents->touch_node, &recents->layer,
                           &s_card_ops, recents);
    menu_layer->touch_nav_node.ops = (void *)&s_menu_ops;
    menu_layer->touch_nav_node.widget = recents;
  } else {
    launcher_menu_layer_take_touches(recents->menu);
  }
}
#else
static void prv_set_touch([[maybe_unused]] RecentsLayer *recents, [[maybe_unused]] bool enabled) {
}
#endif

/////////////////////
// Setup

static uint8_t prv_get_pixel(const GBitmap *bitmap, int16_t x, int16_t y) {
  const GBitmapFormat format = gbitmap_get_format(bitmap);
  const uint8_t *row = gbitmap_get_data_row_info(bitmap, (uint16_t)y).data;
  switch (format) {
    case GBitmapFormat1Bit:
      return (row[x / 8] >> (x % 8)) & 1 ? GColorWhiteARGB8 : GColorBlackARGB8;
    case GBitmapFormat1BitPalette:
      return bitmap->palette[raw_image_get_value_for_bitdepth(row, x, 0, 0, 1)].argb;
    case GBitmapFormat2BitPalette:
      return bitmap->palette[raw_image_get_value_for_bitdepth(row, x, 0, 0, 2)].argb;
    case GBitmapFormat4BitPalette:
      return bitmap->palette[raw_image_get_value_for_bitdepth(row, x, 0, 0, 4)].argb;
    default:
      return row[x];
  }
}

//! @return A copy of the bitmap, whose largest side is ICON_SIZE
static KinoReel *prv_shrink_bitmap(const GBitmap *bitmap) {
  const GRect *from = &bitmap->bounds;
  const int16_t largest = PBL_MAX(from->size.w, from->size.h);
  const GSize size = GSize(PBL_MAX(from->size.w * ICON_SIZE / largest, 1),
                           PBL_MAX(from->size.h * ICON_SIZE / largest, 1));
  GBitmap *copy = gbitmap_create_blank(size, GBitmapFormat8Bit);
  if (!copy) {
    return nullptr;
  }
  for (int16_t y = 0; y < size.h; y++) {
    uint8_t *row = gbitmap_get_data_row_info(copy, (uint16_t)y).data;
    for (int16_t x = 0; x < size.w; x++) {
      row[x] = prv_get_pixel(bitmap, from->origin.x + x * from->size.w / size.w,
                             from->origin.y + y * from->size.h / size.h);
    }
  }
  return kino_reel_gbitmap_create(copy, true /* take_ownership */);
}

//! Load an icon in a size that fits in a title bar
static KinoReel *prv_load_icon(const AppMenuNode *node) {
  KinoReel *icon = kino_reel_create_with_resource_system(node->app_num, node->icon_resource_id);
  GDrawCommandImage *image = icon ? kino_reel_get_gdraw_command_image(icon) : nullptr;
  if (!image) {
    const GSize icon_size = icon ? kino_reel_get_size(icon) : GSizeZero;
    if (PBL_MAX(icon_size.w, icon_size.h) <= ICON_SIZE_MAX) {
      return icon;
    }
    // Animated icons can't be resized, so they are left out
    const GBitmap *bitmap = kino_reel_get_gbitmap(icon);
    KinoReel *small = bitmap ? prv_shrink_bitmap(bitmap) : nullptr;
    kino_reel_destroy(icon);
    return small;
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
  if (recents->hidden) {
    return;
  }
  const uint16_t num_apps = app_menu_data_source_get_count(data_source);
  for (size_t i = 0; i < recent_apps_count(); i++) {
    RecentAppInfo info;
    if (!recent_apps_get(i, &info)) {
      break;
    }
    // Apps that are gone, or that the launcher does not list, get no card
    for (uint16_t row = 0; row < num_apps; row++) {
      const AppMenuNode *node = app_menu_data_source_get_node_at_index(data_source, row);
      if (!uuid_equal(&node->uuid, &info.uuid)) {
        continue;
      }
      RecentCard *card = &recents->cards[recents->count++];
      card->id = node->install_id;
      card->uuid = info.uuid;
      card->place = info.place;
      card->thumb = recent_apps_thumb_load(&info.uuid, &card->thumb_len);
      strncpy(card->name, node->name, sizeof(card->name) - 1);
      if (node->icon_resource_id != 0) {
        card->icon = prv_load_icon(node);
      }
      break;
    }
  }
}

//! Share the touches between the cards, if there are any, and the menu
static void prv_take_touch(RecentsLayer *recents) {
  if (recents->count > 0) {
    layer_set_contains_point_override(&recents->layer, prv_contains_point);
    layer_set_contains_point_override(&recents->menu->container_layer, prv_menu_contains_point);
    prv_set_touch(recents, true);
  }
}

void recents_layer_attach_menu(RecentsLayer *recents) {
#if !PBL_ROUND
  LauncherMenuLayer *menu = recents->menu;
  // The menu is below the time, so it has less room
  GRect menu_frame = menu->menu_layer.scroll_layer.layer.frame;
  menu_frame.size.h -= REST_MIN;
  scroll_layer_set_frame(&menu->menu_layer.scroll_layer, menu_frame);
#endif
  prv_take_touch(recents);
  if (recents->open) {
    prv_hide_menu_highlight(recents, true);
  }
  prv_place_menu(recents);
}

void recents_layer_init(RecentsLayer *recents, LauncherMenuLayer *menu,
                        AppMenuDataSource *data_source, bool hidden) {
  *recents = (RecentsLayer){.menu = menu, .hidden = hidden};
  layer_init(&recents->layer, &menu->container_layer.frame);
  layer_set_update_proc(&recents->layer, prv_update_proc);
  prv_load_cards(recents, data_source);
  recents->menu_at_top = true;
  if (prv_wants_preview(recents)) {
    recents->preview_amount = HUNDRED;
  }
  recents_layer_attach_menu(recents);
}

//! Without cards the menu has all the touches
static void prv_release_touch(RecentsLayer *recents) {
  prv_set_touch(recents, false);
  layer_set_contains_point_override(&recents->menu->container_layer, nullptr);
  layer_set_contains_point_override(&recents->layer, prv_contains_no_point);
}

static void prv_free_cards(RecentsLayer *recents) {
  for (size_t i = 0; i < recents->count; i++) {
    kino_reel_destroy(recents->cards[i].icon);
    app_free(recents->cards[i].thumb);
  }
  memset(recents->cards, 0, sizeof(recents->cards));
  recents->count = 0;
}

void recents_layer_remove(RecentsLayer *recents, AppInstallId id) {
  int index = 0;
  while (index < recents->count && recents->cards[index].id != id) {
    index++;
  }
  if (index == recents->count) {
    return;
  }
  recent_apps_remove(&recents->cards[index].uuid);
  kino_reel_destroy(recents->cards[index].icon);
  app_free(recents->cards[index].thumb);
  recents->count--;
  for (int i = index; i < recents->count; i++) {
    recents->cards[i] = recents->cards[i + 1];
  }
  recents->selected = PBL_MIN(recents->selected, PBL_MAX(recents->count, 1) - 1);
  recents->position = PBL_MIN(recents->position, recents->selected * HUNDRED);
  if (recents->count == 0) {
    prv_change_open(recents, false);
    prv_release_touch(recents);
  }
  prv_animate(recents);
}

void recents_layer_deinit(RecentsLayer *recents) {
  if (recents->title_timer) {
    app_timer_cancel(recents->title_timer);
  }
  hold_effect_stop(&recents->hold);
  if (recents->slide_animation) {
    if (recents->slide_to != 0) {
      recent_apps_remove(&recents->cards[recents->slide_card].uuid);
    }
    recents->slide_to = 0;
    animation_unschedule(recents->slide_animation);
  }
  if (recents->animation) {
    animation_unschedule(recents->animation);
  }
  prv_set_touch(recents, false);
  prv_free_cards(recents);
  layer_deinit(&recents->layer);
}
