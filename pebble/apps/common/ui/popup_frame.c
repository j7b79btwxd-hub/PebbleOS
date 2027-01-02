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
#include <pebble/graphics/ui/menu_layer_private.h>
#include <pebble/graphics/ui/window_manager.h>
#include <pebble/shell/prefs.h>
#include <pebble/shell/system_theme.h>
#include <pebble/ui/kino/reel_tint.h>
#include <pebble/ui/popup_frame.h>
#include <pebble/ui/separator.h>

//! Space around the box, and less of it to have more room inside
#define MARGIN        PBL_IF_ROUND_ELSE(18, 12)
#define MARGIN_THIN   PBL_IF_ROUND_ELSE(8, 5)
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

static int16_t prv_get_margin(const PopupFrame *frame) {
  return frame->thin_border ? MARGIN_THIN : MARGIN;
}

GRect popup_frame_get_box(const PopupFrame *frame) {
  return grect_inset(frame->back.bounds, GEdgeInsets(prv_get_margin(frame)));
}

GRect popup_frame_get_content(const PopupFrame *frame) {
  return grect_inset(popup_frame_get_box(frame), GEdgeInsets(frame->header_h, 0, 0, 0));
}

GRect popup_frame_get_list_frame(const PopupFrame *frame) {
  return popup_frame_get_box(frame);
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

//! Middle of the x or the arrow
#define BACK_ACTION_X PBL_IF_ROUND_ELSE(13, 10)
#define BACK_CURVE_R  PBL_IF_ROUND_ELSE(46, 36)
//! How much of the curve is on the screen
#define BACK_CURVE_W PBL_IF_ROUND_ELSE(27, 21)
//! A finger needs more than what is drawn
#define BACK_TOUCH_R 26

static GPoint prv_back_center([[maybe_unused]] const PopupFrame *frame) {
#ifdef CONFIG_ORIENTATION_MANAGER
  const GRect *bounds = &frame->front.bounds;
  if (display_orientation_is_left()) {
    // The display is upside down, so the button is on the other side
    return GPoint(bounds->size.w - 1 - BACK_ACTION_X, bounds->size.h - 1 - BACK_BUTTON_Y);
  }
#endif
  return GPoint(BACK_ACTION_X, BACK_BUTTON_Y);
}

//! On a black curve next to the Back button, like the action bar of the apps
static void prv_draw_back_action(const PopupFrame *frame, GContext *ctx) {
  const GPoint center = prv_back_center(frame);
  const int16_t x = center.x;
  const int16_t y = center.y;
  const int16_t inset = BACK_CURVE_R - BACK_CURVE_W;
  const bool on_right = x > frame->front.bounds.size.w / 2;
  graphics_context_set_fill_color(ctx, GColorBlack);
  graphics_fill_circle(ctx, GPoint(on_right ? frame->front.bounds.size.w - 1 + inset : -inset, y),
                       BACK_CURVE_R);
  graphics_context_set_stroke_color(ctx, GColorWhite);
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

//! Shorter lists are on the screen as a whole
#define SCROLL_BAR_MIN_ROWS 3
#define SCROLL_BAR_W        4
//! From the border of the box
#define SCROLL_BAR_GAP 4

//! The part of the list that is on the screen, out of what goes through it, in thousandths
static void prv_get_scroll_bar(const PopupFrame *frame, int32_t *start, int32_t *length) {
  const ScrollLayer *scroll = &frame->list->scroll_layer;
  const int32_t row_h = frame->list->selection.h;
  const int32_t content_h = scroll_layer_get_content_size(scroll).h;
  const int32_t view_h = popup_frame_get_content(frame).size.h;
  const int32_t travel = PBL_MAX(content_h - row_h, 1);
  const int32_t middle =
      scroll->layer.frame.size.h / 2 - scroll_layer_get_content_offset((ScrollLayer *)scroll).y;
  const int32_t moved = PBL_CLAMP(middle - row_h / 2, 0, travel);
  *length = 1000 * view_h / (travel + view_h);
  *start = 1000 * moved / (travel + view_h);
}

//! As prv_get_scroll_bar(), for content that is not a list
static void prv_get_plain_scroll_bar(const ScrollLayer *scroll, int32_t *start, int32_t *length) {
  const int32_t content_h = PBL_MAX(scroll_layer_get_content_size(scroll).h, 1);
  const int32_t view_h = PBL_MIN(scroll->layer.frame.size.h, content_h);
  const int32_t moved = -scroll_layer_get_content_offset((ScrollLayer *)scroll).y;
  *length = 1000 * view_h / content_h;
  *start = 1000 * PBL_CLAMP(moved, 0, content_h - view_h) / content_h;
}

static bool prv_has_scroll_bar(const PopupFrame *frame) {
  if (frame->scroll) {
    return scroll_layer_get_content_size(frame->scroll).h > frame->scroll->layer.frame.size.h;
  }
  MenuLayer *list = frame->list;
  return list &&
         list->callbacks.get_num_rows(list, 0, list->callback_context) >= SCROLL_BAR_MIN_ROWS;
}

static void prv_draw_scroll_bar(const PopupFrame *frame, GContext *ctx, const GRect *box) {
  if (!prv_has_scroll_bar(frame)) {
    return;
  }
  int32_t start, length;
  if (frame->scroll) {
    prv_get_plain_scroll_bar(frame->scroll, &start, &length);
  } else {
    prv_get_scroll_bar(frame, &start, &length);
  }
  const bool dark = system_theme_is_dark_mode();
  const GColor colors[] = {dark ? GColorDarkGray : GColorLightGray, system_theme_get_fg_color()};
  const int32_t from[] = {0, start};
  const int32_t to[] = {1000, start + length};
  // The track, then the thumb
  for (size_t i = 0; i < PBL_ARRAY_SIZE(colors); i++) {
#if PBL_ROUND
    // Along the right side, around the middle
    const int32_t sweep = PBL_DEG_TO_TRIGANGLE(44);
    const int32_t top = PBL_DEG_TO_TRIGANGLE(90) - sweep / 2;
    const GPoint center = grect_center_point(box);
    const int16_t radius = box->size.w / 2 - SCROLL_BAR_GAP;
    graphics_context_set_fill_color(ctx, colors[i]);
    graphics_fill_radial_internal(ctx, center, radius - SCROLL_BAR_W, radius,
                                  top + sweep * from[i] / 1000, top + sweep * to[i] / 1000);
#else
    const GRect content = popup_frame_get_content(frame);
    const int16_t h = content.size.h - 2 * CORNER;
    const GRect bar = GRect(grect_get_max_x(box) - SCROLL_BAR_GAP - SCROLL_BAR_W,
                            content.origin.y + CORNER + (int16_t)(h * from[i] / 1000), SCROLL_BAR_W,
                            (int16_t)(h * (to[i] - from[i]) / 1000));
    graphics_context_set_fill_color(ctx, colors[i]);
    graphics_fill_round_rect(ctx, &bar, SCROLL_BAR_W / 2, GCornersAll);
#endif
  }
}

static void prv_draw_front(Layer *layer, GContext *ctx) {
  const PopupFrame *frame = PBL_CONTAINER_OF(layer, PopupFrame, front);
  const GRect box = popup_frame_get_box(frame);
  if (frame->header_in_front) {
    prv_draw_header(frame, ctx, &box);
  }
  prv_draw_scroll_bar(frame, ctx, &box);
  // Cover what is outside of the box, then draw its border
  const int16_t margin = prv_get_margin(frame);
#if PBL_ROUND
  const GPoint center = grect_center_point(&box);
  const uint16_t radius = box.size.w / 2;
  graphics_context_set_fill_color(ctx, OUTSIDE_COLOR);
  graphics_fill_radial_internal(ctx, center, radius, radius + 2 * margin, 0, TRIG_MAX_ANGLE);
  graphics_context_set_stroke_color(ctx, GColorBlack);
  graphics_context_set_stroke_width(ctx, BORDER_W);
  graphics_draw_circle(ctx, center, radius);
#else
  const GRect outside = grect_inset(box, GEdgeInsets(-margin / 2));
  graphics_context_set_stroke_color(ctx, OUTSIDE_COLOR);
  graphics_context_set_stroke_width(ctx, margin + 2);
  graphics_draw_round_rect(ctx, &outside, CORNER);
  graphics_context_set_stroke_color(ctx, GColorBlack);
  graphics_context_set_stroke_width(ctx, BORDER_W);
  graphics_draw_round_rect(ctx, &box, CORNER);
#endif
  prv_draw_back_action(frame, ctx);
}

static bool prv_is_on_back(const PopupFrame *frame, GPoint point) {
  const GPoint center = prv_back_center(frame);
  const int32_t dx = point.x - center.x;
  const int32_t dy = point.y - center.y;
  return dx * dx + dy * dy <= BACK_TOUCH_R * BACK_TOUCH_R;
}

//! The front layer covers the content, so it only takes the touches around the Back action. A list
//! takes them all.
static bool prv_front_contains_point(const Layer *layer, const GPoint *point) {
  const PopupFrame *frame = PBL_CONTAINER_OF(layer, PopupFrame, front);
  return !frame->list && prv_is_on_back(frame, *point);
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

#ifdef CONFIG_TOUCH
// The list gets the touches of the whole window

static const TouchNavWidgetOps *prv_list_ops(void) {
  return menu_layer_touch_get_default_ops();
}

//! @return The point is on the rows, not on the header above them
static bool prv_is_on_rows(const PopupFrame *frame, GPoint point) {
  return point.y >= popup_frame_get_content(frame).origin.y && !prv_is_on_back(frame, point);
}

static void prv_list_touchdown(void *widget) {
  prv_list_ops()->touchdown(((PopupFrame *)widget)->list);
}

static void prv_list_pan_started(void *widget) {
  prv_list_ops()->pan_started(((PopupFrame *)widget)->list);
}

static GPointReturn prv_list_get_base(void *widget) {
  return prv_list_ops()->get_base_offset(((PopupFrame *)widget)->list);
}

static void prv_list_pan_update(void *widget, GPoint base, GPoint delta) {
  prv_list_ops()->pan_update(((PopupFrame *)widget)->list, base, delta);
}

static void prv_list_pan_snap(void *widget, GPoint base, GPoint delta, GPoint velocity) {
  prv_list_ops()->pan_snap(((PopupFrame *)widget)->list, base, delta, velocity);
}

static void prv_list_pan_cancel(void *widget) {
  prv_list_ops()->pan_cancel(((PopupFrame *)widget)->list);
}

static void prv_list_tap(void *widget, GPoint point) {
  PopupFrame *frame = widget;
  if (prv_is_on_back(frame, point)) {
    prv_press_back();
  } else if (prv_is_on_rows(frame, point)) {
    prv_list_ops()->tap(frame->list, point);
  }
}

static void prv_list_long_press(void *widget, GPoint point) {
  PopupFrame *frame = widget;
  if (prv_is_on_rows(frame, point)) {
    prv_list_ops()->long_press(frame->list, point);
  }
}

static void prv_list_hold(void *widget, GPoint point, bool held) {
  PopupFrame *frame = widget;
  if (frame->list_hold && prv_is_on_rows(frame, point)) {
    frame->list_hold(frame->list_context, point, held);
  }
}

static void prv_list_swipe(void *widget, SwipeDirection direction) {
  prv_list_ops()->swipe(((PopupFrame *)widget)->list, direction);
}

static const TouchNavWidgetOps s_list_ops = {
  .touchdown = prv_list_touchdown,
  .pan_started = prv_list_pan_started,
  .get_base_offset = prv_list_get_base,
  .pan_update = prv_list_pan_update,
  .pan_snap = prv_list_pan_snap,
  .pan_cancel = prv_list_pan_cancel,
  .tap = prv_list_tap,
  .long_press = prv_list_long_press,
  .hold = prv_list_hold,
  .swipe = prv_list_swipe,
};

static void prv_take_touches(PopupFrame *frame, Layer *root) {
  TouchNavState *state = window_manager_get_touch_nav_state();
  // Instead of the list by itself, which would not get the ones that start next to it
  touch_nav_registry_remove(state, TouchNavWidgetType_Menu,
                            (TouchNavWidgetNode *)&frame->list->touch_nav_node);
  touch_nav_registry_add(state, TouchNavWidgetType_Menu, &frame->list_node, root, &s_list_ops,
                         frame);
}

static void prv_leave_touches(PopupFrame *frame) {
  touch_nav_registry_remove(window_manager_get_touch_nav_state(), TouchNavWidgetType_Menu,
                            &frame->list_node);
}
#else
static void prv_take_touches([[maybe_unused]] PopupFrame *frame, [[maybe_unused]] Layer *root) {
}

static void prv_leave_touches([[maybe_unused]] PopupFrame *frame) {
}
#endif

void popup_frame_attach_list(PopupFrame *frame, MenuLayer *list, Layer *root, PopupListHold hold,
                             void *context) {
  frame->list = list;
  frame->list_hold = hold;
  frame->list_context = context;
  // The popup has its own
  menu_layer_set_scrollbar_hidden(list, true);
  prv_take_touches(frame, root);
}

void popup_frame_attach_scroll(PopupFrame *frame, const ScrollLayer *scroll) {
  frame->scroll = scroll;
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

void popup_frame_set_note(PopupFrame *frame, const char *note) {
  strncpy(frame->note, note, sizeof(frame->note) - 1);
  layer_mark_dirty(&frame->back);
}

void popup_frame_set_thin_border(PopupFrame *frame) {
  frame->thin_border = true;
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
  if (frame->list) {
    prv_leave_touches(frame);
  }
  tap_area_deinit(&frame->back_area);
  layer_deinit(&frame->back);
  layer_deinit(&frame->front);
  kino_reel_destroy(frame->icon);
}
