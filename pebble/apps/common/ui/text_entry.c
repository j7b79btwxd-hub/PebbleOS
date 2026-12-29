/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <ctype.h>
#include <stdint.h>
#include <string.h>

#include <pbl/util/math.h>

#include <pebble/applib/app_malloc.h>
#include <pebble/applib/graphics/fonts.h>
#include <pebble/applib/graphics/graphics.h>
#include <pebble/applib/voice/dictation_session.h>
#include <pebble/graphics/ui/input.h>
#include <pebble/graphics/ui/window_private.h>
#include <pebble/process_management/app_manager.h>
#include <pebble/shell/prefs.h>
#include <pebble/shell/system_theme.h>
#include <pebble/ui/app_window_stack.h>
#include <pebble/ui/popup_frame.h>
#include <pebble/ui/tap_area.h>
#include <pebble/ui/text_entry.h>

// Rows of keys, then a row with the page switch, dictation and capitals, then OK
#define HEADER_H  60
#define MAX_ROWS  4
#define NUM_PAGES 2

#define KEY_SPACE  ' '
#define KEY_DELETE '\b'
#define KEY_MIC    '\v'
#define KEY_CAPS   '\t'

#define BOTTOM_KEY_H 26
#define OK_KEY_W     56
#define OK_KEY_H     24

//! Smallest display that the keys fit on
#define MIN_DISPLAY_W 200
#define MIN_DISPLAY_H 220

//! Dictation may return more than fits, as it is cut to the text's size after
#define DICTATION_BUFFER_SIZE 128

typedef struct {
  const char *rows[NUM_PAGES][MAX_ROWS]; //!< letters, then digits and symbols
  uint8_t key_w;
  uint8_t key_h;
  uint8_t bottom_key_w;
  bool bottom_space; //!< the space key is in the bottom row
} Layout;

#define SYMBOL_ROWS {"1234567890", ".,!?'\"-_+&", "@#/:()\b"}

static const Layout s_layouts[KeyboardLayoutCount] = {
  [KeyboardLayoutAlphabetical] =
      {
        .rows =
            {{"abcdefg", "hijklmn", "opqrstu", "vwxyz \b"},
             {"0123456", "789.,!?", "'\"-_+&@", "#/:() \b"}},
        .key_w = 28,
        .key_h = 26,
        .bottom_key_w = 50,
      },
  [KeyboardLayoutQwerty] =
      {
        .rows = {{"qwertyuiop", "asdfghjkl", "zxcvbnm\b"}, SYMBOL_ROWS},
        .key_w = 20,
        .key_h = 31,
        .bottom_key_w = 40,
        .bottom_space = true,
      },
  [KeyboardLayoutAzerty] = {
    .rows = {{"azertyuiop", "qsdfghjklm", "wxcvbn\b"}, SYMBOL_ROWS},
    .key_w = 20,
    .key_h = 31,
    .bottom_key_w = 40,
    .bottom_space = true,
  },
};

//! What a key does, or the character it types
typedef enum {
  KeyActionType,
  KeyActionPage,
  KeyActionDictate,
  KeyActionCaps,
  KeyActionOk,
} KeyAction;

typedef enum {
  CapsAuto, //!< capitals at the start of a word
  CapsSwap, //!< the other case, for one letter
  CapsLock,
  CapsCount,
} CapsState;

typedef struct {
  GRect rect;
  KeyAction action;
  char c;
} Key;

typedef struct TextEntryData {
  Window window;
  PopupFrame frame;
  Layer layer; //!< the text and the keys, over the whole window
  TapArea tap_area;
  DictationSession *dictation; //!< NULL until the first use
  TextEntryDone done;
  void *context;
  const char *title;
  char text[TEXT_ENTRY_MAX_LEN];
  size_t max_len;
  bool replace; //!< the next character replaces the initial text
  uint8_t page;
  uint8_t caps;     //!< a CapsState
  uint8_t selected; //!< index of a key: the rows, then the bottom row
} TextEntryData;

static const Layout *prv_layout(void) {
  return &s_layouts[shell_prefs_get_keyboard_layout()];
}

static int prv_num_grid_keys(uint8_t page) {
  int count = 0;
  for (int row = 0; row < MAX_ROWS && prv_layout()->rows[page][row]; row++) {
    count += (int)strlen(prv_layout()->rows[page][row]);
  }
  return count;
}

static int prv_num_keys(const TextEntryData *data) {
  return prv_num_grid_keys(data->page) + (prv_layout()->bottom_space ? 5 : 4);
}

static Key prv_get_key(const TextEntryData *data, int index) {
  const Layout *layout = prv_layout();
  const int16_t width = data->layer.bounds.size.w;
  const GRect content = popup_frame_get_content(&data->frame);
  // The first row is one of the longest
  const int16_t grid_key_w =
      PBL_MIN(layout->key_w, content.size.w / (int16_t)strlen(layout->rows[data->page][0]));
  int16_t y = content.origin.y + 3;
  for (int row = 0; row < MAX_ROWS && layout->rows[data->page][row]; row++) {
    const char *keys = layout->rows[data->page][row];
    const int count = (int)strlen(keys);
    if (index < count) {
      const int16_t left = (width - count * grid_key_w) / 2;
      return (Key){
        .rect = GRect(left + index * grid_key_w, y, grid_key_w, layout->key_h),
        .action = KeyActionType,
        .c = keys[index],
      };
    }
    index -= count;
    y += layout->key_h;
  }

  static const KeyAction s_bottom[] = {KeyActionPage, KeyActionDictate, KeyActionCaps, KeyActionOk};
  static const KeyAction s_bottom_space[] = {
    KeyActionPage, KeyActionDictate, KeyActionType, KeyActionCaps, KeyActionOk
  };
  const KeyAction action = layout->bottom_space ? s_bottom_space[index] : s_bottom[index];
  // A round display has room for OK below the row
  if (PBL_IF_ROUND_ELSE(action == KeyActionOk, false)) {
    return (Key){
      .rect = GRect((width - OK_KEY_W) / 2, y + 1 + BOTTOM_KEY_H, OK_KEY_W, OK_KEY_H),
      .action = action,
    };
  }
  const int count = (layout->bottom_space ? 4 : 3) + PBL_IF_ROUND_ELSE(0, 1);
  const int16_t key_w = PBL_MIN(layout->bottom_key_w, content.size.w / count);
  const int16_t left = (width - count * key_w) / 2;
  return (Key){
    .rect = GRect(left + index * key_w, y + 1, key_w, BOTTOM_KEY_H),
    .action = action,
    .c = KEY_SPACE,
  };
}

static int prv_find_key(const TextEntryData *data, KeyAction action) {
  for (int i = prv_num_grid_keys(data->page); i < prv_num_keys(data); i++) {
    if (prv_get_key(data, i).action == action) {
      return i;
    }
  }
  return 0;
}

static bool prv_is_upper(const TextEntryData *data) {
  const size_t len = strlen(data->text);
  const bool word_start = data->replace || len == 0 || data->text[len - 1] == ' ';
  switch (data->caps) {
    case CapsSwap:
      return !word_start;
    case CapsLock:
      return true;
    default:
      return word_start;
  }
}

static void prv_key_label(const TextEntryData *data, const Key *key, char out[4]) {
  switch (key->action) {
    case KeyActionDictate:
      out[0] = KEY_MIC;
      out[1] = '\0';
      break;
    case KeyActionCaps:
      out[0] = KEY_CAPS;
      out[1] = '\0';
      break;
    case KeyActionOk:
      strcpy(out, "OK");
      break;
    case KeyActionPage:
      strcpy(out, data->page == 0 ? "123" : "abc");
      break;
    case KeyActionType:
      out[0] = prv_is_upper(data) ? (char)toupper((unsigned char)key->c) : key->c;
      out[1] = '\0';
      break;
  }
}

//! An up arrow: an outline for small letters, filled for capitals, underlined when locked
static void prv_draw_caps(const TextEntryData *data, GContext *ctx, GPoint mid) {
  const bool filled = prv_is_upper(data);
  for (int16_t i = 0; i < 8; i++) {
    const int16_t y = mid.y - 8 + i;
    if (filled || i == 0 || i == 7) {
      graphics_fill_rect(ctx, &GRect(mid.x - i, y, 2 * i + 1, 1));
    } else {
      graphics_fill_rect(ctx, &GRect(mid.x - i, y, 2, 1));
      graphics_fill_rect(ctx, &GRect(mid.x + i - 1, y, 2, 1));
    }
  }
  if (filled) {
    graphics_fill_rect(ctx, &GRect(mid.x - 3, mid.y, 7, 6));
  } else {
    graphics_fill_rect(ctx, &GRect(mid.x - 3, mid.y, 1, 6));
    graphics_fill_rect(ctx, &GRect(mid.x + 3, mid.y, 1, 6));
    graphics_fill_rect(ctx, &GRect(mid.x - 3, mid.y + 5, 7, 1));
  }
  if (data->caps == CapsLock) {
    graphics_fill_rect(ctx, &GRect(mid.x - 5, mid.y + 8, 11, 2));
  }
}

//! The space, delete and dictation keys are drawn, as the fonts have no symbols for them
static void prv_draw_symbol(GContext *ctx, char c, GRect key) {
  const GPoint mid = grect_center_point(&key);
  if (c == KEY_SPACE) {
    graphics_fill_rect(ctx, &GRect(mid.x - 7, mid.y + 4, 14, 2));
    graphics_fill_rect(ctx, &GRect(mid.x - 7, mid.y, 2, 4));
    graphics_fill_rect(ctx, &GRect(mid.x + 5, mid.y, 2, 4));
    return;
  }
  if (c == KEY_MIC) {
    graphics_fill_round_rect(ctx, &GRect(mid.x - 3, mid.y - 9, 7, 12), 3, GCornersAll);
    graphics_fill_rect(ctx, &GRect(mid.x - 6, mid.y - 1, 1, 5));
    graphics_fill_rect(ctx, &GRect(mid.x + 6, mid.y - 1, 1, 5));
    graphics_fill_rect(ctx, &GRect(mid.x - 5, mid.y + 4, 11, 2));
    graphics_fill_rect(ctx, &GRect(mid.x, mid.y + 6, 1, 3));
    graphics_fill_rect(ctx, &GRect(mid.x - 3, mid.y + 9, 7, 1));
    return;
  }
  // A left arrow
  graphics_fill_rect(ctx, &GRect(mid.x - 6, mid.y - 1, 14, 2));
  for (int16_t i = 0; i < 6; i++) {
    graphics_fill_rect(ctx, &GRect(mid.x - 8 + i, mid.y - i, 1, 2 * i));
  }
}

static void prv_update_proc(Layer *layer, GContext *ctx) {
  const TextEntryData *data = window_get_user_data(layer_get_window(layer));
  const GRect bounds = layer->bounds;
  const GColor fg = system_theme_get_fg_color();
  const GColor highlight = shell_prefs_get_theme_highlight_color();
  const GRect box = popup_frame_get_box(&data->frame);

  graphics_context_set_text_color(ctx, popup_frame_get_header_fg_color());
  graphics_draw_text(ctx, data->title, fonts_get_system_font(FONT_KEY_GOTHIC_14),
                     GRect(50, box.origin.y + 5, bounds.size.w - 100, 18),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);

  // The text, highlighted while typing would replace it, with a cursor otherwise
  const GFont text_font = fonts_get_system_font(FONT_KEY_GOTHIC_28_BOLD);
  const GRect text_box = GRect(box.origin.x + 30, box.origin.y + 20, box.size.w - 60, 34);
  const GSize text_size = graphics_text_layout_get_max_used_size(
      ctx, data->text, text_font, text_box, GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter,
      nullptr);
  const int16_t text_left = (bounds.size.w - text_size.w) / 2;
  if (data->replace && data->text[0]) {
    graphics_context_set_fill_color(ctx, highlight);
    graphics_fill_rect(ctx, &GRect(text_left - 4, text_box.origin.y + 5, text_size.w + 8, 29));
    graphics_context_set_text_color(ctx, gcolor_legible_over(highlight));
  } else {
    graphics_context_set_fill_color(ctx, popup_frame_get_header_fg_color());
    graphics_fill_rect(ctx, &GRect(text_left + text_size.w + 2, text_box.origin.y + 8, 2, 23));
  }
  graphics_draw_text(ctx, data->text, text_font, text_box, GTextOverflowModeTrailingEllipsis,
                     GTextAlignmentCenter, nullptr);

  const GFont key_font = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
  const int num_keys = prv_num_keys(data);
  for (int i = 0; i < num_keys; i++) {
    const Key key = prv_get_key(data, i);
    const GRect rect = key.rect;
    const bool selected = (i == data->selected);
    const GColor color = selected ? gcolor_legible_over(highlight) : fg;
    if (selected) {
      graphics_context_set_fill_color(ctx, highlight);
      graphics_fill_rect(ctx, &rect);
    }
    char label[4];
    prv_key_label(data, &key, label);
    if (key.action == KeyActionCaps) {
      // Digits and symbols have no capitals
      graphics_context_set_fill_color(ctx, data->page == 0 ? color : GColorLightGray);
      prv_draw_caps(data, ctx, grect_center_point(&rect));
      continue;
    }
    if (label[0] == KEY_SPACE || label[0] == KEY_DELETE || label[0] == KEY_MIC) {
      graphics_context_set_fill_color(ctx, color);
      prv_draw_symbol(ctx, label[0], rect);
      continue;
    }
    graphics_context_set_text_color(ctx, color);
    graphics_draw_text(
        ctx, label, key_font,
        GRect(rect.origin.x, rect.origin.y + (rect.size.h - 24) / 2, rect.size.w, 22),
        GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);
  }
}

//! Remove the last character, which is more than one byte for e.g. an accented letter
static void prv_delete_last(char *text) {
  size_t len = strlen(text);
  while (len > 0 && ((uint8_t)text[len - 1] & 0xc0) == 0x80) {
    len--;
  }
  text[len > 0 ? len - 1 : 0] = '\0';
}

//! Back deletes what was typed, then closes. It does not touch the initial text.
static bool prv_back_deletes(const TextEntryData *data) {
  return !data->replace && data->text[0] != '\0';
}

static void prv_changed(TextEntryData *data) {
  popup_frame_set_back_action(&data->frame,
                              prv_back_deletes(data) ? PopupBackDelete : PopupBackClose);
  layer_mark_dirty(&data->layer);
}

//! Use a dictated text, cut to what fits
static void prv_set_dictated(TextEntryData *data, const char *transcription) {
  strncpy(data->text, transcription, data->max_len - 1);
  data->text[data->max_len - 1] = '\0';
  if (strlen(transcription) >= data->max_len &&
      ((uint8_t)transcription[data->max_len - 1] & 0xc0) == 0x80) {
    // The cut went through a character
    prv_delete_last(data->text);
  }
  // Dictation ends what it takes for a sentence with a period
  const size_t len = strlen(data->text);
  if (len > 0 && data->text[len - 1] == '.') {
    data->text[len - 1] = '\0';
  }
  data->replace = false;
}

static void prv_dictation_done([[maybe_unused]] DictationSession *session,
                               DictationSessionStatus status, char *transcription, void *context) {
  TextEntryData *data = context;
  if (status != DictationSessionStatusSuccess || !transcription) {
    return;
  }
  prv_set_dictated(data, transcription);
  // The next press accepts it
  data->selected = (uint8_t)prv_find_key(data, KeyActionOk);
  prv_changed(data);
}

static void prv_dictate(TextEntryData *data) {
  if (!data->dictation) {
    data->dictation = dictation_session_create(DICTATION_BUFFER_SIZE, prv_dictation_done, data);
  }
  if (!data->dictation) {
    data->title = "Phone needed";
    graphics_input_haptic(GraphicsHaptic_Thud);
    return;
  }
  dictation_session_start(data->dictation);
}

static void prv_press(TextEntryData *data) {
  size_t len = strlen(data->text);
  const Key key = prv_get_key(data, data->selected);
  if (key.action == KeyActionOk) {
    while (len > 0 && data->text[len - 1] == ' ') {
      data->text[--len] = '\0';
    }
    if (len > 0 && data->done(data->text, data->context)) {
      app_window_stack_remove(&data->window, true /* animated */);
      return;
    }
    graphics_input_haptic(GraphicsHaptic_Thud);
  } else if (key.action == KeyActionPage) {
    data->page = 1 - data->page;
    data->selected = (uint8_t)prv_find_key(data, KeyActionPage);
  } else if (key.action == KeyActionCaps) {
    if (data->page == 0) {
      data->caps = (uint8_t)((data->caps + 1) % CapsCount);
    }
  } else if (key.action == KeyActionDictate) {
    prv_dictate(data);
  } else {
    char label[4];
    prv_key_label(data, &key, label);
    if (label[0] == KEY_DELETE) {
      prv_delete_last(data->text);
    } else {
      if (data->replace) {
        len = 0;
      }
      if (len + 1 < data->max_len && !(len == 0 && label[0] == ' ')) {
        data->text[len] = label[0];
        data->text[len + 1] = '\0';
      }
    }
    data->replace = false;
    if (data->caps == CapsSwap) {
      data->caps = CapsAuto;
    }
  }
  prv_changed(data);
}

static void prv_up([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  TextEntryData *data = context;
  data->selected = (uint8_t)((data->selected + prv_num_keys(data) - 1) % prv_num_keys(data));
  prv_changed(data);
}

static void prv_down([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  TextEntryData *data = context;
  data->selected = (uint8_t)((data->selected + 1) % prv_num_keys(data));
  prv_changed(data);
}

static void prv_select([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  prv_press(context);
}

static void prv_back(TextEntryData *data) {
  if (prv_back_deletes(data)) {
    prv_delete_last(data->text);
    prv_changed(data);
  } else {
    app_window_stack_remove(&data->window, true /* animated */);
  }
}

static void prv_back_click([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  prv_back(context);
}

static void prv_click_config([[maybe_unused]] void *context) {
  window_single_repeating_click_subscribe(BUTTON_ID_UP, 80, prv_up);
  window_single_repeating_click_subscribe(BUTTON_ID_DOWN, 80, prv_down);
  window_single_click_subscribe(BUTTON_ID_SELECT, prv_select);
  window_single_click_subscribe(BUTTON_ID_BACK, prv_back_click);
}

static void prv_tap(GPoint point, void *context) {
  TextEntryData *data = context;
  for (int key = 0; key < prv_num_keys(data); key++) {
    const Key k = prv_get_key(data, key);
    GRect rect = k.rect;
    if (PBL_IF_ROUND_ELSE(k.action == KeyActionOk, false)) {
      // Everything below the other keys
      rect = GRect(0, rect.origin.y, data->layer.bounds.size.w, data->layer.bounds.size.h);
    }
    if (grect_contains_point(&rect, &point)) {
      data->selected = (uint8_t)key;
      graphics_input_haptic(GraphicsHaptic_TouchTick);
      prv_press(data);
      return;
    }
  }
}

static void prv_swipe(SwipeDirection direction, void *context) {
  TextEntryData *data = context;
  if (direction == SwipeDirection_Right) {
    prv_back(data);
  }
}

static void prv_load(Window *window) {
  TextEntryData *data = window_get_user_data(window);
  Layer *root = window_get_root_layer(window);
  popup_frame_init(&data->frame, &root->bounds, HEADER_H, nullptr, nullptr);
  layer_add_child(root, &data->frame.back);
  layer_init(&data->layer, &root->bounds);
  layer_set_update_proc(&data->layer, prv_update_proc);
  layer_add_child(root, &data->layer);
  layer_add_child(root, &data->frame.front);
  data->tap_area = (TapArea){.tap = prv_tap, .swipe = prv_swipe, .context = data};
  tap_area_init(&data->tap_area, &data->layer);
  app_manager_get_task_context()->back_deletes = true;
}

static void prv_unload(Window *window) {
  TextEntryData *data = window_get_user_data(window);
  app_manager_get_task_context()->back_deletes = false;
  tap_area_deinit(&data->tap_area);
  if (data->dictation) {
    dictation_session_destroy(data->dictation);
  }
  layer_deinit(&data->layer);
  popup_frame_deinit(&data->frame);
  app_free(data);
}

/////////////////////
// Displays too small for the keys: dictation only

static void prv_message_update_proc(Layer *layer, GContext *ctx) {
  const TextEntryData *data = window_get_user_data(layer_get_window(layer));
  const GRect content = popup_frame_get_content(&data->frame);
  graphics_context_set_text_color(ctx, system_theme_get_fg_color());
  graphics_draw_text(ctx, "No input available", fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD),
                     grect_inset(content, GEdgeInsets(6, 12)), GTextOverflowModeTrailingEllipsis,
                     GTextAlignmentCenter, nullptr);
}

static void prv_message_unload(Window *window) {
  TextEntryData *data = window_get_user_data(window);
  layer_deinit(&data->layer);
  popup_frame_deinit(&data->frame);
  app_free(data);
}

static void prv_push_no_input(TextEntryData *data) {
  Window *window = &data->window;
  window_init(window, WINDOW_NAME("No Input"));
  window_set_user_data(window, data);
  window_set_window_handlers(window, &(WindowHandlers){.unload = prv_message_unload});
  Layer *root = window_get_root_layer(window);
  popup_frame_init(&data->frame, &root->bounds, HEADER_H, data->title, nullptr);
  layer_add_child(root, &data->frame.back);
  layer_init(&data->layer, &root->bounds);
  layer_set_update_proc(&data->layer, prv_message_update_proc);
  layer_add_child(root, &data->layer);
  layer_add_child(root, &data->frame.front);
  app_window_stack_push(window, true /* animated */);
}

static void prv_only_dictation_done(DictationSession *session, DictationSessionStatus status,
                                    char *transcription, void *context) {
  TextEntryData *data = context;
  // Destroyed once this returns
  dictation_session_destroy(session);
  switch (status) {
    case DictationSessionStatusSuccess:
      if (transcription) {
        prv_set_dictated(data, transcription);
        if (!data->text[0] || !data->done(data->text, data->context)) {
          graphics_input_haptic(GraphicsHaptic_Thud);
        }
      }
      break;
    case DictationSessionStatusFailureTranscriptionRejected:
    case DictationSessionStatusFailureTranscriptionRejectedWithError:
    case DictationSessionStatusFailureNoSpeechDetected:
      // The user stopped
      break;
    default:
      prv_push_no_input(data);
      return;
  }
  app_free(data);
}

static void prv_only_dictate(TextEntryData *data) {
  DictationSession *session =
      dictation_session_create(DICTATION_BUFFER_SIZE, prv_only_dictation_done, data);
  if (session) {
    // The popup tells about them
    dictation_session_enable_error_dialogs(session, false);
    if (dictation_session_start(session) == DictationSessionStatusSuccess) {
      return;
    }
    dictation_session_destroy(session);
  }
  prv_push_no_input(data);
}

void text_entry_push(const char *title, const char *initial, size_t max_len, TextEntryDone done,
                     void *context) {
  TextEntryData *data = app_zalloc_check(sizeof(*data));
  data->title = title;
  data->done = done;
  data->context = context;
  data->max_len = PBL_MIN(max_len, sizeof(data->text));
  strncpy(data->text, initial, data->max_len - 1);
  data->replace = (data->text[0] != '\0');
  if (PBL_DISPLAY_WIDTH < MIN_DISPLAY_W || PBL_DISPLAY_HEIGHT < MIN_DISPLAY_H) {
    prv_only_dictate(data);
    return;
  }
  data->selected = (uint8_t)prv_find_key(data, KeyActionDictate);

  Window *window = &data->window;
  window_init(window, WINDOW_NAME("Text Entry"));
  window_set_user_data(window, data);
  window_set_window_handlers(window, &(WindowHandlers){.load = prv_load, .unload = prv_unload});
  window_set_click_config_provider_with_context(window, prv_click_config, data);
  app_window_stack_push(window, true /* animated */);
}
