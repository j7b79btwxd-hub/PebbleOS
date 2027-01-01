/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <ctype.h>
#include <stdint.h>
#include <string.h>

#include <pbl/i18n/i18n.h>
#include <pbl/kernel/assert.h>
#include <pbl/util/math.h>
#include <pbl/util/size.h>

#include <pebble/applib/applib_malloc.h>
#include <pebble/applib/graphics/fonts.h>
#include <pebble/applib/graphics/graphics.h>
#include <pebble/applib/voice/dictation_session.h>
#include <pebble/graphics/ui/input.h>
#include <pebble/graphics/ui/window_private.h>
#include <pebble/graphics/ui/window_stack.h>
#include <pebble/process_management/app_manager.h>
#include <pebble/process_state/app_state/app_state.h>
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

//! The layouts to choose from
#define CHOICE_TOP 8
#define CHOICE_H   36
#define CHOICE_W   140

//! The variants of a held key: the key by itself, then rows of the others
#define VARIANTS_PER_ROW 5
#define VARIANTS_TOP     4
#define VARIANT_W        34
#define VARIANT_H        38

//! The last lines of a message, in the header
#define MESSAGE_LINES  2
#define MESSAGE_LINE_H 18
#define MESSAGE_W      PBL_IF_ROUND_ELSE(136, 156)
//! Letters of the line above, e.g. y, reach into the next one
#define MESSAGE_DESCENT 5

//! At least this, as dictation may return more than fits. It is cut to the text's size after.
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
  CapsAuto, //!< capitals at the start of a word, or of a sentence in a message
  CapsSwap, //!< the other case, for one letter
  CapsLock,
  CapsCount,
} CapsState;

typedef struct {
  GRect rect;
  KeyAction action;
  char c;
} Key;

//! What holding a key offers: accents in lower case, or symbols that have no key
static const struct {
  char c;
  const char *variants;
} s_variants[] = {
  {'a', "àâæáäãåāą"}, {'c', "çćč"},  {'e', "éèêëēęė"}, {'i', "îïíìī"}, {'l', "ł"},   {'n', "ñń"},
  {'o', "ôœóöòõøō"},  {'s', "ßśš"},  {'u', "ùûüúū"},   {'y', "ÿý"},    {'z', "žźż"}, {'0', "°"},
  {'1', "½"},         {'2', "²"},    {'3', "³"},       {'.', "…·"},    {',', ";"},   {'!', "¡"},
  {'?', "¿"},         {'\'', "’‘`"}, {'"', "«»“”"},    {'-', "–—•~"},  {'_', "|\\"}, {'+', "=*%÷±"},
  {'&', "§"},         {'@', "©®™"},  {'#', "€$£¥"},    {'/', "\\|"},   {':', ";"},   {'(', "[{<"},
  {')', "]}>"},
};

typedef struct TextEntryData {
  Window window;
  PopupFrame frame;
  Layer layer; //!< the text and the keys, over the whole window
  TapArea tap_area;
  DictationSession *dictation; //!< NULL until the first use
  TextEntryDone done;
  TextEntryClosed closed; //!< may be NULL
  void *context;
  const char *title;
  size_t max_len;
  bool choosing; //!< asks for the layout first
  bool message;  //!< see text_entry_push_message()
  bool replace;  //!< the next character replaces the initial text
  uint8_t page;
  uint8_t caps;         //!< a CapsState
  const char *variants; //!< of the held key while they replace the keys, or NULL
  uint8_t variant;      //!< the selected one, 0 for the key itself
  uint8_t selected;     //!< index of a key: the rows, then the bottom row
  char text[];          //!< max_len, and one more for the cursor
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

//! @return The next letter starts a word, or a sentence in a message
static bool prv_is_start(const TextEntryData *data) {
  size_t len = strlen(data->text);
  if (data->replace || len == 0) {
    return true;
  }
  if (data->text[len - 1] != ' ') {
    return false;
  }
  if (!data->message) {
    return true;
  }
  while (len > 0 && data->text[len - 1] == ' ') {
    len--;
  }
  return len == 0 || strchr(".!?", data->text[len - 1]);
}

static bool prv_is_upper(const TextEntryData *data) {
  const bool start = prv_is_start(data);
  switch (data->caps) {
    case CapsSwap:
      return !start;
    case CapsLock:
      return true;
    default:
      return start;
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

static void prv_draw_title(const TextEntryData *data, GContext *ctx) {
  const GRect box = popup_frame_get_box(&data->frame);
  graphics_context_set_text_color(ctx, popup_frame_get_header_fg_color());
  graphics_draw_text(ctx, data->title, fonts_get_system_font(FONT_KEY_GOTHIC_14),
                     GRect(50, box.origin.y + 5, data->layer.bounds.size.w - 100, 18),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);
}

//! The end of the message, with a cursor. The second line takes the place of the title.
static void prv_draw_message(TextEntryData *data, GContext *ctx) {
  const GRect box = popup_frame_get_box(&data->frame);
  const GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
  const size_t len = strlen(data->text);
  strcpy(&data->text[len], "_");

  GRect rect = GRect((data->layer.bounds.size.w - MESSAGE_W) / 2, 0, MESSAGE_W, INT16_MAX / 2);
  const int16_t text_h =
      graphics_text_layout_get_max_used_size(ctx, data->text, font, rect, GTextOverflowModeWordWrap,
                                             GTextAlignmentCenter, nullptr)
          .h;
  const int16_t bottom = box.origin.y + HEADER_H - 5;
  const GRect lines = GRect(0, bottom - MESSAGE_LINES * MESSAGE_LINE_H + MESSAGE_DESCENT,
                            data->layer.bounds.size.w, HEADER_H);
  rect.origin.y = bottom - text_h;
  rect.size.h = text_h + MESSAGE_LINE_H;

  if (text_h < 2 * MESSAGE_LINE_H) {
    prv_draw_title(data, ctx);
  }
  const GRect saved_clip = ctx->draw_state.clip_box;
  grect_clip(&ctx->draw_state.clip_box, &lines);
  graphics_context_set_text_color(ctx, popup_frame_get_header_fg_color());
  graphics_draw_text(ctx, data->text, font, rect, GTextOverflowModeWordWrap, GTextAlignmentCenter,
                     nullptr);
  ctx->draw_state.clip_box = saved_clip;
  data->text[len] = '\0';
}

static void prv_draw_word(const TextEntryData *data, GContext *ctx) {
  const GRect bounds = data->layer.bounds;
  const GColor highlight = shell_prefs_get_theme_highlight_color();
  const GRect box = popup_frame_get_box(&data->frame);
  prv_draw_title(data, ctx);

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
}

//! Size in bytes of the character at the start of a text
static size_t prv_char_size(const char *text) {
  const uint8_t c = (uint8_t)text[0];
  return c < 0x80 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
}

//! With the key itself
static int prv_num_variants(const TextEntryData *data) {
  int count = 1;
  for (const char *c = data->variants; *c; c += prv_char_size(c)) {
    count++;
  }
  return count;
}

//! The capital of an accented letter. It is as long, and one or 32 before in Unicode.
static void prv_to_upper(char c[5]) {
  if (prv_char_size(c) != 2) {
    return;
  }
  unsigned int code = (((unsigned int)c[0] & 0x1f) << 6) | ((unsigned int)c[1] & 0x3f);
  if (code == 0xff) {
    code = 0x178; // Y with dots
  } else if (code >= 0xe0 && code < 0xff) {
    code -= 0x20;
  } else if (code >= 0x100) {
    code--;
  }
  c[0] = (char)(0xc0 | (code >> 6));
  c[1] = (char)(0x80 | (code & 0x3f));
}

static void prv_get_variant(const TextEntryData *data, int index, char out[5]) {
  if (index == 0) {
    const Key key = prv_get_key(data, data->selected);
    prv_key_label(data, &key, out);
    return;
  }
  const char *c = data->variants;
  while (--index > 0) {
    c += prv_char_size(c);
  }
  const size_t size = prv_char_size(c);
  memcpy(out, c, size);
  out[size] = '\0';
  if (data->page == 0 && prv_is_upper(data)) {
    prv_to_upper(out);
  }
}

static GRect prv_variant_rect(const TextEntryData *data, int index) {
  const GRect content = popup_frame_get_content(&data->frame);
  int row = 0;
  int column = 0;
  int in_row = 1;
  if (index > 0) {
    row = 1 + (index - 1) / VARIANTS_PER_ROW;
    column = (index - 1) % VARIANTS_PER_ROW;
    in_row = PBL_MIN(prv_num_variants(data) - 1 - (row - 1) * VARIANTS_PER_ROW, VARIANTS_PER_ROW);
  }
  const int x = (data->layer.bounds.size.w - in_row * VARIANT_W) / 2 + column * VARIANT_W;
  const int y = content.origin.y + VARIANTS_TOP + row * VARIANT_H;
  return GRect((int16_t)x, (int16_t)y, VARIANT_W, VARIANT_H);
}

static void prv_draw_variants(const TextEntryData *data, GContext *ctx) {
  const GColor highlight = shell_prefs_get_theme_highlight_color();
  for (int i = 0; i < prv_num_variants(data); i++) {
    const GRect rect = prv_variant_rect(data, i);
    const bool selected = (i == data->variant);
    if (selected) {
      graphics_context_set_fill_color(ctx, highlight);
      graphics_fill_round_rect(ctx, &rect, 6, GCornersAll);
    }
    char text[5];
    prv_get_variant(data, i, text);
    graphics_context_set_text_color(
        ctx, selected ? gcolor_legible_over(highlight) : system_theme_get_fg_color());
    graphics_draw_text(ctx, text,
                       fonts_get_system_font(i == 0 ? FONT_KEY_GOTHIC_28_BOLD : FONT_KEY_GOTHIC_24),
                       GRect(rect.origin.x, rect.origin.y + (i == 0 ? 0 : 3), rect.size.w, 32),
                       GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);
  }
}

static GRect prv_choice_rect(const TextEntryData *data, int choice) {
  const GRect content = popup_frame_get_content(&data->frame);
  const int16_t y = content.origin.y + CHOICE_TOP + (int16_t)choice * CHOICE_H;
  return GRect((data->layer.bounds.size.w - CHOICE_W) / 2, y, CHOICE_W, CHOICE_H);
}

static void prv_draw_choices(const TextEntryData *data, GContext *ctx) {
  static const char *const s_names[KeyboardLayoutCount] = {
    [KeyboardLayoutAlphabetical] = pbl_i18n_noop("Alphabetical"),
    [KeyboardLayoutQwerty] = "QWERTY",
    [KeyboardLayoutAzerty] = "AZERTY",
  };
  const GRect box = popup_frame_get_box(&data->frame);
  graphics_context_set_text_color(ctx, popup_frame_get_header_fg_color());
  graphics_draw_text(ctx, pbl_i18n_get("Keyboard layout", data),
                     fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
                     GRect(box.origin.x, box.origin.y + HEADER_H - 32, box.size.w, 22),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);
  const GColor highlight = shell_prefs_get_theme_highlight_color();
  for (int i = 0; i < KeyboardLayoutCount; i++) {
    const GRect rect = prv_choice_rect(data, i);
    const bool selected = (i == data->selected);
    if (selected) {
      graphics_context_set_fill_color(ctx, highlight);
      graphics_fill_round_rect(ctx, &rect, 6, GCornersAll);
    }
    graphics_context_set_text_color(
        ctx, selected ? gcolor_legible_over(highlight) : system_theme_get_fg_color());
    graphics_draw_text(ctx, pbl_i18n_get(s_names[i], data),
                       fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD),
                       GRect(rect.origin.x, rect.origin.y + 1, rect.size.w, 28),
                       GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);
  }
}

static void prv_update_proc(Layer *layer, GContext *ctx) {
  TextEntryData *data = window_get_user_data(layer_get_window(layer));
  if (data->choosing) {
    prv_draw_choices(data, ctx);
    return;
  }
  const GColor fg = system_theme_get_fg_color();
  const GColor highlight = shell_prefs_get_theme_highlight_color();
  if (data->message) {
    prv_draw_message(data, ctx);
  } else {
    prv_draw_word(data, ctx);
  }
  if (data->variants) {
    prv_draw_variants(data, ctx);
    return;
  }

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
  return !data->choosing && !data->variants && !data->replace && data->text[0] != '\0';
}

static void prv_changed(TextEntryData *data) {
  popup_frame_set_back_action(&data->frame,
                              prv_back_deletes(data) ? PopupBackDelete : PopupBackClose);
  layer_mark_dirty(&data->layer);
}

//! Use a dictated text, cut to what fits. It goes after what a message has already.
static void prv_set_dictated(TextEntryData *data, const char *transcription) {
  size_t start = data->message ? strlen(data->text) : 0;
  if (start > 0 && data->text[start - 1] != ' ' && start + 1 < data->max_len) {
    data->text[start++] = ' ';
  }
  const size_t room = data->max_len - start;
  strncpy(&data->text[start], transcription, room - 1);
  data->text[data->max_len - 1] = '\0';
  if (strlen(transcription) >= room && ((uint8_t)transcription[room - 1] & 0xc0) == 0x80) {
    // The cut went through a character
    prv_delete_last(data->text);
  }
  // Dictation ends what it takes for a sentence with a period
  const size_t len = strlen(data->text);
  if (!data->message && len > 0 && data->text[len - 1] == '.') {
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
    data->dictation = dictation_session_create(PBL_MAX(DICTATION_BUFFER_SIZE, data->max_len),
                                               prv_dictation_done, data);
  }
  if (!data->dictation) {
    data->title = pbl_i18n_get("Phone needed", data);
    graphics_input_haptic(GraphicsHaptic_Thud);
    return;
  }
  dictation_session_start(data->dictation);
}

//! Add a character, if it fits
static void prv_type(TextEntryData *data, const char *c) {
  const size_t len = data->replace ? 0 : strlen(data->text);
  if (len + strlen(c) < data->max_len && !(len == 0 && c[0] == ' ')) {
    strcpy(&data->text[len], c);
  }
  data->replace = false;
  if (data->caps == CapsSwap) {
    data->caps = CapsAuto;
  }
}

static void prv_choose(TextEntryData *data) {
  shell_prefs_set_keyboard_layout((KeyboardLayout)data->selected);
  data->choosing = false;
  data->selected = (uint8_t)prv_find_key(data, KeyActionDictate);
  prv_changed(data);
}

//! How many things there are to select
static int prv_num_items(const TextEntryData *data) {
  if (data->variants) {
    return prv_num_variants(data);
  }
  return data->choosing ? KeyboardLayoutCount : prv_num_keys(data);
}

static void prv_press(TextEntryData *data) {
  if (data->choosing) {
    prv_choose(data);
    return;
  }
  if (data->variants) {
    char c[5];
    prv_get_variant(data, data->variant, c);
    data->variants = nullptr;
    prv_type(data, c);
    prv_changed(data);
    return;
  }
  size_t len = strlen(data->text);
  const Key key = prv_get_key(data, data->selected);
  if (key.action == KeyActionOk) {
    while (len > 0 && data->text[len - 1] == ' ') {
      data->text[--len] = '\0';
    }
    if (len > 0 && data->done(data->text, data->context)) {
      window_stack_remove(&data->window, true /* animated */);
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
      data->replace = false;
      if (data->caps == CapsSwap) {
        data->caps = CapsAuto;
      }
    } else {
      prv_type(data, label);
    }
  }
  prv_changed(data);
}

static void prv_move(TextEntryData *data, int step) {
  uint8_t *selected = data->variants ? &data->variant : &data->selected;
  const int count = prv_num_items(data);
  *selected = (uint8_t)((*selected + count + step) % count);
  prv_changed(data);
}

//! Offer the variants of the selected key. A key without any is pressed.
static void prv_hold(TextEntryData *data) {
  if (!data->choosing && !data->variants) {
    const Key key = prv_get_key(data, data->selected);
    for (size_t i = 0; key.action == KeyActionType && i < PBL_ARRAY_SIZE(s_variants); i++) {
      if (s_variants[i].c == key.c) {
        data->variants = s_variants[i].variants;
        data->variant = 0;
        graphics_input_haptic(GraphicsHaptic_TouchTick);
        prv_changed(data);
        return;
      }
    }
  }
  prv_press(data);
}

static void prv_up([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  prv_move(context, -1);
}

static void prv_down([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  prv_move(context, 1);
}

static void prv_select([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  prv_press(context);
}

static void prv_select_hold([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  prv_hold(context);
}

static void prv_back(TextEntryData *data) {
  if (data->variants) {
    data->variants = nullptr;
    prv_changed(data);
    return;
  }
  if (prv_back_deletes(data)) {
    prv_delete_last(data->text);
    prv_changed(data);
  } else {
    window_stack_remove(&data->window, true /* animated */);
  }
}

static void prv_back_click([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  prv_back(context);
}

//! Deleting a long message to leave would take many presses
static void prv_back_hold([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  TextEntryData *data = context;
  window_stack_remove(&data->window, true /* animated */);
}

static void prv_click_config(void *context) {
  const TextEntryData *data = context;
  window_single_repeating_click_subscribe(BUTTON_ID_UP, 80, prv_up);
  window_single_repeating_click_subscribe(BUTTON_ID_DOWN, 80, prv_down);
  window_single_click_subscribe(BUTTON_ID_SELECT, prv_select);
  window_long_click_subscribe(BUTTON_ID_SELECT, 0 /* default delay */, prv_select_hold, nullptr);
  window_single_click_subscribe(BUTTON_ID_BACK, prv_back_click);
  if (data->message) {
    window_long_click_subscribe(BUTTON_ID_BACK, 0 /* default delay */, prv_back_hold, nullptr);
  }
}

static void prv_touch(TextEntryData *data, GPoint point, bool held) {
  if (data->variants) {
    for (int i = 0; i < prv_num_variants(data); i++) {
      const GRect rect = prv_variant_rect(data, i);
      if (grect_contains_point(&rect, &point)) {
        data->variant = (uint8_t)i;
        graphics_input_haptic(GraphicsHaptic_TouchTick);
        prv_press(data);
        return;
      }
    }
    return;
  }
  for (int i = 0; data->choosing && i < KeyboardLayoutCount; i++) {
    const GRect rect = prv_choice_rect(data, i);
    if (grect_contains_point(&rect, &point)) {
      data->selected = (uint8_t)i;
      graphics_input_haptic(GraphicsHaptic_TouchTick);
      prv_choose(data);
      return;
    }
  }
  if (data->choosing) {
    return;
  }
  for (int key = 0; key < prv_num_keys(data); key++) {
    const Key k = prv_get_key(data, key);
    GRect rect = k.rect;
    if (PBL_IF_ROUND_ELSE(k.action == KeyActionOk, false)) {
      // Everything below the other keys
      rect = GRect(0, rect.origin.y, data->layer.bounds.size.w, data->layer.bounds.size.h);
    }
    if (grect_contains_point(&rect, &point)) {
      data->selected = (uint8_t)key;
      if (held) {
        prv_hold(data);
        return;
      }
      graphics_input_haptic(GraphicsHaptic_TouchTick);
      prv_press(data);
      return;
    }
  }
}

static void prv_tap(GPoint point, void *context) {
  prv_touch(context, point, false);
}

static void prv_long_press(GPoint point, void *context) {
  prv_touch(context, point, true);
}

static void prv_swipe(SwipeDirection direction, void *context) {
  TextEntryData *data = context;
  if (direction == SwipeDirection_Right) {
    prv_back(data);
  }
}

//! Tell the double press that Back deletes. It is not for modals, which are out of apps.
static void prv_set_back_deletes(bool deletes) {
  if (pebble_task_get_current() == PebbleTask_App) {
    app_manager_get_task_context()->back_deletes = deletes;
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
  data->tap_area =
      (TapArea){.tap = prv_tap, .long_press = prv_long_press, .swipe = prv_swipe, .context = data};
  tap_area_init(&data->tap_area, &data->layer);
  prv_set_back_deletes(true);
}

static void prv_unload(Window *window) {
  TextEntryData *data = window_get_user_data(window);
  prv_set_back_deletes(false);
  tap_area_deinit(&data->tap_area);
  if (data->dictation) {
    dictation_session_destroy(data->dictation);
  }
  layer_deinit(&data->layer);
  popup_frame_deinit(&data->frame);
  if (data->closed) {
    data->closed(data->context);
  }
  pbl_i18n_free_all(data);
  applib_free(data);
}

/////////////////////
// Displays too small for the keys: dictation only

static void prv_message_update_proc(Layer *layer, GContext *ctx) {
  const TextEntryData *data = window_get_user_data(layer_get_window(layer));
  const GRect content = popup_frame_get_content(&data->frame);
  graphics_context_set_text_color(ctx, system_theme_get_fg_color());
  graphics_draw_text(ctx, pbl_i18n_get("No input available", data),
                     fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD),
                     grect_inset(content, GEdgeInsets(6, 12)), GTextOverflowModeTrailingEllipsis,
                     GTextAlignmentCenter, nullptr);
}

static void prv_message_unload(Window *window) {
  TextEntryData *data = window_get_user_data(window);
  layer_deinit(&data->layer);
  popup_frame_deinit(&data->frame);
  pbl_i18n_free_all(data);
  applib_free(data);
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
  pbl_i18n_free_all(data);
  applib_free(data);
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

static TextEntryData *prv_create(const char *title, size_t max_len, TextEntryDone done,
                                 void *context) {
  TextEntryData *data = applib_zalloc_try(sizeof(*data) + max_len + 1);
  if (data) {
    data->title = title;
    data->max_len = max_len;
    data->done = done;
    data->context = context;
  }
  return data;
}

static void prv_push_keyboard(TextEntryData *data, WindowStack *stack) {
  data->choosing = !shell_prefs_is_keyboard_layout_chosen();
  data->selected = data->choosing ? shell_prefs_get_keyboard_layout()
                                  : (uint8_t)prv_find_key(data, KeyActionDictate);

  Window *window = &data->window;
  window_init(window, WINDOW_NAME("Text Entry"));
  window_set_user_data(window, data);
  window_set_window_handlers(window, &(WindowHandlers){.load = prv_load, .unload = prv_unload});
  window_set_click_config_provider_with_context(window, prv_click_config, data);
  window_stack_push(stack, window, true /* animated */);
}

void text_entry_push(const char *title, const char *initial, size_t max_len, TextEntryDone done,
                     void *context) {
  TextEntryData *data = prv_create(title, max_len, done, context);
  PBL_ASSERTN(data);
  data->title = pbl_i18n_get(title, data);
  strncpy(data->text, initial, data->max_len - 1);
  data->replace = (data->text[0] != '\0');
  if (TEXT_ENTRY_HAS_KEYBOARD) {
    prv_push_keyboard(data, app_state_get_window_stack());
  } else {
    prv_only_dictate(data);
  }
}

TextEntry *text_entry_push_message(WindowStack *stack, const char *title, size_t max_len,
                                   TextEntryDone done, TextEntryClosed closed, void *context) {
  TextEntryData *data = prv_create(title, max_len, done, context);
  if (!data) {
    return nullptr;
  }
  data->message = true;
  data->closed = closed;
  prv_push_keyboard(data, stack);
  return data;
}

void text_entry_close(TextEntry *entry) {
  // A session in progress would outlive the keyboard
  dictation_session_stop(entry->dictation);
  window_stack_remove(&entry->window, true /* animated */);
}
