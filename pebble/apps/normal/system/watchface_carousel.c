/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "watchface_carousel.h"

#include <string.h>

#include <pbl/i18n/i18n.h>
#include <pbl/util/math.h>
#include <pbl/util/size.h>

#include <pebble/applib/app_malloc.h>
#include <pebble/applib/graphics/fonts.h>
#include <pebble/applib/graphics/graphics.h>
#include <pebble/graphics/animation/animation.h>
#include <pebble/graphics/draw/gcontext.h>
#include <pebble/graphics/ui/input.h>
#include <pebble/graphics/ui/recognizer/touch_nav.h>
#include <pebble/graphics/ui/window.h>
#include <pebble/graphics/ui/window_manager.h>
#include <pebble/process_management/app_menu_data_source.h>
#include <pebble/process_management/recent_apps.h>
#include <pebble/process_management/watchface_previews.h>
#include <pebble/shell/prefs.h>
#include <pebble/shell/system_theme.h>
#include <pebble/ui/app_window_stack.h>
#include <resource/resource_ids.auto.h>

#define FULL_W WATCHFACE_PREVIEW_W
#define FULL_H WATCHFACE_PREVIEW_H
#define CARD_W WATCHFACE_PREVIEW_HALF_W
#define CARD_H WATCHFACE_PREVIEW_HALF_H

//! Space between two cards
#define CARD_GAP  PBL_IF_ROUND_ELSE(24, 18)
#define FULL_GAP  12
#define CARD_TOP  WATCHFACE_CAROUSEL_CARD.origin.y
#define TITLE_TOP PBL_IF_ROUND_ELSE(28, 16)
#define TITLE_H   24
#define NAME_H    30
#define NAME_TOP  (WATCHFACE_CAROUSEL_NAME_MIDDLE - NAME_H / 2)
//! What a line of text there can use
#define NAME_MAX_W  PBL_IF_ROUND_ELSE(164, 188)
#define TITLE_MAX_W 164
#define ICON_GAP    6

#define TILE_PADDING 3
#define TILE_CORNER  6
#define RING_W       5
#define HALO_W       2

#define CARD_CORNER 8

//! The name over a full screen picture
#define LABEL_BOTTOM  PBL_IF_ROUND_ELSE(30, 10)
#define LABEL_MAX_W   PBL_IF_ROUND_ELSE(160, 180)
#define LABEL_PADDING 12
#define LABEL_LINE_H  24
#define LABEL_CORNER  12

#define ANIMATION_MS 200
//! The cards go on for this long at the speed of the finger that let go
#define FLING_MS 150
//! A speed that goes at least to the next card
#define FLICK_MIN_PX_S 250
//! Past the ends, the cards move this many times less than the finger
#define PULL_DAMPING 3
#define REPEAT_MS    250

//! The selected card and the ones next to it, and two that are about to come
#define NUM_PICTURES 5
#define HALF_LEN     (CARD_W * CARD_H)
//! For the stack, the list of the watchfaces and their icons
#define OTHER_MEMORY (24 * 1024)

// Otherwise a watch should not offer these menus
static_assert(NUM_PICTURES * HALF_LEN + OTHER_MEMORY <= CONFIG_APP_RAM_4X_SEGMENT_SIZE);
static_assert(WATCHFACE_PREVIEW_MAX_LEN + 2 * HALF_LEN + OTHER_MEMORY <=
              CONFIG_APP_RAM_4X_SEGMENT_SIZE);

typedef struct {
  AppInstallId id; //!< INSTALL_ID_INVALID if free
  uint8_t *data;   //!< NULL if there is none
  size_t len;      //!< of a compressed full picture, or 0 for pixels at half the size
} Picture;

typedef struct {
  Window window;
  Layer layer;
  AppMenuDataSource data_source;
  TouchNavWidgetNode touch_node;
  WatchfaceCarouselConfig config;
  Picture pictures[NUM_PICTURES];
  int16_t selected;
  int32_t scroll; //!< in pixels: a multiple of the pitch when a card is centered
  int32_t scroll_from;
  int32_t drag_from;
  bool dragging;
  Animation *animation;
} Carousel;

/////////////////////
// Cards

static int16_t prv_num_first(const Carousel *carousel) {
  return carousel->config.first_label ? 1 : 0;
}

static int16_t prv_count(Carousel *carousel) {
  return (int16_t)(app_menu_data_source_get_count(&carousel->data_source) +
                   prv_num_first(carousel));
}

//! @return The watchface of a card, or NULL for the card before them
static AppMenuNode *prv_get_node(Carousel *carousel, int16_t index) {
  const int16_t row = index - prv_num_first(carousel);
  return (row < 0) ? nullptr
                   : app_menu_data_source_get_node_at_index(&carousel->data_source, (uint16_t)row);
}

//! @return The watchface of the picture of a card
static AppMenuNode *prv_get_pictured_node(Carousel *carousel, int16_t index) {
  AppMenuNode *node = prv_get_node(carousel, index);
  if (node) {
    return node;
  }
  const uint16_t row = app_menu_data_source_get_index_of_app_with_install_id(
      &carousel->data_source, carousel->config.first_watchface);
  return (row == MENU_INDEX_NOT_FOUND)
             ? nullptr
             : app_menu_data_source_get_node_at_index(&carousel->data_source, row);
}

static int32_t prv_pitch(const Carousel *carousel) {
  return carousel->config.full_screen ? FULL_W + FULL_GAP : CARD_W + CARD_GAP;
}

static int16_t prv_nearest(Carousel *carousel, int32_t scroll) {
  const int32_t pitch = prv_pitch(carousel);
  const int32_t index = (PBL_MAX(scroll, 0) + pitch / 2) / pitch;
  return (int16_t)PBL_CLAMP(index, 0, PBL_MAX(prv_count(carousel) - 1, 0));
}

/////////////////////
// Pictures

static Picture *prv_find_picture(Carousel *carousel, AppInstallId id) {
  for (size_t i = 0; i < NUM_PICTURES; i++) {
    if (carousel->pictures[i].id == id) {
      return &carousel->pictures[i];
    }
  }
  return nullptr;
}

static void prv_free_picture(Picture *picture) {
  app_free(picture->data);
  *picture = (Picture){.id = INSTALL_ID_INVALID};
}

static void prv_load_picture(Carousel *carousel, int16_t index) {
  if (index < 0 || index >= prv_count(carousel)) {
    return;
  }
  const AppMenuNode *node = prv_get_pictured_node(carousel, index);
  if (!node || prv_find_picture(carousel, node->install_id)) {
    return;
  }
  Picture *picture = prv_find_picture(carousel, INSTALL_ID_INVALID);
  if (!picture) {
    return;
  }
  const Uuid uuid = node->uuid;
  picture->id = node->install_id;
  if (carousel->config.full_screen) {
    const size_t max_len = (index == carousel->selected) ? WATCHFACE_PREVIEW_MAX_LEN : HALF_LEN;
    picture->data = watchface_preview_load(&uuid, max_len, &picture->len);
    if (picture->data) {
      return;
    }
  }
  picture->len = 0;
  picture->data = app_malloc(HALF_LEN);
  if (picture->data && !watchface_preview_read_half(&uuid, picture->data)) {
    app_free(picture->data);
    picture->data = nullptr;
  }
}

//! Only the selected card can have a big picture, and it does not stay at half the size
static bool prv_has_right_size(Carousel *carousel, const Picture *picture) {
  const AppMenuNode *node = prv_get_pictured_node(carousel, carousel->selected);
  const bool selected = node && node->install_id == picture->id;
  return !carousel->config.full_screen || (selected ? picture->len > 0 : picture->len <= HALF_LEN);
}

//! How far from the selected card there are pictures
static int16_t prv_reach(const Carousel *carousel) {
  return carousel->config.full_screen ? 1 : NUM_PICTURES / 2;
}

//! Keep the pictures around the selected card
static void prv_update_pictures(Carousel *carousel) {
  const int16_t reach = prv_reach(carousel);
  for (size_t i = 0; i < NUM_PICTURES; i++) {
    Picture *picture = &carousel->pictures[i];
    bool is_near = false;
    for (int16_t d = -reach; d <= reach && picture->id != INSTALL_ID_INVALID; d++) {
      const int16_t index = carousel->selected + d;
      if (index >= 0 && index < prv_count(carousel)) {
        const AppMenuNode *node = prv_get_pictured_node(carousel, index);
        is_near |= node && node->install_id == picture->id;
      }
    }
    if (!is_near || !prv_has_right_size(carousel, picture)) {
      prv_free_picture(picture);
    }
  }
  prv_load_picture(carousel, carousel->selected);
  for (int16_t d = 1; d <= reach; d++) {
    prv_load_picture(carousel, carousel->selected + d);
    prv_load_picture(carousel, carousel->selected - d);
  }
}

/////////////////////
// Drawing

static GColor prv_background(void) {
  return system_theme_is_dark_mode() ? GColorDarkGray : GColorLightGray;
}

//! @return How far a row of a card at half the size is from its sides, at both ends
static int16_t prv_card_inset(int16_t y) {
#if PBL_ROUND
  return CARD_W / 2 - recent_apps_circle_half_width(CARD_W, y);
#else
  const int16_t from_end = PBL_MIN(y, CARD_H - 1 - y);
  return (from_end >= CARD_CORNER)
             ? 0
             : CARD_CORNER - recent_apps_circle_half_width(2 * CARD_CORNER, from_end);
#endif
}

//! Copy pixels to a row of the display
static void prv_copy_row(const GBitmap *framebuffer, int16_t y, int16_t x, const uint8_t *pixels,
                         int16_t width) {
  const GBitmapDataRowInfo row = gbitmap_get_data_row_info(framebuffer, (uint16_t)y);
  const int16_t from = PBL_MAX(x, row.min_x);
  const int16_t to = PBL_MIN(x + width - 1, row.max_x);
  if (from <= to) {
    memcpy(&row.data[from], &pixels[from - x], (size_t)(to - from + 1));
  }
}

static void prv_draw_half_picture(GContext *ctx, const Picture *picture, int16_t left) {
  GBitmap *framebuffer = graphics_capture_frame_buffer(ctx);
  if (!framebuffer) {
    return;
  }
  for (int16_t y = 0; y < CARD_H; y++) {
    const int16_t inset = prv_card_inset(y);
    prv_copy_row(framebuffer, CARD_TOP + y, left + inset, &picture->data[y * CARD_W + inset],
                 CARD_W - 2 * inset);
  }
  graphics_release_frame_buffer(ctx, framebuffer);
}

static void prv_draw_full_picture(GContext *ctx, const Picture *picture, int16_t left) {
  static uint8_t s_row[FULL_W];
  GBitmap *framebuffer = graphics_capture_frame_buffer(ctx);
  if (!framebuffer) {
    return;
  }
  if (picture->len == 0) {
    for (int16_t y = 0; y < FULL_H; y++) {
      const uint8_t *half_row = &picture->data[y / 2 * CARD_W];
      for (int16_t x = 0; x < FULL_W; x++) {
        s_row[x] = half_row[x / 2];
      }
      prv_copy_row(framebuffer, y, left, s_row, FULL_W);
    }
    graphics_release_frame_buffer(ctx, framebuffer);
    return;
  }
  WatchfacePreviewReader reader = {.data = picture->data, .end = &picture->data[picture->len]};
  for (int16_t y = 0; y < FULL_H && watchface_preview_read_row(&reader, s_row); y++) {
    prv_copy_row(framebuffer, y, left, s_row, FULL_W);
  }
  graphics_release_frame_buffer(ctx, framebuffer);
}

//! On a white tile, as the icons are made for a white background
static void prv_draw_icon(GContext *ctx, const GBitmap *icon, GPoint origin) {
  const GSize size = icon->bounds.size;
  const GRect tile =
      GRect(origin.x, origin.y, size.w + 2 * TILE_PADDING, size.h + 2 * TILE_PADDING);
  graphics_context_set_fill_color(ctx, GColorWhite);
  graphics_fill_round_rect(ctx, &tile, TILE_CORNER, GCornersAll);
  graphics_context_set_tint_color(ctx, GColorBlack);
  graphics_context_set_compositing_mode(
      ctx, (gbitmap_get_format(icon) == GBitmapFormat1Bit) ? GCompOpTint : GCompOpSet);
  graphics_draw_bitmap_in_rect(
      ctx, icon, &(GRect){GPoint(origin.x + TILE_PADDING, origin.y + TILE_PADDING), size});
  graphics_context_set_compositing_mode(ctx, GCompOpAssign);
}

//! What there is without a picture: the icon of the watchface
static void prv_draw_placeholder(Carousel *carousel, GContext *ctx, AppMenuNode *node,
                                 const GRect *rect) {
  graphics_context_set_text_color(ctx, GColorWhite);
  const int16_t center_y = rect->origin.y + rect->size.h / 2;
  GBitmap *icon = node ? app_menu_data_source_get_node_icon(&carousel->data_source, node) : nullptr;
  if (icon) {
    const GSize size = icon->bounds.size;
    prv_draw_icon(ctx, icon,
                  GPoint(rect->origin.x + (rect->size.w - size.w) / 2 - TILE_PADDING,
                         center_y - size.h - 2 * TILE_PADDING));
  }
  /// In place of the picture of a watchface
  graphics_draw_text(ctx, pbl_i18n_get("No preview", carousel),
                     fonts_get_system_font(FONT_KEY_GOTHIC_14),
                     GRect(rect->origin.x + (rect->size.w - 84) / 2, center_y + 2, 84, 32),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);
}

//! @param grow How far the middle of the line is outside of the card
static void prv_draw_outline(GContext *ctx, int16_t left, int16_t grow, uint8_t width,
                             GColor color) {
  graphics_context_set_stroke_color(ctx, color);
  graphics_context_set_stroke_width(ctx, width);
#if PBL_ROUND
  graphics_draw_circle(ctx, GPoint(left + CARD_W / 2, CARD_TOP + CARD_H / 2), CARD_W / 2 + grow);
#else
  const GRect rect = grect_inset(GRect(left, CARD_TOP, CARD_W, CARD_H), GEdgeInsets(-grow));
  graphics_draw_round_rect(ctx, &rect, CARD_CORNER + grow);
#endif
}

//! As the cards of the recent apps
static void prv_draw_border(GContext *ctx, int16_t left, bool selected) {
  prv_draw_outline(ctx, left, -1, 3, GColorBlack);
  if (selected) {
    prv_draw_outline(ctx, left, 1 + RING_W + HALO_W / 2, HALO_W + 1, GColorWhite);
    prv_draw_outline(ctx, left, 1 + RING_W / 2, RING_W, shell_prefs_get_theme_highlight_color());
  }
}

static void prv_draw_card(Carousel *carousel, GContext *ctx, int16_t index, int16_t left) {
  const bool full = carousel->config.full_screen;
  AppMenuNode *node = prv_get_pictured_node(carousel, index);
  const Picture *picture = node ? prv_find_picture(carousel, node->install_id) : nullptr;
  if (picture && picture->data) {
    if (full) {
      prv_draw_full_picture(ctx, picture, left);
    } else {
      prv_draw_half_picture(ctx, picture, left);
    }
  } else {
    const GRect rect =
        full ? GRect(left, 0, FULL_W, FULL_H) : GRect(left, CARD_TOP, CARD_W, CARD_H);
    graphics_context_set_fill_color(ctx, GColorBlack);
    graphics_fill_round_rect(ctx, &rect, full ? 0 : PBL_IF_ROUND_ELSE(CARD_W / 2, CARD_CORNER),
                             full ? GCornerNone : GCornersAll);
    prv_draw_placeholder(carousel, ctx, node, &rect);
  }
  if (!full) {
    prv_draw_border(ctx, left, index == carousel->selected);
  }
}

static const char *prv_get_name(Carousel *carousel, int16_t index) {
  const AppMenuNode *node = prv_get_node(carousel, index);
  return node ? node->name : carousel->config.first_label;
}

static void prv_draw_title(GContext *ctx, const void *i18n_owner) {
  graphics_context_set_text_color(ctx, system_theme_get_fg_color());
  graphics_draw_text(ctx, pbl_i18n_get("Change watchface", i18n_owner),
                     fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
                     GRect((FULL_W - TITLE_MAX_W) / 2, TITLE_TOP, TITLE_MAX_W, TITLE_H),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);
}

void watchface_carousel_draw_empty(GContext *ctx, const void *i18n_owner) {
  graphics_context_set_fill_color(ctx, prv_background());
  graphics_fill_rect(ctx, &GRect(0, 0, FULL_W, FULL_H));
  prv_draw_title(ctx, i18n_owner);
  const GRect card = WATCHFACE_CAROUSEL_CARD;
  graphics_context_set_fill_color(ctx, system_theme_get_bg_color());
  graphics_fill_round_rect(ctx, &card, PBL_IF_ROUND_ELSE(CARD_W / 2, CARD_CORNER), GCornersAll);
  prv_draw_border(ctx, card.origin.x, true /* selected */);
}

//! @return The width of a text on one line
static int16_t prv_text_width(GContext *ctx, const char *text, GFont font) {
  return graphics_text_layout_get_max_used_size(ctx, text, font, GRect(0, 0, 1000, NAME_H),
                                                GTextOverflowModeTrailingEllipsis,
                                                GTextAlignmentLeft, nullptr)
      .w;
}

//! The icon and the name below a card
static void prv_draw_name(Carousel *carousel, GContext *ctx) {
  const char *name = prv_get_name(carousel, carousel->selected);
  AppMenuNode *node = prv_get_node(carousel, carousel->selected);
  const GBitmap *icon =
      node ? app_menu_data_source_get_node_icon(&carousel->data_source, node) : nullptr;
  const int16_t icon_w = icon ? icon->bounds.size.w + 2 * TILE_PADDING + ICON_GAP : 0;
  const int16_t max_w = NAME_MAX_W - icon_w;
  GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD);
  int16_t top = NAME_TOP;
  int16_t text_w = prv_text_width(ctx, name, font);
  if (text_w > max_w) {
    font = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
    top += 4;
    text_w = PBL_MIN(prv_text_width(ctx, name, font), max_w);
  }
  const int16_t left = (FULL_W - icon_w - text_w) / 2;
  if (icon) {
    // The middle of the letters is a bit below the one of their line
    const int16_t icon_top = NAME_TOP + (NAME_H - icon->bounds.size.h) / 2 - TILE_PADDING + 2;
    prv_draw_icon(ctx, icon, GPoint(left, icon_top));
  }
  graphics_context_set_text_color(ctx, system_theme_get_fg_color());
  graphics_draw_text(ctx, name, font, GRect(left + icon_w, top, text_w, NAME_H - 4),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, nullptr);
}

//! The name over a full screen picture
static void prv_draw_label(Carousel *carousel, GContext *ctx) {
  const char *name = prv_get_name(carousel, carousel->selected);
  const GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
  const int16_t text_w = graphics_text_layout_get_max_used_size(
                             ctx, name, font, GRect(0, 0, LABEL_MAX_W - 2 * LABEL_PADDING, 22),
                             GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr)
                             .w;
  const int16_t width = text_w + 2 * LABEL_PADDING;
  const int16_t height = LABEL_LINE_H + 4;
  const GRect box = GRect((FULL_W - width) / 2, FULL_H - LABEL_BOTTOM - height, width, height);
  graphics_context_set_fill_color(ctx, GColorBlack);
  graphics_fill_round_rect(ctx, &box, LABEL_CORNER, GCornersAll);
  graphics_context_set_stroke_color(ctx, shell_prefs_get_theme_highlight_color());
  graphics_context_set_stroke_width(ctx, 3);
  graphics_draw_round_rect(ctx, &box, LABEL_CORNER);
  graphics_context_set_text_color(ctx, GColorWhite);
  graphics_draw_text(ctx, name, font,
                     GRect(box.origin.x + LABEL_PADDING - 2, box.origin.y,
                           width - 2 * LABEL_PADDING + 4, LABEL_LINE_H),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);
}

static void prv_update_proc(Layer *layer, GContext *ctx) {
  Carousel *carousel = window_get_user_data(layer_get_window(layer));
  const bool full = carousel->config.full_screen;
  graphics_context_set_fill_color(ctx, full ? GColorBlack : prv_background());
  graphics_fill_rect(ctx, &layer->bounds);
  const int16_t count = prv_count(carousel);
  if (count == 0) {
    return;
  }
  const int32_t width = full ? FULL_W : CARD_W;
  for (int16_t i = 0; i < count; i++) {
    const int32_t left = (FULL_W - width) / 2 + i * prv_pitch(carousel) - carousel->scroll;
    if (left < FULL_W && left + width > 0) {
      prv_draw_card(carousel, ctx, i, (int16_t)left);
    }
  }
  if (full) {
    prv_draw_label(carousel, ctx);
  } else {
    prv_draw_title(ctx, carousel);
    prv_draw_name(carousel, ctx);
  }
}

/////////////////////
// Moving

static void prv_set_selected(Carousel *carousel, int16_t index) {
  carousel->selected = index;
  prv_update_pictures(carousel);
  layer_mark_dirty(&carousel->layer);
}

static void prv_animation_update(Animation *animation, const AnimationProgress progress) {
  Carousel *carousel = animation_get_context(animation);
  const int32_t to = carousel->selected * prv_pitch(carousel);
  carousel->scroll = carousel->scroll_from + (int32_t)((int64_t)(to - carousel->scroll_from) *
                                                       progress / ANIMATION_NORMALIZED_MAX);
  layer_mark_dirty(&carousel->layer);
}

static void prv_animation_stopped(Animation *animation, [[maybe_unused]] bool finished,
                                  void *context) {
  Carousel *carousel = context;
  if (carousel->animation == animation) {
    carousel->animation = nullptr;
  }
}

static void prv_stop_animation(Carousel *carousel) {
  if (carousel->animation) {
    animation_unschedule(carousel->animation);
  }
}

static void prv_go_to(Carousel *carousel, int16_t index) {
  static const AnimationImplementation s_impl = {.update = prv_animation_update};
  prv_stop_animation(carousel);
  prv_set_selected(carousel, index);
  carousel->scroll_from = carousel->scroll;
  Animation *animation = animation_create();
  carousel->animation = animation;
  animation_set_implementation(animation, &s_impl);
  animation_set_duration(animation, ANIMATION_MS);
  animation_set_curve(animation, AnimationCurveEaseOut);
  animation_set_handlers(animation, (AnimationHandlers){.stopped = prv_animation_stopped},
                         carousel);
  animation_schedule(animation);
}

static void prv_step(Carousel *carousel, int16_t step) {
  const int16_t count = prv_count(carousel);
  const int16_t index = carousel->selected + step;
  if (index >= 0 && index < count) {
    prv_go_to(carousel, index);
  } else if (count > 1 && shell_prefs_get_menu_scroll_wrap_around_enable()) {
    // To the other end at once, as there is nothing to show on the way
    prv_stop_animation(carousel);
    prv_set_selected(carousel, (index < 0) ? count - 1 : 0);
    carousel->scroll = carousel->selected * prv_pitch(carousel);
  }
}

static void prv_choose(Carousel *carousel) {
  if (prv_count(carousel) == 0) {
    return;
  }
  const AppMenuNode *node = prv_get_node(carousel, carousel->selected);
  carousel->config.select(node ? node->install_id : INSTALL_ID_INVALID, carousel->config.context);
}

/////////////////////
// Buttons

static void prv_click_up([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  prv_step(context, -1);
}

static void prv_click_down([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  prv_step(context, 1);
}

static void prv_click_select([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  prv_choose(context);
}

static void prv_click_config([[maybe_unused]] void *context) {
  window_single_repeating_click_subscribe(BUTTON_ID_UP, REPEAT_MS, prv_click_up);
  window_single_repeating_click_subscribe(BUTTON_ID_DOWN, REPEAT_MS, prv_click_down);
  window_single_click_subscribe(BUTTON_ID_SELECT, prv_click_select);
}

/////////////////////
// Touch

#ifdef CONFIG_TOUCH
static void prv_tap(void *widget, GPoint point) {
  Carousel *carousel = widget;
  // A card on the side only comes to the middle, as in the launcher
  if (!carousel->config.full_screen) {
    const int16_t from_middle = point.x - FULL_W / 2;
    if (PBL_ABS(from_middle) > CARD_W / 2 + CARD_GAP / 2) {
      const int16_t index = carousel->selected + ((from_middle > 0) ? 1 : -1);
      if (index >= 0 && index < prv_count(carousel)) {
        prv_go_to(carousel, index);
      }
      return;
    }
  }
  graphics_input_haptic(GraphicsHaptic_TouchTick);
  prv_choose(carousel);
}

static bool prv_slide_can_start(void *widget, [[maybe_unused]] GPoint point) {
  ((Carousel *)widget)->dragging = false;
  return true;
}

static void prv_slide_update(void *widget, int16_t delta_x) {
  Carousel *carousel = widget;
  if (!carousel->dragging) {
    // Also where an animation was
    prv_stop_animation(carousel);
    carousel->dragging = true;
    carousel->drag_from = carousel->scroll;
  }
  const int32_t last = (prv_count(carousel) - 1) * prv_pitch(carousel);
  int32_t scroll = carousel->drag_from - delta_x;
  if (scroll < 0) {
    scroll /= PULL_DAMPING;
  } else if (scroll > last) {
    scroll = last + (scroll - last) / PULL_DAMPING;
  }
  carousel->scroll = scroll;
  const int16_t nearest = prv_nearest(carousel, scroll);
  if (nearest != carousel->selected) {
    graphics_input_haptic(GraphicsHaptic_TouchTick);
    prv_set_selected(carousel, nearest);
  }
  layer_mark_dirty(&carousel->layer);
}

static void prv_slide_end(void *widget, int16_t delta_x, int16_t velocity_x) {
  Carousel *carousel = widget;
  if (!carousel->dragging) {
    return;
  }
  carousel->dragging = false;
  const int32_t scroll = carousel->drag_from - delta_x;
  const int16_t from = prv_nearest(carousel, carousel->drag_from);
  int16_t to = prv_nearest(carousel, scroll - velocity_x * FLING_MS / 1000);
  if (to == from && PBL_ABS(velocity_x) >= FLICK_MIN_PX_S) {
    to += (velocity_x < 0) ? 1 : -1;
  }
  prv_go_to(carousel, PBL_CLAMP(to, 0, PBL_MAX(prv_count(carousel) - 1, 0)));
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
  .slide_can_start = prv_slide_can_start,
  .slide_update = prv_slide_update,
  .slide_end = prv_slide_end,
};
#endif

/////////////////////
// Window

static bool prv_filter([[maybe_unused]] struct AppMenuDataSource *source, AppInstallEntry *entry) {
  return app_install_entry_is_watchface(entry) && !app_install_entry_is_hidden(entry);
}

//! A watchface was installed or removed
static void prv_data_changed(void *context) {
  Carousel *carousel = context;
  prv_stop_animation(carousel);
  const int16_t last = PBL_MAX(prv_count(carousel) - 1, 0);
  prv_set_selected(carousel, PBL_MIN(carousel->selected, last));
  carousel->scroll = carousel->selected * prv_pitch(carousel);
}

static void prv_select_active(Carousel *carousel) {
  int16_t index = 0;
  if (carousel->config.active != INSTALL_ID_INVALID) {
    const uint16_t row = app_menu_data_source_get_index_of_app_with_install_id(
        &carousel->data_source, carousel->config.active);
    index = (row == MENU_INDEX_NOT_FOUND) ? 0 : (int16_t)(row + prv_num_first(carousel));
  }
  carousel->scroll = index * prv_pitch(carousel);
  prv_set_selected(carousel, index);
}

static void prv_load(Window *window) {
  Carousel *carousel = window_get_user_data(window);
  Layer *root = window_get_root_layer(window);
  layer_init(&carousel->layer, &root->bounds);
  layer_set_update_proc(&carousel->layer, prv_update_proc);
  layer_add_child(root, &carousel->layer);
  app_menu_data_source_init(&carousel->data_source,
                            &(AppMenuDataSourceCallbacks){
                              .changed = prv_data_changed,
                              .filter = prv_filter,
                            },
                            carousel);
  app_menu_data_source_enable_icons(&carousel->data_source,
                                    RESOURCE_ID_MENU_LAYER_GENERIC_WATCHFACE_ICON);
  prv_select_active(carousel);
#ifdef CONFIG_TOUCH
  touch_nav_registry_add(window_manager_get_touch_nav_state(), TouchNavWidgetType_Scroll,
                         &carousel->touch_node, &carousel->layer, &s_touch_ops, carousel);
#endif
}

static void prv_unload(Window *window) {
  Carousel *carousel = window_get_user_data(window);
#ifdef CONFIG_TOUCH
  touch_nav_registry_remove(window_manager_get_touch_nav_state(), TouchNavWidgetType_Scroll,
                            &carousel->touch_node);
#endif
  prv_stop_animation(carousel);
  for (size_t i = 0; i < NUM_PICTURES; i++) {
    prv_free_picture(&carousel->pictures[i]);
  }
  app_menu_data_source_deinit(&carousel->data_source);
  layer_deinit(&carousel->layer);
  pbl_i18n_free_all(carousel);
  app_free(carousel);
}

bool watchface_carousel_push(const WatchfaceCarouselConfig *config) {
  const WatchfaceMenuStyle style = shell_prefs_get_watchface_menu_style();
  if (style == WatchfaceMenuStyleList) {
    return false;
  }
  Carousel *carousel = app_zalloc_check(sizeof(*carousel));
  carousel->config = *config;
  carousel->config.full_screen = (style == WatchfaceMenuStyleFullScreen);
  Window *window = &carousel->window;
  window_init(window, WINDOW_NAME("Watchface Previews"));
  window_set_user_data(window, carousel);
  window_set_window_handlers(window, &(WindowHandlers){.load = prv_load, .unload = prv_unload});
  window_set_click_config_provider_with_context(window, prv_click_config, carousel);
  app_window_stack_push(window, true /* animated */);
  return true;
}
