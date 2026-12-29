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
#include <pebble/graphics/ui/input.h>
#include <pebble/graphics/ui/window_manager.h>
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
  [PopupColorAlert] = {SOLID(GColorRed), SOLID(GColorRed)},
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

static Mix prv_header_mix(PopupColor color, GColor accent_color) {
  const HeaderColor *header = &s_presets[(color == PopupColorAccent) ? PopupColorGray : color];
  if (color == PopupColorAccent) {
    const uint8_t accent = gcolor_is_transparent(accent_color)
                               ? shell_prefs_get_theme_highlight_color().argb
                               : accent_color.argb;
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
  const Mix mix = prv_header_mix(PopupColorAccent, GColorClear);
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

static void prv_draw_title(const PopupFrame *frame, GContext *ctx, const GRect *box) {
  if (!frame->title[0]) {
    return;
  }
  const GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
  const GSize icon = frame->icon ? kino_reel_get_size(frame->icon) : GSizeZero;
  const GColor fg = popup_frame_get_header_fg_color();
  graphics_context_set_text_color(ctx, fg);
#if PBL_ROUND
  // The icon is above the title, where the box is narrow
  const int16_t bottom = box->origin.y + frame->header_h;
  if (frame->icon) {
    const GPoint origin = GPoint(box->origin.x + (box->size.w - icon.w) / 2, bottom - 27 - icon.h);
    kino_reel_draw_tinted(frame->icon, ctx, origin, fg);
  }
  const GRect text = GRect(box->origin.x + 36, bottom - 28, box->size.w - 72, 22);
  graphics_draw_text(ctx, frame->title, font, text, GTextOverflowModeTrailingEllipsis,
                     GTextAlignmentCenter, nullptr);
#else
  const int16_t text_x = frame->icon ? icon.w + 6 : 0;
  const GSize size = graphics_text_layout_get_max_used_size(
      ctx, frame->title, font, GRect(0, 0, box->size.w - 20 - text_x, 22),
      GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, nullptr);
  const int16_t x = box->origin.x + (box->size.w - text_x - size.w) / 2;
  const int16_t middle = box->origin.y + frame->header_h / 2;
  if (frame->icon) {
    kino_reel_draw_tinted(frame->icon, ctx, GPoint(x, middle - icon.h / 2), fg);
  }
  graphics_draw_text(ctx, frame->title, font, GRect(x + text_x, middle - 13, size.w + 1, 22),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, nullptr);
#endif
}

static void prv_draw_header(const PopupFrame *frame, GContext *ctx, const GRect *box) {
  const bool rounded = frame->header_in_front && separator_is_rounded();
  const int16_t bottom = box->origin.y + frame->header_h;
#ifdef CONFIG_GRAPHICS_DRAW_FORMAT_8BIT
  const Mix mix = prv_header_mix(frame->header_color, frame->accent);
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

#define BACK_CIRCLE_X      PBL_IF_ROUND_ELSE(11, 8)
#define BACK_CIRCLE_R      15
#define BACK_CIRCLE_BORDER 2
//! A finger needs more than the circle
#define BACK_TOUCH_R 26

static GColor prv_accent(const PopupFrame *frame) {
  return gcolor_is_transparent(frame->accent) ? shell_prefs_get_theme_highlight_color()
                                              : frame->accent;
}

static GPoint prv_back_center([[maybe_unused]] const PopupFrame *frame) {
#ifdef CONFIG_ORIENTATION_MANAGER
  const GRect *bounds = &frame->front.bounds;
  if (display_orientation_is_left()) {
    // The display is upside down, so the button is on the other side
    return GPoint(bounds->size.w - 1 - BACK_CIRCLE_X, bounds->size.h - 1 - BACK_BUTTON_Y);
  }
#endif
  return GPoint(BACK_CIRCLE_X, BACK_BUTTON_Y);
}

//! In a circle next to the Back button, cut by the edge of the display
static void prv_draw_back_action(const PopupFrame *frame, GContext *ctx) {
  const GPoint center = prv_back_center(frame);
  const int16_t x = center.x;
  const int16_t y = center.y;
  graphics_context_set_fill_color(ctx, GColorBlack);
  graphics_fill_circle(ctx, GPoint(x, y), BACK_CIRCLE_R);
  GColor glyph_color = GColorWhite;
#if PBL_COLOR
  if (system_theme_is_dark_mode()) {
    // Black alone is lost there
    const GColor accent = prv_accent(frame);
    graphics_context_set_fill_color(ctx, accent);
    graphics_fill_circle(ctx, GPoint(x, y), BACK_CIRCLE_R - BACK_CIRCLE_BORDER);
    glyph_color = gcolor_legible_over(accent);
  }
#endif
  graphics_context_set_stroke_color(ctx, glyph_color);
  graphics_context_set_stroke_width(ctx, 3);
  if (frame->back_action == PopupBackDelete) {
    graphics_draw_line(ctx, GPoint(x - 6, y), GPoint(x + 6, y));
    graphics_draw_line(ctx, GPoint(x - 6, y), GPoint(x - 1, y - 5));
    graphics_draw_line(ctx, GPoint(x - 6, y), GPoint(x - 1, y + 5));
  } else {
    graphics_draw_line(ctx, GPoint(x - 5, y - 5), GPoint(x + 5, y + 5));
    graphics_draw_line(ctx, GPoint(x - 5, y + 5), GPoint(x + 5, y - 5));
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

//! The front layer covers the content, so it only takes the touches around the Back action
static bool prv_front_contains_point(const Layer *layer, const GPoint *point) {
  const GPoint center = prv_back_center(PBL_CONTAINER_OF(layer, PopupFrame, front));
  const int32_t dx = point->x - center.x;
  const int32_t dy = point->y - center.y;
  return dx * dx + dy * dy <= BACK_TOUCH_R * BACK_TOUCH_R;
}

static void prv_press_back(void) {
  graphics_input_haptic(GraphicsHaptic_TouchTick);
  touch_nav_press_back(window_manager_get_touch_nav_state());
}

static void prv_back_tap([[maybe_unused]] GPoint point, [[maybe_unused]] void *context) {
  prv_press_back();
}

static void prv_back_swipe(SwipeDirection direction, [[maybe_unused]] void *context) {
  if (direction == SwipeDirection_Right) {
    prv_press_back();
  }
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
  frame->back_area = (TapArea){.tap = prv_back_tap, .swipe = prv_back_swipe};
  tap_area_init(&frame->back_area, &frame->front);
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

void popup_frame_set_accent(PopupFrame *frame, GColor accent) {
  frame->accent = accent;
  layer_mark_dirty(&frame->back);
}

void popup_frame_deinit(PopupFrame *frame) {
  tap_area_deinit(&frame->back_area);
  layer_deinit(&frame->back);
  layer_deinit(&frame->front);
  kino_reel_destroy(frame->icon);
}
