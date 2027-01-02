/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <stdio.h>
#include <string.h>

#include <pbl/i18n/i18n.h>
#include <pbl/kernel/malloc.h>
#include <pbl/util/units.h>

#include <pebble/applib/graphics/fonts.h>
#include <pebble/graphics/ui/text_layer.h>
#include <pebble/graphics/ui/window.h>
#include <pebble/popups/update_reminder_ui.h>
#include <pebble/ui/modals/modal_manager.h>
#include <pebble/ui/qr_code.h>

#define POST_URL "https://www.reddit.com/r/pebble/s/LMwyjkfMck"

#define TEXT_FONT FONT_KEY_GOTHIC_18_BOLD
#define LINE_H    18
#define MARGIN    PBL_IF_ROUND_ELSE(0, 6)
//! From the edge of a round display to the text
#define INSET   8
#define QR_SIZE (PBL_DISPLAY_WIDTH * PBL_IF_ROUND_ELSE(46, 60) / 100)

typedef struct {
  Window window;
  char text[128];
  TextLayer text_layer;
  TextLayer details;
  QRCode qr_code;
} UpdateReminder;

// Only used on KernelMain
static UpdateReminder *s_popup;

static void prv_unload([[maybe_unused]] Window *window) {
  text_layer_deinit(&s_popup->text_layer);
  text_layer_deinit(&s_popup->details);
  layer_deinit(&s_popup->qr_code.layer);
  pbl_i18n_free_all(s_popup);
  pbl_free(s_popup);
  s_popup = nullptr;
}

static void prv_add_text(TextLayer *layer, const char *text, int16_t y, int16_t h) {
  Layer *root = window_get_root_layer(&s_popup->window);
  text_layer_init(layer, &GRect(MARGIN, y, root->bounds.size.w - 2 * MARGIN, h));
  text_layer_set_font(layer, fonts_get_system_font(TEXT_FONT));
  text_layer_set_text_alignment(layer, GTextAlignmentCenter);
  text_layer_set_text(layer, text);
  layer_add_child(root, &layer->layer);
#if PBL_ROUND
  text_layer_enable_screen_text_flow_and_paging(layer, INSET);
#endif
}

static void prv_format_text(int days) {
  const bool in_weeks = days > 2 * PBL_DAY_PER_WEEK;
  const char *format;
  if (in_weeks) {
    /// Above a QR code. The number is 2 or more.
    format = pbl_i18n_get("This firmware was installed %d weeks ago and might have been updated",
                          s_popup);
  } else {
    /// Above a QR code. The number is 7 or more.
    format = pbl_i18n_get("This firmware was installed %d days ago and might have been updated",
                          s_popup);
  }
  snprintf(s_popup->text, sizeof(s_popup->text), format, in_weeks ? days / PBL_DAY_PER_WEEK : days);
}

void update_reminder_ui_show(int days) {
  if (s_popup) {
    return;
  }
  s_popup = pbl_zalloc(sizeof(*s_popup));
  if (!s_popup) {
    return;
  }
  Window *window = &s_popup->window;
  window_init(window, WINDOW_NAME("Update Reminder"));
  // Cameras read black on white best
  window_set_background_color(window, GColorWhite);
  window_set_window_handlers(window, &(WindowHandlers){.unload = prv_unload});
  Layer *root = window_get_root_layer(window);
  const GSize size = root->bounds.size;

  // Up to four lines above the code and one below, centered together
  const int16_t text_h = 4 * LINE_H + 4;
  const int16_t text_y = (size.h - text_h - QR_SIZE - LINE_H) / 2 - 4;
  const int16_t qr_y = text_y + text_h + 4;
  prv_format_text(days);
  prv_add_text(&s_popup->text_layer, s_popup->text, text_y, text_h);
  qr_code_init(&s_popup->qr_code, &GRect((size.w - QR_SIZE) / 2, qr_y, QR_SIZE, QR_SIZE));
  // Larger squares than with more correction
  qr_code_set_ecc(&s_popup->qr_code, QRCodeECCLow);
  qr_code_set_data(&s_popup->qr_code, POST_URL, strlen(POST_URL));
  layer_add_child(root, &s_popup->qr_code.layer);
  /// Under a QR code that opens a post about the firmware
  prv_add_text(&s_popup->details, pbl_i18n_get("Details on Reddit", s_popup), qr_y + QR_SIZE,
               LINE_H + 4);
  modal_window_push(window, ModalPriorityGeneric, true /* animated */);
}
