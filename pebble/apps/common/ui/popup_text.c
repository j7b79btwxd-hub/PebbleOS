/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <string.h>

#include <pebble/applib/applib_malloc.h>
#include <pebble/applib/graphics/fonts.h>
#include <pebble/applib/graphics/graphics.h>
#include <pebble/applib/graphics/text.h>
#include <pebble/graphics/ui/click.h>
#include <pebble/graphics/ui/scroll_layer.h>
#include <pebble/graphics/ui/text_layer.h>
#include <pebble/graphics/ui/window.h>
#include <pebble/process_state/app_state/app_state.h>
#include <pebble/shell/system_theme.h>
#include <pebble/ui/popup_frame.h>
#include <pebble/ui/popup_text.h>

#define TEXT_FONT FONT_KEY_GOTHIC_24_BOLD
#define TEXT_TOP  4
//! Clear of the sides of a round box, except at its very bottom
#define TEXT_W PBL_IF_ROUND_ELSE(176, 160)
//! The last line can be scrolled up to where a round box is wide
#define TEXT_BOTTOM PBL_IF_ROUND_ELSE(40, 10)
#define TEXT_MAX_H  4000

typedef struct {
  Window window;
  PopupFrame frame;
  ScrollLayer scroll;
  TextLayer text_layer;
  char text[];
} PopupText;

static void prv_scroll(ClickRecognizerRef recognizer, void *context) {
  PopupText *popup = context;
  const bool up = click_recognizer_get_button_id(recognizer) == BUTTON_ID_UP;
  scroll_layer_scroll(&popup->scroll, up ? ScrollDirectionUp : ScrollDirectionDown,
                      true /* animated */);
}

static void prv_close([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  PopupText *popup = context;
  window_stack_remove(&popup->window, true /* animated */);
}

static void prv_click_config([[maybe_unused]] void *context) {
  window_single_repeating_click_subscribe(BUTTON_ID_UP, 100, prv_scroll);
  window_single_repeating_click_subscribe(BUTTON_ID_DOWN, 100, prv_scroll);
  window_single_click_subscribe(BUTTON_ID_SELECT, prv_close);
}

static void prv_load(Window *window) {
  PopupText *popup = window_get_user_data(window);
  Layer *root = window_get_root_layer(window);
  layer_add_child(root, &popup->frame.back);

  const GRect content = popup_frame_get_content(&popup->frame);
  scroll_layer_init(&popup->scroll, &content);
  scroll_layer_set_shadow_hidden(&popup->scroll, true);
  layer_add_child(root, scroll_layer_get_layer(&popup->scroll));

  const GFont font = fonts_get_system_font(TEXT_FONT);
  GRect box = GRect((content.size.w - TEXT_W) / 2, TEXT_TOP, TEXT_W, TEXT_MAX_H);
  text_layer_init(&popup->text_layer, &box);
  text_layer_set_font(&popup->text_layer, font);
  text_layer_set_text_alignment(&popup->text_layer, GTextAlignmentCenter);
  text_layer_set_overflow_mode(&popup->text_layer, GTextOverflowModeWordWrap);
  text_layer_set_background_color(&popup->text_layer, GColorClear);
  text_layer_set_text_color(&popup->text_layer, system_theme_get_fg_color());
  text_layer_set_text(&popup->text_layer, popup->text);
  GContext *ctx = graphics_context_get_current_context();
  box.size.h = text_layer_get_content_size(ctx, &popup->text_layer).h + 8;
  text_layer_set_size(&popup->text_layer, box.size);
  scroll_layer_add_child(&popup->scroll, text_layer_get_layer(&popup->text_layer));
  // Short texts don't scroll
  const int16_t text_h = TEXT_TOP + box.size.h;
  const bool fits = text_h <= content.size.h - TEXT_BOTTOM;
  scroll_layer_set_content_size(
      &popup->scroll, GSize(content.size.w, fits ? content.size.h : text_h + TEXT_BOTTOM));

  layer_add_child(root, &popup->frame.front);
  popup_frame_attach_scroll(&popup->frame, &popup->scroll);
}

static void prv_unload(Window *window) {
  PopupText *popup = window_get_user_data(window);
  popup_frame_deinit(&popup->frame);
  text_layer_deinit(&popup->text_layer);
  scroll_layer_deinit(&popup->scroll);
  applib_free(popup);
}

bool popup_text_push(WindowStack *stack, const char *title, const char *text, size_t text_len,
                     const char *more) {
  PopupText *popup = applib_zalloc_try(sizeof(*popup) + text_len + strlen(more) + 1);
  if (!popup) {
    return false;
  }
  memcpy(popup->text, text, text_len);
  strcpy(&popup->text[text_len], more);

  Window *window = &popup->window;
  window_init(window, WINDOW_NAME("Popup Text"));
  window_set_user_data(window, popup);
  window_set_window_handlers(window, &(WindowHandlers){.load = prv_load, .unload = prv_unload});
  window_set_click_config_provider_with_context(window, prv_click_config, popup);
  popup_frame_init(&popup->frame, &window_get_root_layer(window)->bounds, POPUP_FRAME_HEADER_H,
                   title, nullptr);
  popup_frame_set_header_in_front(&popup->frame);
  window_stack_push(stack, window, true /* animated */);
  return true;
}
