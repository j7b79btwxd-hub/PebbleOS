/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <stdio.h>
#include <string.h>

#include <pbl/i18n/i18n.h>
#include <pbl/util/math.h>
#include <pbl/util/size.h>

#include <pebble/applib/app.h>
#include <pebble/applib/app_malloc.h>
#include <pebble/applib/app_timer.h>
#include <pebble/applib/graphics/fonts.h>
#include <pebble/applib/graphics/graphics.h>
#include <pebble/applib/touch_service.h>
#include <pebble/applib/ui/vibes.h>
#include <pebble/apps/system/lock_app.h>
#include <pebble/graphics/ui/input.h>
#include <pebble/graphics/ui/window_private.h>
#include <pebble/process_management/app_manager.h>
#include <pebble/process_management/pebble_process_md.h>
#include <pebble/process_state/app_state/app_state.h>
#include <pebble/services/lock.h>
#include <pebble/services/lock_entry.h>
#include <pebble/shell/prefs.h>
#include <pebble/shell/system_theme.h>
#include <pebble/ui/app_window_stack.h>
#include <pebble/ui/popup_frame.h>
#include <pebble/ui/tap_area.h>

#define KEY_COLS   3
#define KEY_ROWS   4
#define KEY_W_MAX  52
#define KEY_GAP    4
#define KEY_CORNER 12

// The header has the title, the digits, and backspace next to them
#define HEADER_H    66
#define DIGIT_W     26
#define DIGIT_H     30
#define DIGIT_GAP   4
#define BACKSPACE_W 32

//! How long an entered digit shows before a dot takes its place
#define REVEAL_MS 500

//! The header blinks in red for a wrong passcode: on, off, on, off, on, off
#define FLASH_MS    160
#define FLASH_STEPS 6

typedef enum {
  LockModeUnlock, //!< Enter the PIN to unlock
  LockModeSetup,  //!< Enter a new PIN twice to set it
} LockMode;

typedef struct {
  Window window;
  PopupFrame frame;
  Layer layer; //!< the header's content and the keys, over the whole window
  TapArea tap_area;
  LockMode mode;
  PinEntry entry;
  char first[LOCK_PIN_LEN]; //!< First PIN in setup mode
  bool have_first;
  char message[40];
  int8_t revealed; //!< the entered digit that shows, or -1
  uint8_t flash_steps_left;
  AppTimer *reveal_timer;
  AppTimer *flash_timer;
} LockAppData;

//! Keypad order, row-major. ' ' is an empty cell.
static const char s_keys[KEY_ROWS][KEY_COLS] = {
  {'1', '2', '3'},
  {'4', '5', '6'},
  {'7', '8', '9'},
  {' ', '0', ' '},
};

static GRect prv_key_rect(const LockAppData *data, int row, int col) {
  const GRect content = popup_frame_get_content(&data->frame);
  const int16_t w = PBL_MIN(content.size.w / KEY_COLS - KEY_GAP, KEY_W_MAX);
  const int16_t h = content.size.h / KEY_ROWS - KEY_GAP - 1;
  const int16_t left =
      content.origin.x + (content.size.w - KEY_COLS * w - (KEY_COLS - 1) * KEY_GAP) / 2;
  return GRect(left + col * (w + KEY_GAP), content.origin.y + KEY_GAP + row * (h + KEY_GAP), w, h);
}

//! @param index A digit, or LOCK_PIN_LEN for backspace
static GRect prv_digit_rect(const LockAppData *data, int index) {
  const GRect box = popup_frame_get_box(&data->frame);
  const int16_t total = LOCK_PIN_LEN * (DIGIT_W + DIGIT_GAP) + BACKSPACE_W;
  return GRect(box.origin.x + (box.size.w - total) / 2 + index * (DIGIT_W + DIGIT_GAP),
               box.origin.y + HEADER_H - DIGIT_H - 5, index < LOCK_PIN_LEN ? DIGIT_W : BACKSPACE_W,
               DIGIT_H);
}

//! @return The header is red now. The steps left go down from an even number, so odd is off.
static bool prv_flash_is_on(const LockAppData *data) {
  return data->flash_steps_left > 0 && data->flash_steps_left % 2 == 0;
}

static void prv_draw_centered(GContext *ctx, const char *text, const char *font_key, int16_t font_h,
                              const GRect *rect) {
  graphics_draw_text(ctx, text, fonts_get_system_font(font_key),
                     GRect(rect->origin.x, rect->origin.y + (rect->size.h - font_h) / 2 - 3,
                           rect->size.w, font_h + 4),
                     GTextOverflowModeFill, GTextAlignmentCenter, nullptr);
}

static void prv_draw_keys(GContext *ctx, const LockAppData *data) {
  for (int row = 0; row < KEY_ROWS; row++) {
    for (int col = 0; col < KEY_COLS; col++) {
      if (s_keys[row][col] == ' ') {
        continue;
      }
      const GRect rect = prv_key_rect(data, row, col);
      graphics_context_set_fill_color(ctx, PBL_IF_COLOR_ELSE(GColorDarkGray, GColorBlack));
      graphics_fill_round_rect(ctx, &rect, KEY_CORNER, GCornersAll);
      graphics_context_set_text_color(ctx, GColorWhite);
      const char label[2] = {s_keys[row][col], '\0'};
      prv_draw_centered(ctx, label, FONT_KEY_GOTHIC_28_BOLD, 28, &rect);
    }
  }
}

static void prv_draw_digits(GContext *ctx, const LockAppData *data) {
  const GColor highlight = shell_prefs_get_theme_highlight_color();
  for (int i = 0; i < LOCK_PIN_LEN; i++) {
    const GRect rect = prv_digit_rect(data, i);
    const bool current = (i == data->entry.count);
    graphics_context_set_fill_color(ctx, current ? highlight : system_theme_get_bg_color());
    graphics_fill_round_rect(ctx, &rect, 6, GCornersAll);
    if (i < data->entry.count && i == data->revealed) {
      graphics_context_set_text_color(ctx, system_theme_get_fg_color());
      const char digit[2] = {data->entry.digits[i], '\0'};
      prv_draw_centered(ctx, digit, FONT_KEY_GOTHIC_28_BOLD, 28, &rect);
    } else if (i < data->entry.count) {
      graphics_context_set_fill_color(ctx, system_theme_get_fg_color());
      graphics_fill_circle(ctx, grect_center_point(&rect), 5);
    } else if (current) {
      // The digit that Up and Down change
      graphics_context_set_text_color(ctx, gcolor_legible_over(highlight));
      const uint8_t cursor = data->entry.cursor;
      const char digit[2] = {cursor == PIN_CURSOR_NONE ? '_' : (char)('0' + cursor), '\0'};
      prv_draw_centered(ctx, digit, FONT_KEY_GOTHIC_28_BOLD, 28, &rect);
    }
  }

  const GRect backspace = prv_digit_rect(data, LOCK_PIN_LEN);
  // The header is dark gray in dark mode
  const bool dark = system_theme_is_dark_mode();
  graphics_context_set_fill_color(
      ctx, dark ? GColorBlack : PBL_IF_COLOR_ELSE(GColorDarkGray, GColorBlack));
  graphics_fill_round_rect(ctx, &backspace, 8, GCornersAll);
  // A left arrow
  const GPoint mid = grect_center_point(&backspace);
  graphics_context_set_fill_color(ctx, GColorWhite);
  graphics_fill_rect(ctx, &GRect(mid.x - 6, mid.y - 1, 14, 3));
  for (int16_t i = 0; i < 7; i++) {
    graphics_fill_rect(ctx, &GRect(mid.x - 9 + i, mid.y - i, 1, 2 * i + 1));
  }
}

static void prv_update_proc(Layer *layer, GContext *ctx) {
  const LockAppData *data = app_state_get_user_data();
  // A message takes the place of the title until the next digit
  const char *title = pbl_i18n_get("Enter passcode", data);
  if (data->message[0] != '\0') {
    title = data->message;
  } else if (data->mode == LockModeSetup) {
    title =
        data->have_first ? pbl_i18n_get("Confirm code", data) : pbl_i18n_get("Set passcode", data);
  }
  const GRect box = popup_frame_get_box(&data->frame);
  graphics_context_set_text_color(
      ctx, prv_flash_is_on(data) ? GColorWhite : popup_frame_get_header_fg_color());
  graphics_draw_text(ctx, title, fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD),
                     GRect(box.origin.x + 40, box.origin.y + 9, box.size.w - 80, 18),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);
  prv_draw_digits(ctx, data);
  prv_draw_keys(ctx, data);
}

static void prv_set_message(LockAppData *data, const char *text) {
  strncpy(data->message, text, sizeof(data->message) - 1);
  data->message[sizeof(data->message) - 1] = '\0';
}

static void prv_cancel_timer(AppTimer **timer) {
  if (*timer) {
    app_timer_cancel(*timer);
    *timer = nullptr;
  }
}

static void prv_flash_update(LockAppData *data) {
  popup_frame_set_header_color(&data->frame,
                               prv_flash_is_on(data) ? PopupColorAlert : PopupColorAccent);
}

static void prv_flash_timer_cb(void *context) {
  LockAppData *data = context;
  data->flash_steps_left--;
  data->flash_timer = (data->flash_steps_left > 0)
                          ? app_timer_register(FLASH_MS, prv_flash_timer_cb, data)
                          : nullptr;
  prv_flash_update(data);
}

//! Say no: two firm buzzes, and the header blinks in red
static void prv_refuse(LockAppData *data) {
  static const uint32_t s_no[] = {180, 90, 320};
  vibes_enqueue_custom_pattern(
      (VibePattern){.durations = s_no, .num_segments = PBL_ARRAY_SIZE(s_no)});
  prv_cancel_timer(&data->flash_timer);
  data->flash_steps_left = FLASH_STEPS;
  data->flash_timer = app_timer_register(FLASH_MS, prv_flash_timer_cb, data);
  prv_flash_update(data);
}

static void prv_reveal_timer_cb(void *context) {
  LockAppData *data = context;
  data->reveal_timer = nullptr;
  data->revealed = -1;
  layer_mark_dirty(&data->layer);
}

//! Show the last digit for a moment if it was just entered, and none otherwise
static void prv_update_revealed(LockAppData *data, bool entered) {
  prv_cancel_timer(&data->reveal_timer);
  data->revealed = -1;
  if (entered && data->entry.count > 0) {
    data->revealed = (int8_t)(data->entry.count - 1);
    data->reveal_timer = app_timer_register(REVEAL_MS, prv_reveal_timer_cb, data);
  }
}

static void prv_finish(LockAppData *data) {
  window_stack_remove(&data->window, false);
}

//! Unlock mode: a submitted PIN either unlocks the watch or shows why not.
static void prv_submit_unlock(LockAppData *data) {
  LockAttemptResult result = lock_service_try_unlock(data->entry.digits);
  pin_entry_reset(&data->entry);
  switch (result) {
    case LockAttemptOk:
    case LockAttemptNoPin:
      prv_finish(data);
      return;
    case LockAttemptWrong:
      prv_set_message(data, pbl_i18n_get("Wrong passcode", data));
      prv_refuse(data);
      return;
    case LockAttemptLockedOut: {
      char text[40];
      snprintf(text, sizeof(text), pbl_i18n_get("Try again in %lus", data),
               (unsigned long)lock_service_retry_after_s());
      prv_set_message(data, text);
      prv_refuse(data);
      return;
    }
  }
}

//! Setup mode: the first PIN is asked again to confirm, then saved.
static void prv_submit_setup(LockAppData *data) {
  if (!data->have_first) {
    memcpy(data->first, data->entry.digits, LOCK_PIN_LEN);
    data->have_first = true;
    pin_entry_reset(&data->entry);
    prv_set_message(data, "");
    return;
  }

  if (memcmp(data->first, data->entry.digits, LOCK_PIN_LEN) == 0 &&
      lock_service_set_pin(data->first) == 0) {
    prv_finish(data);
    return;
  }
  // Not the same PIN, or saving failed: start again.
  data->have_first = false;
  pin_entry_reset(&data->entry);
  prv_set_message(data, pbl_i18n_get("Not the same", data));
  prv_refuse(data);
}

//! Applies one PIN event and submits when the 4th digit is in.
static void prv_apply(LockAppData *data, PinEvent event, char digit) {
  data->message[0] = '\0';
  const uint8_t old_count = data->entry.count;
  PinOutcome outcome = pin_entry_handle(&data->entry, event, digit);

  if (outcome == PinOutcomeCancelled) {
    // Back on an empty entry leaves: to the watchface, and the watch stays locked
    prv_finish(data);
    return;
  } else if (outcome == PinOutcomeSubmitted) {
    if (data->mode == LockModeSetup) {
      prv_submit_setup(data);
    } else {
      prv_submit_unlock(data);
    }
  }
  prv_update_revealed(data, data->entry.count > old_count);
  popup_frame_set_back_action(&data->frame,
                              data->entry.count > 0 ? PopupBackDelete : PopupBackClose);
  layer_mark_dirty(&data->layer);
}

static void prv_up(ClickRecognizerRef recognizer, void *context) {
  prv_apply(app_state_get_user_data(), PinEventUp, 0);
}
static void prv_down(ClickRecognizerRef recognizer, void *context) {
  prv_apply(app_state_get_user_data(), PinEventDown, 0);
}
static void prv_select(ClickRecognizerRef recognizer, void *context) {
  prv_apply(app_state_get_user_data(), PinEventSelect, 0);
}
static void prv_back(ClickRecognizerRef recognizer, void *context) {
  prv_apply(app_state_get_user_data(), PinEventBack, 0);
}

static void prv_click_config(void *context) {
  window_single_click_subscribe(BUTTON_ID_UP, prv_up);
  window_single_click_subscribe(BUTTON_ID_DOWN, prv_down);
  window_single_click_subscribe(BUTTON_ID_SELECT, prv_select);
  window_single_click_subscribe(BUTTON_ID_BACK, prv_back);
}

static void prv_tap(GPoint point, void *context) {
  LockAppData *data = context;
  const GRect backspace = prv_digit_rect(data, LOCK_PIN_LEN);
  if (grect_contains_point(&backspace, &point)) {
    graphics_input_haptic(GraphicsHaptic_TouchTick);
    prv_apply(data, PinEventTapBackspace, 0);
    return;
  }
  for (int row = 0; row < KEY_ROWS; row++) {
    for (int col = 0; col < KEY_COLS; col++) {
      const GRect rect = prv_key_rect(data, row, col);
      if (s_keys[row][col] != ' ' && grect_contains_point(&rect, &point)) {
        graphics_input_haptic(GraphicsHaptic_TouchTick);
        prv_apply(data, PinEventTapDigit, s_keys[row][col]);
        return;
      }
    }
  }
}

static void prv_swipe(SwipeDirection direction, void *context) {
  if (direction == SwipeDirection_Right) {
    prv_apply(context, PinEventBack, 0);
  }
}

static void handle_init(LockMode mode) {
  LockAppData *data = app_malloc_check(sizeof(LockAppData));
  memset(data, 0, sizeof(*data));
  data->mode = mode;
  data->revealed = -1;
  pin_entry_reset(&data->entry);
  app_state_set_user_data(data);

  Window *window = &data->window;
  window_init(window, WINDOW_NAME("Lock"));
  // Back is handled by prv_back, which deletes a digit first.
  window_set_overrides_back_button(window, true);
  window_set_click_config_provider(window, prv_click_config);
  Layer *root = window_get_root_layer(window);
  popup_frame_init(&data->frame, &root->bounds, HEADER_H, nullptr, nullptr);
  layer_add_child(root, &data->frame.back);
  layer_init(&data->layer, &root->bounds);
  layer_set_update_proc(&data->layer, prv_update_proc);
  layer_add_child(root, &data->layer);
  layer_add_child(root, &data->frame.front);
  data->tap_area = (TapArea){.tap = prv_tap, .swipe = prv_swipe, .context = data};
  tap_area_init(&data->tap_area, &data->layer);

  // This app has no install ID, so it does not get touch navigation by itself
  app_touch_navigation_enable(true);
  app_manager_get_task_context()->back_deletes = true;
  app_window_stack_push(window, false);
}

static void handle_deinit(void) {
  LockAppData *data = app_state_get_user_data();
  prv_cancel_timer(&data->reveal_timer);
  prv_cancel_timer(&data->flash_timer);
  tap_area_deinit(&data->tap_area);
  popup_frame_deinit(&data->frame);
  pbl_i18n_free_all(data);
  app_free(data);
}

static void prv_run(LockMode mode) {
  handle_init(mode);
  app_event_loop();
  handle_deinit();
}

static void s_main(void) {
  prv_run(LockModeUnlock);
}

static void s_setup_main(void) {
  prv_run(LockModeSetup);
}

static const PebbleProcessMdSystem s_lock_md = {
  .common =
      {
        .main_func = s_main,
        .visibility = ProcessVisibilityHidden,
        // UUID: 9b2e4f70-1c3d-4a8e-b5f6-7d0c2a9e1b44
        .uuid =
            {0x9b, 0x2e, 0x4f, 0x70, 0x1c, 0x3d, 0x4a, 0x8e, 0xb5, 0xf6, 0x7d, 0x0c, 0x2a, 0x9e,
             0x1b, 0x44},
      },
  .name = "Lock",
  .run_level = ProcessAppRunLevelCritical,
};

static const PebbleProcessMdSystem s_setup_md = {
  .common =
      {
        .main_func = s_setup_main,
        .visibility = ProcessVisibilityHidden,
        // UUID: 2d8a6c14-5e7f-4b93-9a10-c3e8f0b57d26
        .uuid =
            {0x2d, 0x8a, 0x6c, 0x14, 0x5e, 0x7f, 0x4b, 0x93, 0x9a, 0x10, 0xc3, 0xe8, 0xf0, 0xb5,
             0x7d, 0x26},
      },
  .name = "Set Passcode",
};

const PebbleProcessMd *lock_app_get_app_info(void) {
  return &s_lock_md.common;
}

const PebbleProcessMd *lock_app_get_setup_info(void) {
  return &s_setup_md.common;
}
