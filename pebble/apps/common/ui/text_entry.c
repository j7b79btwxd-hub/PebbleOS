/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <pbl/i18n/i18n.h>
#include <pbl/kernel/assert.h>
#include <pbl/kernel/kernel.h>
#include <pbl/util/math.h>
#include <pbl/util/size.h>

#include <pebble/applib/app_timer.h>
#include <pebble/applib/applib_malloc.h>
#include <pebble/applib/graphics/fonts.h>
#include <pebble/applib/graphics/graphics.h>
#include <pebble/applib/voice/dictation_session.h>
#include <pebble/graphics/ui/input.h>
#include <pebble/graphics/ui/window_private.h>
#include <pebble/graphics/ui/window_stack.h>
#include <pebble/process_management/app_manager.h>
#include <pebble/process_state/app_state/app_state.h>
#include <pebble/services/vibe_pattern.h>
#include <pebble/services/words.h>
#include <pebble/shell/prefs.h>
#include <pebble/shell/system_theme.h>
#include <pebble/syscalls.h>
#include <pebble/ui/app_window_stack.h>
#include <pebble/ui/popup_frame.h>
#include <pebble/ui/popup_menu.h>
#include <pebble/ui/popup_text.h>
#include <pebble/ui/tap_area.h>
#include <pebble/ui/text_entry.h>
#include <pebble/ui/title_box.h>

// Rows of keys, then the same last row for all layouts. OK is below it on a round display.
#define HEADER_H    PBL_IF_ROUND_ELSE(64, 55)
#define KEYS_W      PBL_IF_ROUND_ELSE(204, 184)
#define KEYS_TOP    PBL_IF_ROUND_ELSE(74, 62)
#define KEYS_BOTTOM PBL_IF_ROUND_ELSE(193, 184)
#define KEY_MAX_W   PBL_IF_ROUND_ELSE(68, 61)
//! Ten keys in a row, which are close to the edges
#define KEY_MAX_W_TEN PBL_IF_ROUND_ELSE(20, 18)
#define MAX_ROWS      4

#define BOTTOM_KEY_W PBL_IF_ROUND_ELSE(33, 31)
#define BOTTOM_KEY_H PBL_IF_ROUND_ELSE(30, 36)
#define OK_KEY_W     70
#define OK_KEY_H     24
//! Touching OK on a round display, which ends the text. Space is next to it, so only OK itself.
#define OK_TOUCH_W   44
#define OK_TOUCH_TOP 228

//! Shift and Delete are as narrow as the letters, but touching next to them is fine too
#define SIDE_KEY_TOUCH 10

//! Header of the window without keys
#define NO_INPUT_HEADER_H 60

#define KEY_SPACE    ' '
#define KEY_DELETE   '\b'
#define KEY_MIC      '\v'
#define KEY_CAPS     '\t'
#define KEY_NEXT     '\f'
#define KEY_GLOBE    '\a'
#define KEY_ELLIPSIS '\x01'

#define ELLIPSIS "…"

//! Without words, a T9 key pressed again this soon gives its next letter
//! The box over the line below the text is a bit lower, to fit between the word and the keys
#define INFO_BELOW_LINE 5
#define MULTI_TAP_MS    1000
#define NO_PAUSE_MS     70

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
#define MESSAGE_LINE_H 18
#define MESSAGE_W      PBL_IF_ROUND_ELSE(168, 150)
#define MESSAGE_MAX_W  PBL_IF_ROUND_ELSE(188, 156)
//! Of the line before the last, which is closer to the round edge
#define MESSAGE_TOP_W PBL_IF_ROUND_ELSE(136, MESSAGE_MAX_W)

//! The number of words that match, next to the word
#define BUBBLE_H   15
#define BUBBLE_PAD 4
#define BUBBLE_GAP 4

//! At least this, as dictation may return more than fits. It is cut to the text's size after.
#define DICTATION_BUFFER_SIZE 128

//! A finger that moves further from where it landed draws a word, instead of pressing a key
#define TRACE_MIN_PX 14
//! Points of a drawn word. When they are all used, every other one is dropped.
#define TRACE_MAX_POINTS 128
#define TRACE_SPACING_PX 3
//! Drawing takes longer than the time between two points
#define TRACE_REDRAW_MS 60
//! Guesses of the word while it is drawn. Each waits for several times what the last one took.
#define GUESS_MIN_MS 150
#define GUESS_WAIT   4
//! The end of the line that follows the finger
#define TRACE_DRAWN_POINTS 24
#define TOUCH_NONE         GPoint(-1, -1)

static const char *const s_letter_rows[KeyboardLayoutCount][MAX_ROWS] = {
  [KeyboardLayoutAlphabetical] = {"abcdefg", "hijklmn", "opqrstu", "\tvwxyz\b"},
  [KeyboardLayoutQwerty] = {"qwertyuiop", "asdfghjkl", "\tzxcvbnm\b"},
  [KeyboardLayoutAzerty] = {"azertyuiop", "qsdfghjklm", "\twxcvbn\b"},
  [KeyboardLayoutT9] = {"\b23", "456", "789"},
};

static const char *const s_symbol_rows[MAX_ROWS] = {"123.,?", "456!'-", "789:/\"", "(0)@\x01\b"};

//! Letters of the T9 keys, from 2
static const char *const s_t9_letters[] = {
  "abc", "def", "ghi", "jkl", "mno", "pqrs", "tuv", "wxyz",
};

static const char *const s_layout_names[KeyboardLayoutCount] = {
  [KeyboardLayoutAlphabetical] = pbl_i18n_noop("Alphabetical"),
  [KeyboardLayoutQwerty] = "QWERTY",
  [KeyboardLayoutAzerty] = "AZERTY",
  [KeyboardLayoutT9] = "Grid 9",
};

//! What a key does, or the character it types
typedef enum {
  KeyActionType,
  KeyActionGlobe,
  KeyActionPage,
  KeyActionSpace,
  KeyActionDictate,
  KeyActionNext, //!< the next of the words that match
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
  bool framed;
} Key;

//! What holding a key offers: accents in lower case, or symbols that have no key
static const struct {
  char c;
  const char *variants;
} s_variants[] = {
  {'a', "àâæáäãåāą"}, {'c', "çćč"},       {'e', "éèêëēęė"}, {'i', "îïíìī"}, {'l', "ł"},
  {'n', "ñń"},        {'o', "ôœóöòõøō"},  {'s', "ßśš"},     {'u', "ùûüúū"}, {'y', "ÿý"},
  {'z', "žźż"},       {'0', "°"},         {'1', "½"},       {'2', "²"},     {'3', "³"},
  {'.', "·"},         {',', ";"},         {'!', "¡"},       {'?', "¿"},     {'\'', "’‘`"},
  {'"', "«»“”"},      {'-', "+_–—=*%•~"}, {':', ";"},       {'/', "\\|÷±"}, {'@', "&#€$£¥§©®™"},
  {'(', "[{<"},       {')', "]}>"},
};

//! A letter of the text that a finger typed
typedef struct {
  uint16_t at;
  char c;
  WordPoint point;
} TypedTouch;

//! What Delete does to the last word that was completed
typedef enum {
  UndoNone,
  UndoReady, //!< bring back what was typed, in place of the word
  UndoDone,  //!< it is there as typed, and goes on once what follows it is deleted
} UndoState;

//! Of the word that a finger draws
typedef enum DrawState {
  DrawNone,
  DrawReady,  //!< the text is ready for the word
  DrawFailed, //!< there is no room for it
} DrawState;

typedef struct TextEntryData {
  Window window;
  PopupFrame frame;
  Layer layer;   //!< the text and the keys, over the whole window
  TitleBox info; //!< over the keys
  TapArea tap_area;
  DictationSession *dictation; //!< NULL until the first use
  TextEntryDone done;
  TextEntryClosed closed; //!< may be NULL
  void *context;
  const char *title;
  size_t max_len;
  bool choosing;   //!< asks for the layout first
  bool message;    //!< see text_entry_push_message()
  bool replace;    //!< the next character replaces the initial text
  bool has_words;  //!< a word file is installed, which T9 needs
  bool is_cut;     //!< the text does not fit in the header
  GRect word_rect; //!< the word being typed as it is drawn, or empty
  bool unloaded;   //!< only the popup still needs this
  Window *popup;   //!< the menu over the keyboard, or NULL

  // The word being typed. On T9 it is not in the text yet.
  WordMatches *matches;   //!< NULL without word files
  char keys[WORDS_SIZE];  //!< T9 digits, or ""
  char label[WORDS_SIZE]; //!< of the popup, in the right case
  uint8_t shown;          //!< index of the match that completes the word
  int8_t typed_at;        //!< index of what was typed in the list of words, or -1
  uint16_t word_at;       //!< where the word starts in the text, with letters
  bool keep_word;         //!< leave the word as it was typed
  bool drawn;             //!< a finger drew the word, which is not in the text yet
  CapsState drawn_caps;   //!< small letters, a capital first, or only capitals

  // For corrections and drawn words
  WordPacks *packs;               //!< NULL until the first use
  bool packs_loaded;              //!< or there was no memory for them
  GPoint touch;                   //!< of the key being pressed, or TOUCH_NONE
  TypedTouch touches[WORDS_SIZE]; //!< the last ones, by position in the text
  bool tracing;                   //!< the finger went far enough to draw a word
  uint8_t num_points;
  uint64_t trace_drawn_ms;
  DrawState draw_state;
  bool path_changed;                //!< since the last guess
  uint32_t guess_ms;                //!< what the last guess took
  AppTimer *guess_timer;            //!< until the next guess, or NULL
  WordPoint path[TRACE_MAX_POINTS]; //!< of the finger

  // The last word that was completed
  uint8_t undo; //!< an UndoState
  uint8_t undo_shown;
  uint16_t undo_at;            //!< where it starts in the text
  uint16_t undo_len;           //!< of the word that took the place of what was typed
  char undo_typed[WORDS_SIZE]; //!< what was typed
  char undo_keys[WORDS_SIZE];  //!< and its T9 digits
  bool auto_space;             //!< the text ends with a space that the user did not type
  bool period;                 //!< the text ends with a period that the next key replaces
  bool period_after_space;     //!< it took the place of a space
  char tap_key;                //!< the last T9 key pressed without words
  bool tap_upper;
  uint64_t tap_ms;

  uint8_t page;
  uint8_t caps;         //!< a CapsState
  const char *variants; //!< of the held key while they replace the keys, or NULL
  char t9_variants[64];
  uint8_t variant;  //!< the selected one, 0 for the key itself
  uint8_t selected; //!< index of a key: the rows, then the bottom row
  char text[];      //!< max_len, and one more for the cursor
} TextEntryData;

static bool prv_is_t9(void) {
  return shell_prefs_get_keyboard_layout() == KeyboardLayoutT9;
}

//! @return The words to suggest, or NULL if there are none or the user does not want them
static WordMatches *prv_words(const TextEntryData *data) {
  const bool corrects = !prv_is_t9() && shell_prefs_get_keyboard_corrects();
  return (shell_prefs_get_keyboard_words() || corrects || data->drawn) ? data->matches : nullptr;
}

static const char *const *prv_rows(uint8_t page) {
  return page == 0 ? s_letter_rows[shell_prefs_get_keyboard_layout()] : s_symbol_rows;
}

static int prv_num_grid_keys(uint8_t page) {
  const char *const *rows = prv_rows(page);
  int count = 0;
  for (int row = 0; row < MAX_ROWS && rows[row]; row++) {
    count += (int)strlen(rows[row]);
  }
  return count;
}

static int prv_num_keys(const TextEntryData *data) {
  return prv_num_grid_keys(data->page) + KeyActionOk - KeyActionGlobe + 1;
}

static Key prv_get_key(const TextEntryData *data, int index) {
  const int16_t width = data->layer.bounds.size.w;
  const char *const *rows = prv_rows(data->page);
  int16_t num_rows = 0;
  while (num_rows < MAX_ROWS && rows[num_rows]) {
    num_rows++;
  }
  // The first row is one of the longest
  const int16_t columns = (int16_t)strlen(rows[0]);
  const int16_t key_w = PBL_MIN(KEYS_W / columns, columns == 10 ? KEY_MAX_W_TEN : KEY_MAX_W);
  const int16_t key_h = (KEYS_BOTTOM - KEYS_TOP) / num_rows;
  for (int16_t row = 0; row < num_rows; row++) {
    const int count = (int)strlen(rows[row]);
    if (index < count) {
      const char c = rows[row][index];
      return (Key){
        .rect = GRect((int16_t)((width - count * key_w) / 2 + index * key_w),
                      KEYS_TOP + row * key_h, key_w, key_h),
        .action = KeyActionType,
        .c = c,
        .framed = c != KEY_DELETE && c != KEY_CAPS && (data->page == 1 || prv_is_t9()),
      };
    }
    index -= count;
  }

  const KeyAction action = (KeyAction)(KeyActionGlobe + index);
  if (PBL_IF_ROUND_ELSE(action == KeyActionOk, false)) {
    return (Key){
      .rect = GRect((width - OK_KEY_W) / 2, KEYS_BOTTOM + BOTTOM_KEY_H, OK_KEY_W, OK_KEY_H),
      .action = action,
    };
  }
  const int16_t left = (width - PBL_IF_ROUND_ELSE(5, 6) * BOTTOM_KEY_W) / 2;
  return (Key){
    .rect = GRect((int16_t)(left + index * BOTTOM_KEY_W), KEYS_BOTTOM, BOTTOM_KEY_W, BOTTOM_KEY_H),
    .action = action,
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

static bool prv_is_letter_key(const Key *key) {
  return key->action == KeyActionType && isalpha((unsigned char)key->c);
}

static WordKeys prv_get_word_keys(const TextEntryData *data) {
  WordKeys keys = {};
  for (int i = 0; i < prv_num_grid_keys(0); i++) {
    const Key key = prv_get_key(data, i);
    if (prv_is_letter_key(&key)) {
      const GPoint middle = grect_center_point(&key.rect);
      keys.keys[key.c - 'a'] = (WordPoint){middle.x, middle.y};
    }
  }
  return keys;
}

//! @return The word files in memory, or NULL
static WordPacks *prv_packs(TextEntryData *data) {
  if (!data->packs_loaded) {
    data->packs_loaded = true;
    data->packs = words_load();
  }
  return data->packs;
}

//! @return What comes after the text starts a word, or a sentence in a message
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
  const size_t ellipsis = strlen(ELLIPSIS);
  return len == 0 || strchr(".!?", data->text[len - 1]) ||
         (len >= ellipsis && memcmp(&data->text[len - ellipsis], ELLIPSIS, ellipsis) == 0);
}

static bool prv_is_upper(const TextEntryData *data) {
  const bool start = !data->keys[0] && !data->drawn && prv_is_start(data);
  switch (data->caps) {
    case CapsSwap:
      return !start;
    case CapsLock:
      return true;
    default:
      return start;
  }
}

static void prv_key_label(const TextEntryData *data, const Key *key, char out[5]) {
  switch (key->action) {
    case KeyActionGlobe:
      out[0] = KEY_GLOBE;
      out[1] = '\0';
      break;
    case KeyActionSpace:
      out[0] = KEY_SPACE;
      out[1] = '\0';
      break;
    case KeyActionDictate:
      out[0] = KEY_MIC;
      out[1] = '\0';
      break;
    case KeyActionNext:
      out[0] = KEY_NEXT;
      out[1] = '\0';
      break;
    case KeyActionOk:
      strcpy(out, "OK");
      break;
    case KeyActionPage:
      strcpy(out, data->page == 0 ? "#!?" : "abc");
      break;
    case KeyActionType:
      if (key->c == KEY_ELLIPSIS) {
        strcpy(out, ELLIPSIS);
        break;
      }
      if (data->page == 0 && key->c >= '2' && key->c <= '9') {
        strcpy(out, s_t9_letters[key->c - '2']);
        break;
      }
      out[0] = prv_is_upper(data) ? (char)toupper((unsigned char)key->c) : key->c;
      out[1] = '\0';
      break;
  }
}

//! @return A match was not corrected, or it is likely enough to take the place of what was typed
static bool prv_is_likely(const WordMatches *matches, const WordMatch *match) {
  return match->corrected == 0 || match->score > matches->typed_score;
}

//! @return The word can change to another one, or to what was typed
static bool prv_has_next_word(const TextEntryData *data) {
  const WordMatches *matches = prv_words(data);
  if (!matches) {
    // It ends a letter that is pressed several times
    return data->page == 0 && prv_is_t9();
  }
  return data->page == 0 && matches->total > 0 &&
         (matches->total > 1 || data->keep_word || matches->list[data->shown].corrected);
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

//! Rows of pixels, the leftmost in the highest bit
#define GLYPH_SIZE 19
typedef uint32_t GlyphRow;

static const GlyphRow s_globe[GLYPH_SIZE] = {
  0x00000, 0x00f80, 0x03fe0, 0x0dad8, 0x09248, 0x1fffc, 0x13264, 0x22222, 0x22222, 0x3fffe,
  0x22222, 0x22222, 0x13264, 0x1fffc, 0x09248, 0x0dad8, 0x03fe0, 0x00f80, 0x00000,
};

//! Another word for the same keys
static const GlyphRow s_next[GLYPH_SIZE] = {
  0x00000, 0x00000, 0x01f00, 0x07fc0, 0x0e0e0, 0x1c070, 0x18030, 0x30018, 0x301ff, 0x300fe,
  0x3007c, 0x30038, 0x18010, 0x1c000, 0x0e080, 0x07f80, 0x01f00, 0x00000, 0x00000,
};

//! The space, delete and dictation keys are drawn, as the fonts have no symbols for them
static void prv_draw_symbol(GContext *ctx, char c, GRect key) {
  const GPoint mid = grect_center_point(&key);
  if (c == KEY_SPACE) {
    graphics_fill_rect(ctx, &GRect(mid.x - 12, mid.y + 3, 24, 2));
    graphics_fill_rect(ctx, &GRect(mid.x - 12, mid.y - 1, 2, 4));
    graphics_fill_rect(ctx, &GRect(mid.x + 10, mid.y - 1, 2, 4));
    return;
  }
  if (c == KEY_GLOBE || c == KEY_NEXT) {
    const GlyphRow *rows = (c == KEY_GLOBE) ? s_globe : s_next;
    for (int16_t y = 0; y < GLYPH_SIZE; y++) {
      for (int16_t x = 0; x < GLYPH_SIZE; x++) {
        if (rows[y] & (1u << (GLYPH_SIZE - 1 - x))) {
          graphics_fill_rect(ctx,
                             &GRect(mid.x - GLYPH_SIZE / 2 + x, mid.y - GLYPH_SIZE / 2 + y, 1, 1));
        }
      }
    }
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

//! How many letters a character takes to type
static size_t prv_num_letters(const char *c) {
  const size_t size = prv_char_size(c);
  if (size == 1) {
    return isalpha((unsigned char)*c) ? 1 : 0;
  }
  const bool is_two = memcmp(c, "œ", size) == 0 || memcmp(c, "Œ", size) == 0 ||
                      memcmp(c, "æ", size) == 0 || memcmp(c, "Æ", size) == 0 ||
                      memcmp(c, "ß", size) == 0;
  return is_two ? 2 : 1;
}

static void prv_upper_char(char *text) {
  const size_t size = prv_char_size(text);
  if (size == 1) {
    text[0] = (char)toupper((unsigned char)text[0]);
  } else if (size == 2) {
    char c[5] = {text[0], text[1]};
    prv_to_upper(c);
    memcpy(text, c, size);
  }
}

static bool prv_has_small_letter(const char *text) {
  for (; *text; text++) {
    if (islower((unsigned char)*text)) {
      return true;
    }
  }
  return false;
}

static bool prv_is_capital(const char *c) {
  // From À to Þ
  return isupper((unsigned char)c[0]) ||
         ((uint8_t)c[0] == 0xc3 && (uint8_t)c[1] >= 0x80 && (uint8_t)c[1] <= 0x9e);
}

//! Write a match in the case of what is being typed
static void prv_get_match(const TextEntryData *data, const char *match, char out[WORDS_SIZE]) {
  strcpy(out, match);
  if (prv_is_t9()) {
    if (prv_is_start(data)) {
      prv_upper_char(out);
    }
    return;
  }
  const char *typed = &data->text[data->word_at];
  if (data->drawn ? data->drawn_caps == CapsAuto : !prv_is_capital(typed)) {
    return;
  }
  const bool all = data->drawn ? data->drawn_caps == CapsLock
                               : typed[prv_char_size(typed)] && !prv_has_small_letter(typed);
  for (char *c = out; *c; c += prv_char_size(c)) {
    prv_upper_char(c);
    if (!all) {
      break;
    }
  }
}

//! The end of the text, as it is drawn
typedef struct {
  char word[WORDS_SIZE]; //!< being typed, not in the text. May be "".
  uint8_t typed;         //!< how many bytes of it were typed
  uint32_t marks;        //!< a bit for each character of it that was corrected
  char count[4];         //!< of the matches, or ""
  size_t text_len;       //!< of the text before it
} Tail;

//! @return How much of a match was typed, in bytes
static uint8_t prv_get_typed_size(const TextEntryData *data, const char *word) {
  if (data->drawn) {
    const uint8_t drawn = data->matches->list[data->shown].drawn;
    return drawn ? drawn : (uint8_t)strlen(word);
  }
  size_t num_typed = strlen(data->keys);
  if (!prv_is_t9()) {
    num_typed = 0;
    for (const char *c = &data->text[data->word_at]; *c; c += prv_char_size(c)) {
      num_typed += prv_num_letters(c);
    }
  }
  size_t size = 0;
  for (size_t letters = 0; letters < num_typed && word[size];) {
    letters += prv_num_letters(&word[size]);
    size += prv_char_size(&word[size]);
  }
  return (uint8_t)size;
}

//! Get the word without completing it. T9 only knows its letters from the match.
static void prv_get_typed(const TextEntryData *data, char out[WORDS_SIZE]) {
  if (prv_is_t9() || data->drawn) {
    prv_get_match(data, data->matches->list[data->shown].text, out);
    out[prv_get_typed_size(data, out)] = '\0';
  } else {
    strcpy(out, &data->text[data->word_at]);
  }
}

//! @return A bit for each character of a match that has a corrected letter
static uint32_t prv_get_marks(const WordMatch *match) {
  uint32_t marks = 0;
  size_t letter = 0;
  size_t index = 0;
  for (const char *c = match->text; *c && index < 32; c += prv_char_size(c), index++) {
    for (size_t end = letter + prv_num_letters(c); letter < end; letter++) {
      if (letter < 32 && (match->corrected & (1u << letter))) {
        marks |= 1u << index;
      }
    }
  }
  return marks;
}

static void prv_get_tail(const TextEntryData *data, Tail *tail) {
  *tail = (Tail){.text_len = strlen(data->text)};
  const WordMatches *matches = prv_words(data);
  if (data->period) {
    tail->text_len--;
    return;
  }
  if (!matches || matches->total == 0) {
    return;
  }
  if (matches->total == WORDS_MAX) {
    strcpy(tail->count, "99+");
  } else {
    snprintf(tail->count, sizeof(tail->count), "%d", matches->total);
  }
  if (!prv_is_t9() && !data->drawn) {
    tail->text_len = data->word_at;
  }
  if (data->keep_word) {
    prv_get_typed(data, tail->word);
    tail->typed = (uint8_t)strlen(tail->word);
  } else {
    prv_get_match(data, matches->list[data->shown].text, tail->word);
    tail->typed = prv_get_typed_size(data, tail->word);
    tail->marks = prv_get_marks(&matches->list[data->shown]);
  }
}

static int16_t prv_text_width(GContext *ctx, const char *text, GFont font) {
  return graphics_text_layout_get_max_used_size(ctx, text, font, GRect(0, 0, 1000, 40),
                                                GTextOverflowModeTrailingEllipsis,
                                                GTextAlignmentLeft, nullptr)
      .w;
}

//! Width of a part of a text, which is cut to the size of a long word
static int16_t prv_part_width(GContext *ctx, const char *text, size_t len, GFont font) {
  char part[64];
  len = PBL_MIN(len, sizeof(part) - 1);
  memcpy(part, text, len);
  part[len] = '\0';
  return prv_text_width(ctx, part, font);
}

static void prv_draw_part(GContext *ctx, const char *text, GFont font, int16_t x, int16_t y) {
  graphics_draw_text(ctx, text, font, GRect(x, y, 1000, 40), GTextOverflowModeTrailingEllipsis,
                     GTextAlignmentLeft, nullptr);
}

typedef struct {
  GFont font;
  GFont thin_font; //!< for the letters that were not typed
  int16_t y;
  int16_t line_y; //!< under the letters
  int16_t max_w;
} LineStyle;

static int16_t prv_tail_width(GContext *ctx, const TextEntryData *data, const Tail *tail,
                              const LineStyle *style) {
  if (data->period) {
    return prv_text_width(ctx, ".", style->font) + 2 * BUBBLE_PAD;
  }
  if (!tail->count[0]) {
    return prv_text_width(ctx, "_", style->font);
  }
  const int16_t count_w =
      prv_text_width(ctx, tail->count, fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD));
  return prv_part_width(ctx, tail->word, tail->typed, style->font) +
         prv_text_width(ctx, &tail->word[tail->typed], style->thin_font) + BUBBLE_GAP + count_w +
         2 * BUBBLE_PAD;
}

//! Draw a line in the middle, with the tail at its end. The end shows if it is too long.
static void prv_draw_last_line(GContext *ctx, TextEntryData *data, char *text, Tail *tail,
                               const LineStyle *style) {
  const GColor fg = popup_frame_get_header_fg_color();
  const GColor highlight = shell_prefs_get_theme_highlight_color();
  // A space at the end has no width by itself
  const size_t len = strlen(text);
  int16_t text_w = prv_text_width(ctx, text, style->font);
  if (len > 0 && text[len - 1] == ' ') {
    text_w = prv_part_width(ctx, "a a", 3, style->font) - prv_part_width(ctx, "aa", 2, style->font);
    text[len - 1] = '\0';
    text_w += prv_text_width(ctx, text, style->font);
    text[len - 1] = ' ';
  }
  const int16_t width = text_w + prv_tail_width(ctx, data, tail, style);
  const int16_t middle = data->layer.bounds.size.w / 2;
  int16_t x = middle - width / 2;
  if (width > style->max_w) {
    x = middle + style->max_w / 2 - width;
  }
  data->is_cut = data->is_cut || width > style->max_w;
  const GRect saved_clip = ctx->draw_state.clip_box;
  grect_clip(&ctx->draw_state.clip_box,
             &GRect(middle - style->max_w / 2, 0, style->max_w, data->layer.bounds.size.h));
  graphics_context_set_text_color(ctx, fg);
  prv_draw_part(ctx, text, style->font, x, style->y);
  x += text_w;
  if (data->period) {
    const int16_t w = prv_text_width(ctx, ".", style->font);
    graphics_context_set_fill_color(ctx, highlight);
    graphics_fill_round_rect(ctx, &GRect(x, style->line_y - BUBBLE_H, w + 2 * BUBBLE_PAD, BUBBLE_H),
                             4, GCornersAll);
    graphics_context_set_text_color(ctx, gcolor_legible_over(highlight));
    prv_draw_part(ctx, ".", style->font, x + BUBBLE_PAD, style->y);
  } else if (!tail->count[0]) {
    prv_draw_part(ctx, "_", style->font, x, style->y);
  } else {
    data->word_rect = GRect(x, style->y, middle + width / 2 - x, style->line_y - style->y);
    char *rest = &tail->word[tail->typed];
    const int16_t rest_w = prv_text_width(ctx, rest, style->thin_font);
    graphics_context_set_text_color(ctx,
                                    system_theme_is_dark_mode() ? GColorLightGray : GColorDarkGray);
    const int16_t typed_w = prv_part_width(ctx, tail->word, tail->typed, style->font);
    prv_draw_part(ctx, rest, style->thin_font, x + typed_w, style->y);
    *rest = '\0';
    graphics_context_set_text_color(ctx, fg);
    prv_draw_part(ctx, tail->word, style->font, x, style->y);
    // The header is made from the accent color
    const int16_t height = style->line_y - style->y;
    popup_menu_draw_marks(ctx, tail->word, style->font, GPoint(x, style->y), tail->marks, highlight,
                          height / 5, height - height / 5);
    graphics_context_set_fill_color(ctx, fg);
    graphics_fill_rect(ctx, &GRect(x, style->line_y, typed_w - 1, 2));
    x += typed_w + rest_w + BUBBLE_GAP;

    const GFont count_font = fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD);
    const int16_t count_w = prv_text_width(ctx, tail->count, count_font);
    const int16_t bubble_y = style->line_y - BUBBLE_H;
    graphics_context_set_fill_color(ctx, highlight);
    graphics_fill_round_rect(ctx, &GRect(x, bubble_y, count_w + 2 * BUBBLE_PAD, BUBBLE_H), 6,
                             GCornersAll);
    graphics_context_set_text_color(ctx, gcolor_legible_over(highlight));
    prv_draw_part(ctx, tail->count, count_font, x + BUBBLE_PAD, bubble_y - 2);
  }
  ctx->draw_state.clip_box = saved_clip;
}

static void prv_draw_title(const TextEntryData *data, GContext *ctx) {
  const GRect box = popup_frame_get_box(&data->frame);
  graphics_context_set_text_color(ctx, popup_frame_get_header_fg_color());
  graphics_draw_text(
      ctx, data->title, fonts_get_system_font(FONT_KEY_GOTHIC_14),
      GRect(50, box.origin.y + PBL_IF_ROUND_ELSE(11, 5), data->layer.bounds.size.w - 100, 18),
      GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);
}

//! The end of the message. The line before the last takes the place of the title.
static void prv_draw_message(TextEntryData *data, GContext *ctx, Tail *tail) {
  const GRect box = popup_frame_get_box(&data->frame);
  const LineStyle style = {
    .font = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
    .thin_font = fonts_get_system_font(FONT_KEY_GOTHIC_18),
    .y = box.origin.y + HEADER_H - 29,
    .line_y = box.origin.y + HEADER_H - 7,
    .max_w = MESSAGE_MAX_W,
  };
  char *text = data->text;
  const int16_t space_w =
      prv_text_width(ctx, "a a", style.font) - prv_text_width(ctx, "aa", style.font);

  // The last word stays with what comes after the text
  size_t last = tail->text_len;
  while (last > 0 && text[last - 1] != ' ') {
    last--;
  }
  size_t line = 0;
  size_t line_before = 0;
  size_t line_before_end = 0;
  int16_t line_w = 0;
  for (size_t at = 0; at <= last;) {
    size_t end = at;
    int16_t word_w;
    if (at == last) {
      end = tail->text_len;
      word_w = prv_part_width(ctx, &text[at], end - at, style.font) +
               prv_tail_width(ctx, data, tail, &style);
    } else {
      while (end < last && text[end] != ' ') {
        end++;
      }
      word_w = prv_part_width(ctx, &text[at], end - at, style.font);
    }
    if (at > line && line_w + word_w > MESSAGE_W) {
      line_before = line;
      line_before_end = at;
      line = at;
      line_w = 0;
    }
    line_w += word_w + space_w;
    at = end + 1;
  }

  data->is_cut = line_before > 0;
  if (line_before_end == 0) {
    prv_draw_title(data, ctx);
  } else {
    const char saved = data->text[line_before_end - 1];
    data->text[line_before_end - 1] = '\0';
    // Only its last words if it is too long
    for (const char *next = &text[line_before];
         next && prv_text_width(ctx, &text[line_before], style.font) > MESSAGE_TOP_W;) {
      next = strchr(&text[line_before], ' ');
      line_before = next ? (size_t)(next + 1 - text) : line_before;
      data->is_cut = true;
    }
    graphics_context_set_text_color(ctx, popup_frame_get_header_fg_color());
    graphics_draw_text(ctx, &text[line_before], style.font,
                       GRect((data->layer.bounds.size.w - MESSAGE_TOP_W) / 2,
                             style.y - MESSAGE_LINE_H, MESSAGE_TOP_W, 22),
                       GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);
    data->text[line_before_end - 1] = saved;
  }
  prv_draw_last_line(ctx, data, &text[line], tail, &style);
}

static void prv_draw_word(TextEntryData *data, GContext *ctx, Tail *tail) {
  const GRect box = popup_frame_get_box(&data->frame);
  const LineStyle style = {
    .font = fonts_get_system_font(FONT_KEY_GOTHIC_28_BOLD),
    .thin_font = fonts_get_system_font(FONT_KEY_GOTHIC_28),
    .y = box.origin.y + HEADER_H - 39,
    .line_y = box.origin.y + HEADER_H - 6,
    .max_w = box.size.w - 50,
  };
  prv_draw_title(data, ctx);
  if (!data->replace || !data->text[0]) {
    prv_draw_last_line(ctx, data, data->text, tail, &style);
    return;
  }
  // Typing replaces it
  const GColor highlight = shell_prefs_get_theme_highlight_color();
  const int16_t width = PBL_MIN(prv_text_width(ctx, data->text, style.font), style.max_w);
  const GRect rect = GRect((data->layer.bounds.size.w - width) / 2, style.y, width + 1, 34);
  graphics_context_set_fill_color(ctx, highlight);
  graphics_fill_rect(ctx, &GRect(rect.origin.x - 4, rect.origin.y + 6, width + 8, 28));
  graphics_context_set_text_color(ctx, gcolor_legible_over(highlight));
  graphics_draw_text(ctx, data->text, style.font, rect, GTextOverflowModeTrailingEllipsis,
                     GTextAlignmentLeft, nullptr);
}

static void prv_draw_text(TextEntryData *data, GContext *ctx) {
  Tail tail;
  prv_get_tail(data, &tail);
  data->is_cut = false;
  data->word_rect = GRectZero;
  // Without what the tail draws
  const char saved = data->text[tail.text_len];
  data->text[tail.text_len] = '\0';
  if (data->message) {
    prv_draw_message(data, ctx, &tail);
  } else {
    prv_draw_word(data, ctx, &tail);
  }
  data->text[tail.text_len] = saved;
}

static void prv_get_variant(const TextEntryData *data, int index, char out[5]) {
  if (index == 0) {
    const Key key = prv_get_key(data, data->selected);
    prv_key_label(data, &key, out);
    if (data->variants == data->t9_variants) {
      // Only the first letter of the key
      out[1] = '\0';
      if (prv_is_upper(data)) {
        prv_upper_char(out);
      }
    }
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
    prv_upper_char(out);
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

static bool prv_is_available(const TextEntryData *data, KeyboardLayout layout) {
  return layout != KeyboardLayoutT9 || data->has_words;
}

static void prv_draw_choices(const TextEntryData *data, GContext *ctx) {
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
    const KeyboardLayout layout = keyboard_layout_from_row(i);
    if (!prv_is_available(data, layout)) {
      graphics_context_set_text_color(
          ctx, system_theme_is_dark_mode() ? GColorLightGray : GColorDarkGray);
      graphics_draw_text(ctx, pbl_i18n_get("Grid 9 (missing words)", data),
                         fonts_get_system_font(FONT_KEY_GOTHIC_18),
                         GRect(rect.origin.x - 20, rect.origin.y + 5, rect.size.w + 40, 24),
                         GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);
      continue;
    }
    graphics_context_set_text_color(
        ctx, selected ? gcolor_legible_over(highlight) : system_theme_get_fg_color());
    graphics_draw_text(ctx, pbl_i18n_get(s_layout_names[layout], data),
                       fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD),
                       GRect(rect.origin.x, rect.origin.y + 1, rect.size.w, 28),
                       GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);
  }
}

//! The line that follows the finger, over the keys
static void prv_draw_trace(const TextEntryData *data, GContext *ctx) {
  graphics_context_set_stroke_color(ctx, shell_prefs_get_theme_highlight_color());
  graphics_context_set_stroke_width(ctx, 5);
  graphics_context_set_antialiased(ctx, false);
  for (int i = PBL_MAX(1, data->num_points - TRACE_DRAWN_POINTS); i < data->num_points; i++) {
    const WordPoint from = data->path[i - 1];
    const WordPoint to = data->path[i];
    graphics_draw_line(ctx, GPoint(from.x, from.y), GPoint(to.x, to.y));
  }
  graphics_context_set_antialiased(ctx, true);
}

static void prv_update_proc(Layer *layer, GContext *ctx) {
  TextEntryData *data = window_get_user_data(layer_get_window(layer));
  if (data->choosing) {
    prv_draw_choices(data, ctx);
    return;
  }
  const GColor fg = system_theme_get_fg_color();
  const GColor highlight = shell_prefs_get_theme_highlight_color();
  prv_draw_text(data, ctx);
  if (data->variants) {
    prv_draw_variants(data, ctx);
    return;
  }

  if (data->tracing) {
    // Under the letters
    prv_draw_trace(data, ctx);
  }
  const GFont key_font = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
  const int num_keys = prv_num_keys(data);
  const GColor off_color = system_theme_is_dark_mode() ? GColorDarkGray : GColorLightGray;
  for (int i = 0; i < num_keys; i++) {
    const Key key = prv_get_key(data, i);
    const GRect rect = key.rect;
    const bool selected = !data->tracing && i == data->selected;
    const GColor color = selected ? gcolor_legible_over(highlight) : fg;
    if (selected) {
      graphics_context_set_fill_color(ctx, highlight);
      graphics_fill_round_rect(ctx, &rect, key.framed ? 6 : 0, GCornersAll);
    } else if (key.framed) {
      graphics_context_set_stroke_color(
          ctx, system_theme_is_dark_mode() ? GColorDarkGray : GColorLightGray);
      graphics_context_set_stroke_width(ctx, 1);
      const GRect frame = grect_inset(rect, GEdgeInsets(1));
      graphics_draw_round_rect(ctx, &frame, 6);
    }
    char label[5];
    prv_key_label(data, &key, label);
    if (label[0] == KEY_CAPS) {
      graphics_context_set_fill_color(ctx, color);
      prv_draw_caps(data, ctx, grect_center_point(&rect));
      continue;
    }
    if (label[1] == '\0' && strchr(" \b\v\f\a", label[0])) {
      const bool is_off = key.action == KeyActionNext && !prv_has_next_word(data);
      graphics_context_set_fill_color(ctx, is_off ? off_color : color);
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
  return !data->choosing && !data->variants && !data->replace &&
         (data->keys[0] || data->drawn || data->text[0] != '\0');
}

static void prv_changed(TextEntryData *data) {
  popup_frame_set_back_action(&data->frame,
                              prv_back_deletes(data) ? PopupBackDelete : PopupBackClose);
  layer_mark_dirty(&data->layer);
}

static bool prv_is_in_word(char c) {
  return isalpha((unsigned char)c) || (uint8_t)c >= 0x80 || c == '\'' || c == '-';
}

//! @return Whether a match has the accents and the signs that were typed
static bool prv_has_typed_signs(const char *typed, const char *word) {
  size_t letters = 0;
  for (; *typed; typed += prv_char_size(typed)) {
    const size_t size = prv_char_size(typed);
    if (size == 1 && isalpha((unsigned char)*typed)) {
      if (letters == 0) {
        while (*word && prv_num_letters(word) == 0) {
          word += prv_char_size(word);
        }
        letters = prv_num_letters(word);
        word += *word ? prv_char_size(word) : 0;
      }
      letters -= letters > 0 ? 1 : 0;
    } else if (strncmp(typed, word, size) == 0) {
      word += size;
    } else {
      return false;
    }
  }
  return true;
}

//! Complete the word with the best match that goes with what was typed
//! @return False if there is none
static bool prv_choose_match(TextEntryData *data, bool all) {
  WordMatches *matches = data->matches;
  const char *typed = &data->text[data->word_at];
  for (;;) {
    for (uint8_t i = 0; i < matches->count; i++) {
      char word[WORDS_SIZE];
      prv_get_match(data, matches->list[i].text, word);
      if (prv_is_likely(matches, &matches->list[i]) && prv_has_typed_signs(typed, word)) {
        data->shown = i;
        return true;
      }
    }
    if (all || !matches->partial) {
      break;
    }
    all = true;
    words_search(typed, true, matches);
  }
  data->shown = 0;
  return false;
}

//! Find the words that were probably meant
//! @return False if this can't be used
static bool prv_correct_word(TextEntryData *data) {
  const char *typed = &data->text[data->word_at];
  size_t num_letters = 0;
  for (const char *c = typed; *c; c += prv_char_size(c)) {
    num_letters += prv_num_letters(c);
  }
  // One letter says too little
  if (num_letters < 2 || !shell_prefs_get_keyboard_corrects() || !prv_packs(data)) {
    return false;
  }
  const size_t len = strlen(typed);
  WordPoint touches[WORDS_SIZE];
  for (size_t i = 0; i < PBL_MIN(len, WORDS_SIZE); i++) {
    const size_t at = data->word_at + i;
    const TypedTouch *touch = &data->touches[at % WORDS_SIZE];
    touches[i] = (touch->at == at && touch->c == typed[i]) ? touch->point : WORD_POINT_NONE;
  }
  const WordKeys keys = prv_get_word_keys(data);
  words_correct(data->packs, &keys, typed, touches, shell_prefs_get_keyboard_words(),
                data->matches);
  return true;
}

//! Find the words for the one that starts at word_at, and the one to show
//! @return False if there is none to show
static bool prv_match_word(TextEntryData *data, bool all) {
  if (!prv_correct_word(data)) {
    if (!shell_prefs_get_keyboard_words()) {
      data->matches->total = 0;
      data->matches->count = 0;
      return false;
    }
    words_search(&data->text[data->word_at], all, data->matches);
  }
  return prv_choose_match(data, all);
}

//! Find the words that match what is being typed
//! @param all For a list of them
static void prv_find_words(TextEntryData *data, bool all) {
  if (data->drawn) {
    // It has its own
    return;
  }
  WordMatches *matches = prv_words(data);
  if (!matches) {
    return;
  }
  const size_t len = strlen(data->text);
  matches->total = 0;
  matches->count = 0;
  data->word_at = (uint16_t)len;
  if (data->page != 0 || data->replace) {
    return;
  }
  if (prv_is_t9()) {
    if (data->keys[0]) {
      words_search(data->keys, all, matches);
    }
    return;
  }
  while (data->word_at > 0 && prv_is_in_word(data->text[data->word_at - 1])) {
    data->word_at--;
  }
  if (data->word_at == len) {
    data->keep_word = false;
    return;
  }
  const char *apostrophe = strrchr(&data->text[data->word_at], '\'');
  bool found = prv_match_word(data, all);
  if (!found && apostrophe && apostrophe[1]) {
    // The word after e.g. l'
    data->word_at = (uint16_t)(apostrophe + 1 - data->text);
    found = prv_match_word(data, all);
  }
  if (!found) {
    data->keep_word = true;
  }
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
  data->auto_space = false;
  prv_find_words(data, false);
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
    data->touches[len % WORDS_SIZE] = (TypedTouch){
      .at = (uint16_t)len,
      .c = c[0],
      .point = {data->touch.x, data->touch.y},
    };
  }
  data->replace = false;
  data->auto_space = false;
  data->keep_word = false;
  if (data->caps == CapsSwap) {
    data->caps = CapsAuto;
  }
}

//! End the word with a match, or as it was typed if this is NULL
//! @return False if it does not fit
static bool prv_use_word(TextEntryData *data, const char *match) {
  char typed[WORDS_SIZE];
  char word[WORDS_SIZE];
  prv_get_typed(data, typed);
  const size_t at = (prv_is_t9() || data->drawn) ? strlen(data->text) : data->word_at;
  if (match) {
    prv_get_match(data, match, word);
  }
  if (!match || at + strlen(word) >= data->max_len) {
    strcpy(word, typed);
  }
  if (at + strlen(word) >= data->max_len) {
    graphics_input_haptic(GraphicsHaptic_Thud);
    return false;
  }
  // What was drawn has no letters to go back to
  strcpy(data->undo_typed, data->drawn ? word : typed);
  strcpy(data->undo_keys, data->keys);
  data->undo = strcmp(word, data->undo_typed) == 0 ? UndoDone : UndoReady;
  data->undo_at = (uint16_t)at;
  data->undo_len = (uint16_t)strlen(word);
  data->undo_shown = data->shown;
  strcpy(&data->text[at], word);
  data->keys[0] = '\0';
  data->shown = 0;
  data->auto_space = false;
  data->keep_word = false;
  data->drawn = false;
  prv_find_words(data, false);
  return true;
}

//! Before something other than a letter: accept the word that is shown
//! @return False if the word does not fit
static bool prv_end_word(TextEntryData *data) {
  const WordMatches *matches = prv_words(data);
  if (!matches || matches->total == 0) {
    return true;
  }
  return prv_use_word(data, data->keep_word ? nullptr : matches->list[data->shown].text);
}

//! Bring back what was typed, and keep what follows the word
static void prv_restore_typed(TextEntryData *data) {
  char *word = &data->text[data->undo_at];
  const size_t len = strlen(data->undo_typed);
  memmove(&word[len], &word[data->undo_len], strlen(&word[data->undo_len]) + 1);
  memcpy(word, data->undo_typed, len);
  data->undo = UndoDone;
}

//! Go on with the last word if nothing follows it anymore
//! @return False if something does
static bool prv_resume_word(TextEntryData *data) {
  if (data->undo != UndoDone || data->page != 0 ||
      strlen(data->text) != data->undo_at + strlen(data->undo_typed)) {
    return false;
  }
  if (prv_is_t9()) {
    data->text[data->undo_at] = '\0';
    strcpy(data->keys, data->undo_keys);
    data->shown = data->undo_shown;
  }
  data->keep_word = true;
  data->undo = UndoNone;
  return true;
}

//! Keep only the letters that were typed on T9, or the drawn word, to go on without words
static void prv_spell_word(TextEntryData *data) {
  if (data->drawn) {
    prv_use_word(data, nullptr);
    return;
  }
  if (!data->keys[0]) {
    return;
  }
  char typed[WORDS_SIZE];
  prv_get_typed(data, typed);
  prv_type(data, typed);
  data->keys[0] = '\0';
  data->shown = 0;
  prv_find_words(data, false);
}

//! End the word with a match or as it was typed, and start the next one
static void prv_pick_word(TextEntryData *data, const char *match) {
  if (prv_use_word(data, match)) {
    prv_type(data, " ");
    data->auto_space = true;
    prv_find_words(data, false);
  }
}

//! A letter after a drawn word starts the next one
static void prv_leave_drawn(TextEntryData *data) {
  if (data->drawn && prv_end_word(data)) {
    prv_type(data, " ");
  }
}

static void prv_popup_closed(void *context) {
  TextEntryData *data = context;
  data->popup = nullptr;
  if (data->unloaded) {
    applib_free(data->matches);
    applib_free(data);
    return;
  }
  prv_changed(data);
}

//! What was typed is the first row, unless it is the best match. T9 has no letters of its own
//! once they make a word.
static bool prv_has_typed_row(const TextEntryData *data) {
  return data->typed_at < 0 || (data->typed_at > 0 && !prv_is_t9() && !data->drawn);
}

//! @return The match in a row, or NULL for what was typed
static const WordMatch *prv_get_row(const TextEntryData *data, uint16_t row) {
  if (prv_has_typed_row(data)) {
    if (row == 0) {
      return nullptr;
    }
    row--;
    if (data->typed_at >= 0 && row >= data->typed_at) {
      row++;
    }
  }
  return &data->matches->list[row];
}

static const char *prv_word_label(uint16_t index, void *context) {
  TextEntryData *data = context;
  const WordMatch *match = prv_get_row(data, index);
  if (match) {
    prv_get_match(data, match->text, data->label);
  } else {
    prv_get_typed(data, data->label);
  }
  return data->label;
}

static uint32_t prv_word_marks(uint16_t index, void *context) {
  const WordMatch *match = prv_get_row(context, index);
  return match ? prv_get_marks(match) : 0;
}

static bool prv_word_is_name([[maybe_unused]] uint16_t index, [[maybe_unused]] void *context) {
  return true;
}

static const char *prv_word_note(void *context) {
  TextEntryData *data = context;
  Tail tail;
  prv_get_tail(data, &tail);
  strcpy(data->label, tail.count);
  return data->label;
}

static bool prv_word_select(uint16_t index, void *context) {
  const WordMatch *match = prv_get_row(context, index);
  prv_pick_word(context, match ? match->text : nullptr);
  return true;
}

//! Show what was typed and the words that match
//! @return False if there is nothing to choose
static bool prv_list_words(TextEntryData *data) {
  static const PopupMenuConfig s_config = {
    .get_label = prv_word_label,
    .is_name = prv_word_is_name,
    .get_marks = prv_word_marks,
    .title_is_name = true,
    .get_note = prv_word_note,
    .select = prv_word_select,
    .closed = prv_popup_closed,
  };
  const WordMatches *matches = prv_words(data);
  if (!matches || matches->total == 0 || data->popup) {
    return false;
  }
  if (matches->partial) {
    prv_find_words(data, true);
  }
  char typed[WORDS_SIZE];
  prv_get_typed(data, typed);
  data->typed_at = -1;
  for (int8_t i = 0; i < matches->count && data->typed_at < 0; i++) {
    char word[WORDS_SIZE];
    prv_get_match(data, matches->list[i].text, word);
    if (strcmp(word, typed) == 0) {
      data->typed_at = i;
    }
  }
  const uint16_t num_rows = matches->count + (data->typed_at < 0 ? 1 : 0);
  if (num_rows == 1) {
    return false;
  }
  uint16_t selected = data->shown;
  if (prv_has_typed_row(data)) {
    if (data->shown == data->typed_at) {
      selected = 1;
    } else if (data->typed_at < 0 || data->shown < data->typed_at) {
      selected++;
    }
  }
  data->popup = popup_menu_push_on(data->window.parent_window_stack, typed, num_rows, selected,
                                   &s_config, data);
  return true;
}

//! After the layouts
enum {
  ItemWords = KeyboardLayoutCount,
  ItemCorrects,
  ItemSwipe,
  ItemCount,
};

static const char *prv_keyboard_label(uint16_t index, [[maybe_unused]] void *context) {
  switch (index) {
    case ItemWords:
      return pbl_i18n_noop("Suggestions");
    case ItemCorrects:
      return pbl_i18n_noop("Autocorrection");
    case ItemSwipe:
      return pbl_i18n_noop("Swipe");
    default:
      return s_layout_names[keyboard_layout_from_row(index)];
  }
}

static bool prv_keyboard_is_disabled(uint16_t index, void *context) {
  return index < ItemWords && !prv_is_available(context, keyboard_layout_from_row(index));
}

static const char *prv_keyboard_value(uint16_t index, void *context) {
  const TextEntryData *data = context;
  if (prv_keyboard_is_disabled(index, context)) {
    return pbl_i18n_noop("Missing words");
  }
  if (index < ItemWords) {
    return "";
  }
  if (!data->matches) {
    return pbl_i18n_noop("None");
  }
  const bool on = index == ItemWords      ? shell_prefs_get_keyboard_words()
                  : index == ItemCorrects ? shell_prefs_get_keyboard_corrects()
                                          : shell_prefs_get_keyboard_swipe();
  return on ? pbl_i18n_noop("On") : pbl_i18n_noop("Off");
}

static const char *prv_keyboard_header(uint16_t index, [[maybe_unused]] void *context) {
  return index == ItemWords ? "" : nullptr;
}

static bool prv_keyboard_select(uint16_t index, void *context) {
  TextEntryData *data = context;
  if (index >= ItemWords && !data->matches) {
    graphics_input_haptic(GraphicsHaptic_Thud);
    return false;
  }
  prv_spell_word(data);
  data->undo = UndoNone;
  switch (index) {
    case ItemWords:
      shell_prefs_set_keyboard_words(!shell_prefs_get_keyboard_words());
      break;
    case ItemCorrects:
      shell_prefs_set_keyboard_corrects(!shell_prefs_get_keyboard_corrects());
      break;
    case ItemSwipe:
      shell_prefs_set_keyboard_swipe(!shell_prefs_get_keyboard_swipe());
      break;
    default:
      shell_prefs_set_keyboard_layout(keyboard_layout_from_row(index));
      data->page = 0;
      data->caps = CapsAuto;
      data->selected = (uint8_t)prv_find_key(data, KeyActionGlobe);
      // The keys are elsewhere now
      memset(data->touches, 0, sizeof(data->touches));
      break;
  }
  prv_find_words(data, false);
  return index < ItemWords;
}

static void prv_choose_keyboard(TextEntryData *data) {
  static const PopupMenuConfig s_config = {
    .get_label = prv_keyboard_label,
    .get_value = prv_keyboard_value,
    .get_header = prv_keyboard_header,
    .is_disabled = prv_keyboard_is_disabled,
    .select = prv_keyboard_select,
    .closed = prv_popup_closed,
  };
  if (!data->popup) {
    data->popup = popup_menu_push_on(
        data->window.parent_window_stack, pbl_i18n_noop("Keyboard"), ItemCount,
        keyboard_layout_to_row(shell_prefs_get_keyboard_layout()), &s_config, data);
  }
}

static void prv_set_page(TextEntryData *data, uint8_t page) {
  data->page = page;
  data->selected = (uint8_t)prv_find_key(data, KeyActionPage);
}

//! Open the numbers and symbols, with a period that the first of them replaces
static void prv_open_symbols(TextEntryData *data) {
  const size_t len = strlen(data->text);
  data->period_after_space = !data->replace && len > 0 && data->text[len - 1] == ' ';
  if (data->period_after_space) {
    data->text[len - 1] = '\0';
  }
  const size_t before = data->replace ? 0 : strlen(data->text);
  prv_type(data, ".");
  data->period = strlen(data->text) > before;
  prv_set_page(data, 1);
}

//! Type a number or a symbol. Only a symbol that is pressed first goes back to the letters.
static void prv_type_symbol(TextEntryData *data, const char *c) {
  if (!data->period) {
    data->undo = UndoNone;
    prv_type(data, c);
    return;
  }
  data->period = false;
  prv_delete_last(data->text);
  // These go right after a word, with a space after them
  const bool ends_word = strstr(". , ! ? : ; ) " ELLIPSIS, c) != nullptr;
  if (!ends_word) {
    if (data->period_after_space) {
      prv_type(data, " ");
    } else if (data->undo == UndoReady) {
      // The word goes on, e.g. l'eau or e-mail
      prv_restore_typed(data);
    }
    data->undo = UndoNone;
  }
  prv_type(data, c);
  if (isdigit((unsigned char)c[0])) {
    return;
  }
  prv_set_page(data, 0);
  if (ends_word) {
    prv_type(data, " ");
    data->auto_space = true;
  }
}

//! @return The text ends with a word and a space
static bool prv_ends_with_word_and_space(const TextEntryData *data) {
  const size_t len = strlen(data->text);
  if (len < 2 || data->text[len - 1] != ' ') {
    return false;
  }
  const size_t ellipsis = strlen(ELLIPSIS);
  if (len > ellipsis && memcmp(&data->text[len - 1 - ellipsis], ELLIPSIS, ellipsis) == 0) {
    return false;
  }
  const char c = data->text[len - 2];
  return isalnum((unsigned char)c) || (uint8_t)c >= 0x80 || c == ')' || c == '"';
}

static void prv_type_space(TextEntryData *data) {
  const WordMatches *matches = prv_words(data);
  if ((!matches || matches->total == 0) && !data->auto_space && !data->period) {
    data->undo = UndoNone;
    if (data->message && data->page == 0 && prv_ends_with_word_and_space(data)) {
      // A second space ends the sentence
      prv_delete_last(data->text);
      prv_type(data, ".");
    }
  }
  if (!prv_end_word(data)) {
    return;
  }
  data->period = false;
  if (data->page == 1) {
    data->page = 0;
    data->selected = (uint8_t)prv_find_key(data, KeyActionSpace);
  }
  if (data->auto_space) {
    // It is there already
    data->auto_space = false;
  } else {
    prv_type(data, " ");
  }
}

static void prv_delete(TextEntryData *data) {
  if (data->drawn) {
    data->drawn = false;
    data->shown = 0;
  } else if (data->undo == UndoReady) {
    prv_restore_typed(data);
  } else if (data->period) {
    data->period = false;
    prv_delete_last(data->text);
    if (data->period_after_space) {
      prv_type(data, " ");
    }
  } else if (data->keys[0]) {
    data->keys[strlen(data->keys) - 1] = '\0';
    data->shown = 0;
    data->keep_word = false;
  } else {
    prv_delete_last(data->text);
    data->keep_word = false;
  }
  prv_resume_word(data);
  data->replace = false;
  data->auto_space = false;
  if (data->caps == CapsSwap) {
    data->caps = CapsAuto;
  }
  prv_find_words(data, data->shown > 0);
}

//! Without words: pressing a key again soon gives its next letter
static void prv_multi_tap(TextEntryData *data, char key) {
  const char *letters = s_t9_letters[key - '2'];
  const uint64_t now = pbl_uptime_ms();
  const size_t len = strlen(data->text);
  char c[2] = {letters[0]};
  if (key == data->tap_key && now - data->tap_ms < MULTI_TAP_MS && len > 0) {
    const char *last = strchr(letters, tolower((unsigned char)data->text[len - 1]));
    c[0] = (last && last[0] && last[1]) ? last[1] : letters[0];
    data->text[len - 1] = '\0';
  } else {
    data->tap_upper = prv_is_upper(data);
  }
  if (data->tap_upper) {
    prv_upper_char(c);
  }
  prv_type(data, c);
  data->tap_key = key;
  data->tap_ms = now;
}

static void prv_type_t9(TextEntryData *data, char key) {
  data->undo = UndoNone;
  const WordMatches *matches = prv_words(data);
  if (!matches) {
    prv_multi_tap(data, key);
    return;
  }
  if (data->replace) {
    data->text[0] = '\0';
    data->replace = false;
  }
  const size_t len = strlen(data->keys);
  if (len + 1 < sizeof(data->keys)) {
    data->keys[len] = key;
    data->keys[len + 1] = '\0';
    prv_find_words(data, false);
  }
  if (matches->total == 0 || len + 1 == sizeof(data->keys)) {
    // No word goes on like this
    data->keys[len] = '\0';
    prv_find_words(data, data->shown > 0);
    graphics_input_haptic(GraphicsHaptic_Thud);
    return;
  }
  data->shown = 0;
  data->auto_space = false;
  data->keep_word = false;
}

//! Two clicks, for a key that has nothing to do
static void prv_vibrate_no(void) {
  sys_vibe_pattern_enqueue_effect(VibeEffect_Click, 100);
  sys_vibe_pattern_enqueue_step_raw(NO_PAUSE_MS, VIBE_STRENGTH_OFF);
  sys_vibe_pattern_enqueue_effect(VibeEffect_Click, 100);
  sys_vibe_pattern_trigger_start();
}

static void prv_show_info(TextEntryData *data, const char *text) {
  if (shell_prefs_get_keyboard_info()) {
    title_box_show(&data->info, text, nullptr);
  }
}

typedef enum NextResult {
  NextChanged,
  NextFirst, //!< back to the first word
  NextNone,
} NextResult;

//! Show the next word that matches. What was typed comes after its correction.
static NextResult prv_show_next(TextEntryData *data) {
  const WordMatches *matches = prv_words(data);
  if (!prv_has_next_word(data)) {
    return NextNone;
  }
  if (!matches) {
    return NextChanged;
  }
  if (matches->partial) {
    prv_find_words(data, true);
  }
  if (matches->count == 0) {
    return NextNone;
  }
  const WordMatch *match = &matches->list[data->shown];
  const bool is_correction = match->corrected && prv_is_likely(matches, match);
  if (data->keep_word) {
    data->keep_word = false;
    char typed[WORDS_SIZE];
    char word[WORDS_SIZE];
    prv_get_typed(data, typed);
    prv_get_match(data, match->text, word);
    if (strcmp(word, typed) != 0 && !is_correction) {
      return NextChanged;
    }
  } else if (is_correction && data->shown == 0) {
    data->keep_word = true;
    return NextChanged;
  }
  if (matches->count < 2 && !is_correction) {
    return NextNone;
  }
  data->shown = (uint8_t)((data->shown + 1) % matches->count);
  return data->shown == 0 ? NextFirst : NextChanged;
}

static void prv_next_word(TextEntryData *data) {
  switch (prv_show_next(data)) {
    case NextChanged:
      if (data->touch.x != TOUCH_NONE.x) {
        graphics_input_haptic(GraphicsHaptic_TouchTick);
      }
      break;
    case NextFirst:
      graphics_input_haptic(GraphicsHaptic_Thud);
      /// Shown for a moment when the key that changes the word is back at the first one. Short.
      prv_show_info(data, pbl_i18n_noop("Back to first option"));
      break;
    case NextNone:
      prv_vibrate_no();
      /// Shown for a moment when there is no other word to choose. Short.
      prv_show_info(data, pbl_i18n_noop("No correction available"));
      break;
  }
}

//! Type what a key or a variant stands for
static void prv_type_key(TextEntryData *data, const char *c) {
  if (data->page == 1) {
    prv_type_symbol(data, c);
  } else {
    prv_leave_drawn(data);
    data->undo = UndoNone;
    prv_spell_word(data);
    prv_type(data, c);
  }
  prv_find_words(data, false);
}

static void prv_choose(TextEntryData *data) {
  const KeyboardLayout layout = keyboard_layout_from_row(data->selected);
  if (!prv_is_available(data, layout)) {
    return;
  }
  shell_prefs_set_keyboard_layout(layout);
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
  data->draw_state = DrawNone;
  title_box_dismiss(&data->info);
  if (data->choosing) {
    prv_choose(data);
    return;
  }
  if (data->variants) {
    char c[5];
    prv_get_variant(data, data->variant, c);
    data->variants = nullptr;
    prv_type_key(data, c);
    prv_changed(data);
    return;
  }
  const Key key = prv_get_key(data, data->selected);
  if (key.action == KeyActionType && key.c == KEY_DELETE) {
    prv_delete(data);
    prv_changed(data);
    return;
  }
  if (key.action != KeyActionType) {
    data->tap_key = 0;
  }
  switch (key.action) {
    case KeyActionOk: {
      const bool is_whole = prv_end_word(data);
      data->period = false;
      size_t len = strlen(data->text);
      while (len > 0 && data->text[len - 1] == ' ') {
        data->text[--len] = '\0';
      }
      if (is_whole && len > 0 && data->done(data->text, data->context)) {
        window_stack_remove(&data->window, true /* animated */);
        return;
      }
      graphics_input_haptic(GraphicsHaptic_Thud);
      break;
    }
    case KeyActionGlobe:
      prv_choose_keyboard(data);
      break;
    case KeyActionPage:
      if (data->page == 1) {
        if (data->period) {
          // The period is kept
          data->period = false;
          prv_type(data, " ");
          data->auto_space = true;
        }
        prv_set_page(data, 0);
      } else if (prv_end_word(data)) {
        prv_open_symbols(data);
      }
      break;
    case KeyActionDictate:
      if (prv_end_word(data)) {
        data->undo = UndoNone;
        data->period = false;
        prv_dictate(data);
      }
      break;
    case KeyActionSpace:
      prv_type_space(data);
      break;
    case KeyActionNext:
      prv_next_word(data);
      prv_changed(data);
      return;
    case KeyActionType:
      if (data->page == 0 && prv_is_t9()) {
        prv_type_t9(data, key.c);
        prv_changed(data);
        return;
      }
      if (key.c == KEY_CAPS) {
        data->caps = (uint8_t)((data->caps + 1) % CapsCount);
        break;
      }
      // First, as it may come before a capital
      prv_leave_drawn(data);
      char label[5];
      prv_key_label(data, &key, label);
      prv_type_key(data, label);
      break;
  }
  prv_find_words(data, false);
  prv_changed(data);
}

static void prv_move(TextEntryData *data, int step) {
  uint8_t *selected = data->variants ? &data->variant : &data->selected;
  const int count = prv_num_items(data);
  do {
    *selected = (uint8_t)((*selected + count + step) % count);
  } while (data->choosing && !prv_is_available(data, keyboard_layout_from_row(*selected)));
  prv_changed(data);
}

//! What the letters of a T9 key and the digit are held for
static const char *prv_get_t9_variants(TextEntryData *data, char key) {
  char *out = data->t9_variants;
  const char *const end = &data->t9_variants[sizeof(data->t9_variants) - 2];
  const char *const letters = s_t9_letters[key - '2'];
  for (const char *c = &letters[1]; *c; c++) {
    *out++ = *c;
  }
  for (const char *c = letters; *c; c++) {
    for (size_t i = 0; i < PBL_ARRAY_SIZE(s_variants); i++) {
      const size_t size = strlen(s_variants[i].variants);
      if (s_variants[i].c == *c && out + size < end) {
        memcpy(out, s_variants[i].variants, size);
        out += size;
      }
    }
  }
  *out++ = key;
  *out = '\0';
  return data->t9_variants;
}

static const char *prv_find_variants(TextEntryData *data, const Key *key) {
  if (key->action != KeyActionType) {
    return nullptr;
  }
  if (data->page == 0 && key->c >= '2' && key->c <= '9') {
    return prv_get_t9_variants(data, key->c);
  }
  for (size_t i = 0; i < PBL_ARRAY_SIZE(s_variants); i++) {
    if (s_variants[i].c == key->c) {
      return s_variants[i].variants;
    }
  }
  return nullptr;
}

//! Show all of the text over the keyboard, which only has its end
static void prv_read_text(TextEntryData *data) {
  Tail tail;
  prv_get_tail(data, &tail);
  const size_t len = tail.count[0] ? tail.text_len : strlen(data->text);
  /// Title of the popup with the whole message that is being typed
  const char *title = data->message ? pbl_i18n_get("Review message", data) : data->title;
  if (!popup_text_push(data->window.parent_window_stack, title, data->text, len, tail.word)) {
    graphics_input_haptic(GraphicsHaptic_Thud);
  }
}

static bool prv_has_text(const TextEntryData *data) {
  return data->text[0] || data->keys[0] || data->drawn;
}

//! Offer the variants of the selected key, or the words. A key without any is pressed.
static void prv_hold(TextEntryData *data) {
  title_box_dismiss(&data->info);
  if (!data->choosing && !data->variants) {
    const Key key = prv_get_key(data, data->selected);
    if ((key.action == KeyActionSpace || key.action == KeyActionNext) && prv_list_words(data)) {
      graphics_input_haptic(GraphicsHaptic_TouchTick);
      return;
    }
    if (key.action == KeyActionOk && prv_has_text(data)) {
      graphics_input_haptic(GraphicsHaptic_TouchTick);
      prv_read_text(data);
      return;
    }
    data->variants = prv_find_variants(data, &key);
    if (data->variants) {
      data->variant = 0;
      graphics_input_haptic(GraphicsHaptic_TouchTick);
      prv_changed(data);
      return;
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
  data->draw_state = DrawNone;
  title_box_dismiss(&data->info);
  if (data->variants) {
    data->variants = nullptr;
    prv_changed(data);
    return;
  }
  if (prv_back_deletes(data)) {
    prv_delete(data);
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

//! Where a finger presses a key. Fingers land low, so the last keys go down to the edge.
static GRect prv_get_touch_rect(const TextEntryData *data, Key key) {
  GRect rect = key.rect;
  if (key.action == KeyActionType && data->page == 0 && !prv_is_t9()) {
    // Nothing is next to these
    if (key.c == KEY_CAPS) {
      rect = grect_inset(rect, GEdgeInsets(0, 0, 0, -SIDE_KEY_TOUCH));
    } else if (key.c == KEY_DELETE) {
      rect = grect_inset(rect, GEdgeInsets(0, -SIDE_KEY_TOUCH, 0, 0));
    }
  }
#if PBL_ROUND
  const GSize size = data->layer.bounds.size;
  if (key.action == KeyActionOk) {
    return GRect((size.w - OK_TOUCH_W) / 2, OK_TOUCH_TOP, OK_TOUCH_W, size.h - OK_TOUCH_TOP);
  }
  if (key.action != KeyActionType) {
    rect.size.h = size.h - rect.origin.y;
  }
#endif
  return rect;
}

//! @return False if nothing is there
static bool prv_touch(TextEntryData *data, GPoint point, bool held) {
  if (data->variants) {
    for (int i = 0; i < prv_num_variants(data); i++) {
      const GRect rect = prv_variant_rect(data, i);
      if (grect_contains_point(&rect, &point)) {
        data->variant = (uint8_t)i;
        graphics_input_haptic(GraphicsHaptic_TouchTick);
        prv_press(data);
        return true;
      }
    }
    return false;
  }
  for (int i = 0; data->choosing && i < KeyboardLayoutCount; i++) {
    const GRect rect = prv_choice_rect(data, i);
    if (grect_contains_point(&rect, &point)) {
      if (!prv_is_available(data, keyboard_layout_from_row(i))) {
        graphics_input_haptic(GraphicsHaptic_Thud);
        return true;
      }
      data->selected = (uint8_t)i;
      graphics_input_haptic(GraphicsHaptic_TouchTick);
      prv_choose(data);
      return true;
    }
  }
  if (data->choosing) {
    return false;
  }
  if (point.y < popup_frame_get_content(&data->frame).origin.y) {
    graphics_input_haptic(GraphicsHaptic_TouchTick);
    const GRect word = grect_inset(data->word_rect, GEdgeInsets(-4, -8, -20, -8));
    const bool has_word = data->word_rect.size.w > 0;
    const bool on_word = has_word && (!data->is_cut || grect_contains_point(&word, &point));
    if (!(on_word && prv_list_words(data)) && prv_has_text(data)) {
      prv_read_text(data);
    }
    return true;
  }
  // OK is the last one, over the keys above it
  for (int key = prv_num_keys(data) - 1; key >= 0; key--) {
    const GRect rect = prv_get_touch_rect(data, prv_get_key(data, key));
    if (grect_contains_point(&rect, &point)) {
      data->selected = (uint8_t)key;
      if (held) {
        prv_hold(data);
        return true;
      }
      if (prv_get_key(data, key).action != KeyActionNext) {
        // That one tells what it did, and a vibration can't replace another
        graphics_input_haptic(GraphicsHaptic_TouchTick);
      }
      data->touch = point;
      prv_press(data);
      data->touch = TOUCH_NONE;
      return true;
    }
  }
  return false;
}

//! Get where a finger was meant to land. A touch below the header stays there.
static GPoint prv_get_meant(const TextEntryData *data, GPoint point) {
  static const int8_t s_offsets[KeyboardOffsetCount] = {
    [KeyboardOffsetLotHigher] = -10, [KeyboardOffsetHigher] = -6, [KeyboardOffsetBitHigher] = -3,
    [KeyboardOffsetBitLower] = 3,    [KeyboardOffsetLower] = 6,   [KeyboardOffsetLotLower] = 10,
  };
  const int16_t header_bottom = popup_frame_get_content(&data->frame).origin.y;
  const int16_t top = point.y >= header_bottom ? header_bottom : 0;
  const int16_t y = point.y + s_offsets[shell_prefs_get_keyboard_offset()];
  return GPoint(point.x, PBL_CLAMP(y, top, data->layer.bounds.size.h - 1));
}

//! Touch what was meant, or else what is right under the finger
static void prv_touch_meant(TextEntryData *data, GPoint point, bool held) {
  if (!prv_touch(data, prv_get_meant(data, point), held)) {
    prv_touch(data, point, held);
  }
}

static void prv_tap(GPoint point, void *context) {
  prv_touch_meant(context, point, false);
}

static void prv_long_press(GPoint point, void *context) {
  prv_touch_meant(context, point, true);
}

//! End the word before the one that a finger draws
static bool prv_start_drawn(TextEntryData *data) {
  if (data->draw_state != DrawNone) {
    return data->draw_state == DrawReady;
  }
  size_t len = strlen(data->text);
  const bool joins = !data->replace && len > 0 && strchr("'-(\"", data->text[len - 1]);
  if (!joins && !prv_end_word(data)) {
    data->draw_state = DrawFailed;
    return false;
  }
  if (data->replace) {
    data->text[0] = '\0';
    data->replace = false;
  }
  data->undo = UndoNone;
  len = strlen(data->text);
  if (len > 0 && !joins && data->text[len - 1] != ' ') {
    prv_type(data, " ");
  }
  data->drawn = false;
  data->drawn_caps = data->caps == CapsLock ? CapsLock : prv_is_upper(data) ? CapsSwap : CapsAuto;
  data->shown = 0;
  data->keep_word = false;
  data->auto_space = false;
  data->draw_state = DrawReady;
  return true;
}

static void prv_find_drawn(TextEntryData *data, bool complete) {
  const WordKeys keys = prv_get_word_keys(data);
  words_trace(prv_packs(data), &keys, data->path, data->num_points, complete, data->matches);
  data->drawn = data->matches->count > 0;
}

//! Put the word that a finger drew after the text, until a space or the next word
static void prv_type_drawn(TextEntryData *data) {
  if (!prv_start_drawn(data)) {
    return;
  }
  prv_find_drawn(data, false);
  if (!data->drawn) {
    prv_find_words(data, false);
    graphics_input_haptic(GraphicsHaptic_Thud);
    return;
  }
  if (data->caps == CapsSwap) {
    data->caps = CapsAuto;
  }
  graphics_input_haptic(GraphicsHaptic_TouchTick);
}

//! Show the best guess of the word while the finger still draws it
static void prv_guess(void *context) {
  TextEntryData *data = context;
  data->guess_timer = nullptr;
  if (!data->tracing || data->popup || !prv_start_drawn(data)) {
    return;
  }
  const uint64_t start = pbl_uptime_ms();
  prv_find_drawn(data, true);
  data->guess_ms = (uint32_t)(pbl_uptime_ms() - start);
  data->path_changed = false;
  prv_changed(data);
}

static void prv_plan_guess(TextEntryData *data) {
  if (data->path_changed && !data->guess_timer) {
    const uint32_t wait = PBL_MAX(GUESS_MIN_MS, GUESS_WAIT * data->guess_ms);
    data->guess_timer = app_timer_register(wait, prv_guess, data);
  }
}

static void prv_stop_guesses(TextEntryData *data) {
  if (data->guess_timer) {
    app_timer_cancel(data->guess_timer);
    data->guess_timer = nullptr;
  }
}

static void prv_add_point(TextEntryData *data, GPoint point) {
  if (data->num_points > 0) {
    const WordPoint last = data->path[data->num_points - 1];
    if (PBL_ABS(point.x - last.x) + PBL_ABS(point.y - last.y) < TRACE_SPACING_PX) {
      return;
    }
  }
  if (data->num_points == TRACE_MAX_POINTS) {
    for (uint8_t i = 1; i < TRACE_MAX_POINTS / 2; i++) {
      data->path[i] = data->path[2 * i];
    }
    data->num_points = TRACE_MAX_POINTS / 2;
  }
  data->path[data->num_points++] = (WordPoint){point.x, point.y};
  data->path_changed = true;
}

static bool prv_is_on_letter(const TextEntryData *data, GPoint point) {
  for (int i = 0; i < prv_num_grid_keys(0); i++) {
    const Key key = prv_get_key(data, i);
    if (prv_is_letter_key(&key) && grect_contains_point(&key.rect, &point)) {
      return true;
    }
  }
  return false;
}

static bool prv_trace_can_start(GPoint point, void *context) {
  TextEntryData *data = context;
  data->tracing = false;
  data->num_points = 0;
  data->draw_state = DrawNone;
  prv_stop_guesses(data);
  if (!data->matches || !shell_prefs_get_keyboard_swipe() || prv_is_t9() || data->page != 0 ||
      data->variants || data->choosing || data->popup) {
    return false;
  }
  const GPoint meant = prv_get_meant(data, point);
  if (!prv_is_on_letter(data, meant) && !prv_is_on_letter(data, point)) {
    return false;
  }
  prv_add_point(data, meant);
  return prv_packs(data) != nullptr;
}

static void prv_trace(GPoint point, bool lifted, void *context) {
  TextEntryData *data = context;
  const GPoint meant = prv_get_meant(data, point);
  prv_add_point(data, meant);
  const WordPoint first = data->path[0];
  if (PBL_ABS(meant.x - first.x) > TRACE_MIN_PX || PBL_ABS(meant.y - first.y) > TRACE_MIN_PX) {
    data->tracing = true;
    title_box_dismiss(&data->info);
  }
  if (lifted) {
    prv_stop_guesses(data);
    if (data->tracing) {
      data->tracing = false;
      prv_type_drawn(data);
      prv_changed(data);
    } else {
      prv_touch_meant(data, point, false);
    }
    return;
  }
  if (data->tracing) {
    prv_plan_guess(data);
  }
  const uint64_t now = pbl_uptime_ms();
  if (data->tracing && now - data->trace_drawn_ms >= TRACE_REDRAW_MS) {
    data->trace_drawn_ms = now;
    layer_mark_dirty(&data->layer);
  }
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
  popup_frame_set_thin_border(&data->frame);
  layer_add_child(root, &data->frame.back);
  layer_init(&data->layer, &root->bounds);
  layer_set_update_proc(&data->layer, prv_update_proc);
  layer_add_child(root, &data->layer);
  layer_add_child(root, &data->frame.front);
  data->tap_area = (TapArea){
    .tap = prv_tap,
    .long_press = prv_long_press,
    .swipe = prv_swipe,
    .trace_can_start = prv_trace_can_start,
    .trace = prv_trace,
    .context = data,
  };
  tap_area_init(&data->tap_area, &data->layer);
  title_box_init(&data->info, root);
  data->info.center_y = popup_frame_get_content(&data->frame).origin.y + INFO_BELOW_LINE;
  prv_set_back_deletes(true);
}

static void prv_unload(Window *window) {
  TextEntryData *data = window_get_user_data(window);
  prv_set_back_deletes(false);
  tap_area_deinit(&data->tap_area);
  prv_stop_guesses(data);
  title_box_deinit(&data->info);
  words_unload(data->packs);
  data->packs = nullptr;
  if (data->dictation) {
    dictation_session_destroy(data->dictation);
  }
  layer_deinit(&data->layer);
  popup_frame_deinit(&data->frame);
  if (data->closed) {
    data->closed(data->context);
  }
  pbl_i18n_free_all(data);
  if (data->popup) {
    // It still has the words
    data->unloaded = true;
    return;
  }
  applib_free(data->matches);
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
  popup_frame_init(&data->frame, &root->bounds, NO_INPUT_HEADER_H, data->title, nullptr);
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
    data->touch = TOUCH_NONE;
  }
  return data;
}

static void prv_push_keyboard(TextEntryData *data, WindowStack *stack) {
  data->has_words = words_are_installed();
  if (data->has_words) {
    data->matches = applib_zalloc_try(sizeof(*data->matches));
  }
  data->choosing = !shell_prefs_is_keyboard_layout_chosen();
  if (!prv_is_available(data, shell_prefs_get_keyboard_layout())) {
    // Its words were removed
    shell_prefs_set_keyboard_layout(KeyboardLayoutAlphabetical);
    data->choosing = true;
  }
  data->selected = data->choosing ? keyboard_layout_to_row(shell_prefs_get_keyboard_layout())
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
  window_stack_remove(entry->popup, false /* animated */);
  window_stack_remove(&entry->window, true /* animated */);
}
