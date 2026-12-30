/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <string.h>

#include <pbl/util/math.h>
#include <pbl/util/size.h>
#include <pbl/util/struct.h>
#include <pbl/util/trig.h>

#include <pebble/applib/graphics/fonts.h>
#include <pebble/applib/graphics/graphics.h>
#include <pebble/graphics/draw/gcontext.h>
#include <pebble/shell/prefs.h>
#include <pebble/shell/system_theme.h>
#include <pebble/ui/kino/reel_tint.h>
#include <pebble/ui/popup_frame.h>
#include <pebble/ui/separator.h>

//! Space around the box
#define MARGIN        PBL_IF_ROUND_ELSE(18, 12)
#define CORNER        12
#define BORDER_W      3
#define SEPARATOR_W   2
#define OUTSIDE_COLOR PBL_IF_COLOR_ELSE(GColorDarkGray, GColorBlack)

#ifdef CONFIG_GRAPHICS_DRAW_FORMAT_8BIT
//! Two colors, mixed in a checkerboard to get tints the display does not have
typedef struct {
  uint8_t a;
  uint8_t b;
} Mix;

typedef struct {
  Mix light;
  Mix dark;
} HeaderColor;

#define SOLID(name)         {name##ARGB8, name##ARGB8}
#define MIX(name_a, name_b) {name_a##ARGB8, name_b##ARGB8}

static const HeaderColor s_presets[PopupColorCount] = {
  [PopupColorGray] = {SOLID(GColorLightGray), SOLID(GColorDarkGray)},
  [PopupColorRed] = {SOLID(GColorMelon), SOLID(GColorDarkCandyAppleRed)},
  [PopupColorOrange] = {SOLID(GColorRajah), SOLID(GColorWindsorTan)},
  [PopupColorYellow] = {SOLID(GColorPastelYellow), SOLID(GColorArmyGreen)},
  [PopupColorGreen] = {SOLID(GColorMintGreen), SOLID(GColorDarkGreen)},
  [PopupColorBlue] = {SOLID(GColorCeleste), SOLID(GColorOxfordBlue)},
  [PopupColorPurple] = {SOLID(GColorRichBrilliantLavender), SOLID(GColorImperialPurple)},
};

//! One per accent color of the Themes settings
static const struct {
  uint8_t accent;
  HeaderColor header;
} s_accents[] = {
  {GColorSunsetOrangeARGB8,
   {SOLID(GColorMelon), MIX(GColorDarkCandyAppleRed, GColorBulgarianRose)}},
  {GColorChromeYellowARGB8,
   {MIX(GColorRajah, GColorWhite), MIX(GColorWindsorTan, GColorBulgarianRose)}},
  {GColorYellowARGB8, {SOLID(GColorPastelYellow), SOLID(GColorArmyGreen)}},
  {GColorGreenARGB8, {SOLID(GColorMintGreen), SOLID(GColorDarkGreen)}},
  {GColorCyanARGB8, {SOLID(GColorCeleste), SOLID(GColorMidnightGreen)}},
  {GColorVividCeruleanARGB8,
   {MIX(GColorPictonBlue, GColorWhite), MIX(GColorCobaltBlue, GColorOxfordBlue)}},
  {GColorBabyBlueEyesARGB8,
   {MIX(GColorBabyBlueEyes, GColorWhite), MIX(GColorLiberty, GColorDarkGray)}},
  {GColorLavenderIndigoARGB8,
   {MIX(GColorBabyBlueEyes, GColorRichBrilliantLavender), MIX(GColorIndigo, GColorImperialPurple)}},
  {GColorShockingPinkARGB8,
   {SOLID(GColorRichBrilliantLavender), MIX(GColorPurple, GColorImperialPurple)}},
  {GColorBrilliantRoseARGB8,
   {MIX(GColorMelon, GColorRichBrilliantLavender), MIX(GColorJazzberryJam, GColorBulgarianRose)}},
};

static Mix prv_header_mix(PopupColor color) {
  const HeaderColor *header = &s_presets[(color == PopupColorAccent) ? PopupColorGray : color];
  if (color == PopupColorAccent) {
    const uint8_t accent = shell_prefs_get_theme_highlight_color().argb;
    for (size_t i = 0; i < PBL_ARRAY_SIZE(s_accents); i++) {
      if (s_accents[i].accent == accent) {
        header = &s_accents[i].header;
        break;
      }
    }
  }
  return system_theme_is_dark_mode() ? header->dark : header->light;
}

//! Turn every other pixel of color a, within the clip box, into color b
static void prv_mix_in(GContext *ctx, Mix mix) {
  const GRect *clip = &ctx->draw_state.clip_box;
  for (int16_t y = clip->origin.y; y < grect_get_max_y(clip); y++) {
    const GBitmapDataRowInfo row = gbitmap_get_data_row_info(&ctx->dest_bitmap, y);
    const int16_t end = PBL_MIN(grect_get_max_x(clip), row.max_x + 1);
    for (int16_t x = PBL_MAX(clip->origin.x, row.min_x); x < end; x++) {
      if (((x ^ y) & 1) && row.data[x] == mix.a) {
        row.data[x] = mix.b;
      }
    }
  }
}
#endif

void popup_frame_fill_accent_tint(GContext *ctx, const GRect *rect) {
  const GRect saved_clip = ctx->draw_state.clip_box;
  grect_clip(&ctx->draw_state.clip_box, rect);
#ifdef CONFIG_GRAPHICS_DRAW_FORMAT_8BIT
  const Mix mix = prv_header_mix(PopupColorAccent);
  graphics_context_set_fill_color(ctx, (GColor){.argb = mix.a});
  graphics_fill_rect(ctx, rect);
  prv_mix_in(ctx, mix);
#else
  graphics_context_set_fill_color(ctx, system_theme_get_bg_color());
  graphics_fill_rect(ctx, rect);
#endif
  ctx->draw_state.clip_box = saved_clip;
}

GColor popup_frame_get_header_fg_color(void) {
  // Black on the light colors, white on the dark ones
  return system_theme_get_fg_color();
}

GRect popup_frame_get_box(const PopupFrame *frame) {
  return grect_inset(frame->back.bounds, GEdgeInsets(MARGIN));
}

GRect popup_frame_get_content(const PopupFrame *frame) {
  return grect_inset(popup_frame_get_box(frame), GEdgeInsets(frame->header_h, 0, 0, 0));
}

static void prv_fill_box(GContext *ctx, const GRect *box, GColor color) {
  graphics_context_set_fill_color(ctx, color);
#if PBL_ROUND
  graphics_fill_circle(ctx, grect_center_point(box), box->size.w / 2);
#else
  graphics_fill_round_rect(ctx, box, CORNER, GCornersAll);
#endif
}

#define NOTE_GAP 4

static int16_t prv_text_width(GContext *ctx, const char *text, GFont font, int16_t max_w) {
  return graphics_text_layout_get_max_used_size(ctx, text, font, GRect(0, 0, max_w, 22),
                                                GTextOverflowModeTrailingEllipsis,
                                                GTextAlignmentLeft, nullptr)
      .w;
}

static void prv_draw_title(const PopupFrame *frame, GContext *ctx, const GRect *box) {
  if (!frame->title[0]) {
    return;
  }
  const GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
  const GFont note_font = fonts_get_system_font(FONT_KEY_GOTHIC_18);
  const GSize icon = frame->icon ? kino_reel_get_size(frame->icon) : GSizeZero;
  const GColor fg = popup_frame_get_header_fg_color();
  graphics_context_set_text_color(ctx, fg);
#if PBL_ROUND
  // The icon is above the title, where the box is narrow
  const int16_t text_x = 0;
  const int16_t max_w = box->size.w - 72;
#else
  const int16_t text_x = frame->icon ? icon.w + 6 : 0;
  const int16_t max_w = box->size.w - 20 - text_x;
#endif
  // A long title is cut, not the note
  const int16_t note_w =
      frame->note[0] ? prv_text_width(ctx, frame->note, note_font, max_w / 2) + NOTE_GAP : 0;
  const int16_t title_w = prv_text_width(ctx, frame->title, font, max_w - note_w);
  const int16_t x = box->origin.x + (box->size.w - text_x - title_w - note_w) / 2;
#if PBL_ROUND
  // Higher with a note, as the ends of a wide text meet the rounded separator
  const int16_t bottom = box->origin.y + frame->header_h - (frame->note[0] ? 5 : 0);
  const GPoint icon_origin =
      GPoint(box->origin.x + (box->size.w - icon.w) / 2, bottom - 27 - icon.h);
  const int16_t text_y = bottom - 28;
#else
  const int16_t middle = box->origin.y + frame->header_h / 2;
  const GPoint icon_origin = GPoint(x, middle - icon.h / 2);
  const int16_t text_y = middle - 13;
#endif
  if (frame->icon) {
    kino_reel_draw_tinted(frame->icon, ctx, icon_origin, fg);
  }
  graphics_draw_text(ctx, frame->title, font, GRect(x + text_x, text_y, title_w + 1, 22),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, nullptr);
  if (note_w > 0) {
    graphics_draw_text(ctx, frame->note, note_font,
                       GRect(x + text_x + title_w + NOTE_GAP, text_y, note_w - NOTE_GAP + 1, 22),
                       GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, nullptr);
  }
}

static void prv_draw_header(const PopupFrame *frame, GContext *ctx, const GRect *box) {
  const bool rounded = frame->header_in_front && separator_is_rounded();
  const int16_t bottom = box->origin.y + frame->header_h;
#ifdef CONFIG_GRAPHICS_DRAW_FORMAT_8BIT
  const Mix mix = prv_header_mix(frame->header_color);
  const GColor color = (GColor){.argb = mix.a};
#else
  const GColor color = system_theme_get_bg_color();
#endif

  const GRect saved_clip = ctx->draw_state.clip_box;
  const GRect header = GRect(0, 0, frame->back.bounds.size.w, bottom);
  grect_clip(&ctx->draw_state.clip_box, &header);
  if (rounded) {
    // What is outside of the box gets covered by the front layer
    separator_fill_header(ctx, grect_center_point(box).x, bottom, SEPARATOR_RADIUS, color);
  } else {
    prv_fill_box(ctx, box, color);
  }
#ifdef CONFIG_GRAPHICS_DRAW_FORMAT_8BIT
  if (mix.a != mix.b) {
    prv_mix_in(ctx, mix);
  }
#endif
  if (rounded) {
    separator_draw_line(ctx, grect_center_point(box).x, bottom, SEPARATOR_RADIUS, SEPARATOR_W + 1,
                        separator_get_line_color());
  } else {
    graphics_context_set_fill_color(ctx, separator_get_line_color());
    graphics_fill_rect(ctx, &GRect(box->origin.x, bottom - SEPARATOR_W, box->size.w, SEPARATOR_W));
  }
  ctx->draw_state.clip_box = saved_clip;
  prv_draw_title(frame, ctx, box);
}

static void prv_draw_back(Layer *layer, GContext *ctx) {
  const PopupFrame *frame = PBL_CONTAINER_OF(layer, PopupFrame, back);
  const GRect box = popup_frame_get_box(frame);
  prv_fill_box(ctx, &box, system_theme_get_bg_color());
  if (!frame->header_in_front) {
    prv_draw_header(frame, ctx, &box);
  }
}

//! Middle of the Back button: half of the way down on Round 2, near the top on Time 2
#define BACK_BUTTON_Y PBL_IF_ROUND_ELSE(130, 40)

//! In the margin, next to the Back button
static void prv_draw_back_action(const PopupFrame *frame, GContext *ctx) {
  int16_t x = PBL_IF_ROUND_ELSE(8, 5);
  int16_t y = BACK_BUTTON_Y;
#ifdef CONFIG_ORIENTATION_MANAGER
  const GRect *bounds = &frame->front.bounds;
  if (display_orientation_is_left()) {
    // The display is upside down, so the button is on the other side
    x = bounds->size.w - 1 - x;
    y = bounds->size.h - 1 - y;
  }
#endif
  graphics_context_set_stroke_color(ctx, GColorWhite);
  graphics_context_set_stroke_width(ctx, 2);
  if (frame->back_action == PopupBackDelete) {
    graphics_draw_line(ctx, GPoint(x - 4, y), GPoint(x + 4, y));
    graphics_draw_line(ctx, GPoint(x - 4, y), GPoint(x - 1, y - 3));
    graphics_draw_line(ctx, GPoint(x - 4, y), GPoint(x - 1, y + 3));
  } else {
    graphics_draw_line(ctx, GPoint(x - 3, y - 3), GPoint(x + 3, y + 3));
    graphics_draw_line(ctx, GPoint(x - 3, y + 3), GPoint(x + 3, y - 3));
  }
}

static void prv_draw_front(Layer *layer, GContext *ctx) {
  const PopupFrame *frame = PBL_CONTAINER_OF(layer, PopupFrame, front);
  const GRect box = popup_frame_get_box(frame);
  if (frame->header_in_front) {
    prv_draw_header(frame, ctx, &box);
  }
  // Cover what is outside of the box, then draw its border
#if PBL_ROUND
  const GPoint center = grect_center_point(&box);
  const uint16_t radius = box.size.w / 2;
  graphics_context_set_fill_color(ctx, OUTSIDE_COLOR);
  graphics_fill_radial_internal(ctx, center, radius, radius + 2 * MARGIN, 0, TRIG_MAX_ANGLE);
  graphics_context_set_stroke_color(ctx, GColorBlack);
  graphics_context_set_stroke_width(ctx, BORDER_W);
  graphics_draw_circle(ctx, center, radius);
#else
  const GRect outside = grect_inset(box, GEdgeInsets(-MARGIN / 2));
  graphics_context_set_stroke_color(ctx, OUTSIDE_COLOR);
  graphics_context_set_stroke_width(ctx, MARGIN + 2);
  graphics_draw_round_rect(ctx, &outside, CORNER);
  graphics_context_set_stroke_color(ctx, GColorBlack);
  graphics_context_set_stroke_width(ctx, BORDER_W);
  graphics_draw_round_rect(ctx, &box, CORNER);
#endif
  prv_draw_back_action(frame, ctx);
}

//! The front layer covers the content, so it leaves it the touches
static bool prv_front_contains_point([[maybe_unused]] const Layer *layer,
                                     [[maybe_unused]] const GPoint *point) {
  return false;
}

void popup_frame_init(PopupFrame *frame, const GRect *bounds, int16_t header_h, const char *title,
                      KinoReel *icon) {
  *frame = (PopupFrame){
    .header_h = header_h,
    .icon = icon,
  };
  if (title) {
    strncpy(frame->title, title, sizeof(frame->title) - 1);
  }
  layer_init(&frame->back, bounds);
  layer_set_update_proc(&frame->back, prv_draw_back);
  layer_init(&frame->front, bounds);
  layer_set_update_proc(&frame->front, prv_draw_front);
  layer_set_contains_point_override(&frame->front, prv_front_contains_point);
}

void popup_frame_set_note(PopupFrame *frame, const char *note) {
  strncpy(frame->note, note, sizeof(frame->note) - 1);
  layer_mark_dirty(&frame->back);
}

void popup_frame_set_header_in_front(PopupFrame *frame) {
  frame->header_in_front = true;
}

void popup_frame_set_back_action(PopupFrame *frame, PopupBack action) {
  if (frame->back_action != action) {
    frame->back_action = action;
    layer_mark_dirty(&frame->front);
  }
}

void popup_frame_set_header_color(PopupFrame *frame, PopupColor color) {
  frame->header_color = color;
  layer_mark_dirty(&frame->back);
}

void popup_frame_deinit(PopupFrame *frame) {
  layer_deinit(&frame->back);
  layer_deinit(&frame->front);
  kino_reel_destroy(frame->icon);
}
