/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <string.h>

#include <pbl/fs/fs.h>
#include <pbl/fs/pfs.h>
#include <pbl/kernel/compiler.h>
#include <pbl/kernel/malloc.h>
#include <pbl/util/math.h>

#include <pebble/resource/language_pack.h>
#include <pebble/resource/resource_storage_impl.h>
#include <pebble/services/words.h>

#define WORDS_ENTRY   32
#define WORDS_VERSION 1
#define NO_WORD       0xffff
#define MAX_CHARS     256
#define MAX_LETTERS   64
#define BUFFER_SIZE   256

//! Bonus of a word without more letters than typed
#define SCORE_COMPLETE       256
#define SCORE_COMPLETE_SHORT 40

typedef struct PBL_PACKED {
  char magic[4];
  uint8_t version;
  uint8_t header_size;
  uint8_t words_per_block;
  uint8_t reserved;
  char locale[8];
  char name[32];
  uint32_t size;
  uint32_t crc;
  uint16_t num_words;
  uint16_t num_blocks;
  uint8_t max_bytes;
  uint8_t max_digits;
  uint8_t per_row;
  uint8_t digit_depth;
  uint8_t letter_depth;
  uint8_t reserved2;
  uint16_t num_chars;
  uint32_t chars_at;
  uint32_t index_at;
  uint32_t rows_at;
  uint32_t words_at;
  uint32_t words_size;
} WordsHeader;

static_assert(sizeof(WordsHeader) == 88);

typedef struct PBL_PACKED {
  uint16_t code;
  char letters[2];
} CharEntry;

//! A word of the file, as it was read
typedef struct {
  char text[256];
  uint8_t size;
  uint8_t freq;
  char letters[MAX_LETTERS + 1];
  char digits[MAX_LETTERS + 1];
} Word;

typedef struct {
  struct pbl_fs_file file;
  uint32_t start; //!< of the word file in the pack
  WordsHeader header;
  CharEntry chars[MAX_CHARS];

  // Reading words in a row
  uint32_t at;        //!< from the start of the words
  uint32_t buffer_at; //!< what the buffer starts with
  uint16_t buffer_size;
  uint8_t buffer[BUFFER_SIZE];
  Word word;
} Reader;

typedef struct {
  const char *typed;
  size_t typed_len;
  bool is_digits;
  bool several_exact;
  char letters[MAX_LETTERS + 1]; //!< of what was typed, if not digits
  char digits[MAX_LETTERS + 1];
  WordMatches *matches;
} Search;

static bool prv_read(Reader *reader, uint32_t at, void *data, size_t size) {
  return pbl_fs_seek(&reader->file, (off_t)at, PBL_FS_SEEK_SET) >= 0 &&
         pbl_fs_read(&reader->file, data, size) == (ssize_t)size;
}

static bool prv_fits(const WordsHeader *header, uint32_t at, uint32_t size) {
  return at <= header->size && size <= header->size - at;
}

static uint32_t prv_num_rows(uint32_t base, uint8_t depth) {
  uint32_t count = 0;
  uint32_t level = 1;
  for (uint8_t i = 0; i < depth; i++) {
    level *= base;
    count += level;
  }
  return count;
}

static bool prv_is_valid(const WordsHeader *header, uint32_t entry_size) {
  return memcmp(header->magic, "PBWL", 4) == 0 && header->version == WORDS_VERSION &&
         header->header_size == sizeof(*header) && header->size == entry_size &&
         header->words_per_block > 0 && header->num_words > 0 &&
         header->num_blocks ==
             (header->num_words + header->words_per_block - 1) / header->words_per_block &&
         header->num_chars <= MAX_CHARS && header->digit_depth <= 5 && header->letter_depth <= 3 &&
         prv_fits(header, header->chars_at, header->num_chars * sizeof(CharEntry)) &&
         prv_fits(header, header->index_at, header->num_blocks * sizeof(uint32_t)) &&
         prv_fits(header, header->rows_at,
                  (prv_num_rows(8, header->digit_depth) + prv_num_rows(26, header->letter_depth)) *
                      header->per_row * sizeof(uint16_t)) &&
         prv_fits(header, header->words_at, header->words_size);
}

//! Open the word file of a pack. It has to be closed if this returns true.
static bool prv_open(Reader *reader, uint8_t slot) {
  if (pbl_fs_open(&reader->file, language_pack_filename(slot),
                  PBL_FS_O_READ | PBL_FS_O_PFS_SKIP_HDR_CRC_CHECK | PBL_FS_O_PFS_USE_PAGE_CACHE) !=
      0) {
    return false;
  }
  ResTableEntry entry;
  const uint32_t pack_size = (uint32_t)pbl_fs_size(&reader->file);
  if (prv_read(reader, MANIFEST_SIZE + (WORDS_ENTRY - 1) * TABLE_ENTRY_SIZE, &entry,
               sizeof(entry)) &&
      entry.resource_id == WORDS_ENTRY && pack_size > RESOURCE_STORE_METADATA_BYTES &&
      entry.offset <= pack_size - RESOURCE_STORE_METADATA_BYTES &&
      entry.length <= pack_size - RESOURCE_STORE_METADATA_BYTES - entry.offset) {
    reader->start = RESOURCE_STORE_METADATA_BYTES + entry.offset;
    if (prv_read(reader, reader->start, &reader->header, sizeof(reader->header)) &&
        prv_is_valid(&reader->header, entry.length)) {
      return true;
    }
  }
  pbl_fs_close(&reader->file);
  return false;
}

static void prv_close(Reader *reader) {
  pbl_fs_close(&reader->file);
}

//! @return The character at the start of a text, or 0 if it has more than 16 bits or is broken
static uint16_t prv_next_char(const char **text) {
  const uint8_t *c = (const uint8_t *)*text;
  int more = c[0] < 0x80 ? 0 : c[0] < 0xe0 ? 1 : c[0] < 0xf0 ? 2 : 3;
  uint32_t code = more == 0 ? c[0] : c[0] & (0x3fu >> more);
  c++;
  for (; more > 0; more--, c++) {
    if ((*c & 0xc0) != 0x80) {
      code = 0;
      break;
    }
    code = (code << 6) | (*c & 0x3f);
  }
  *text = (const char *)c;
  return code <= UINT16_MAX ? (uint16_t)code : 0;
}

static const CharEntry *prv_find_char(const Reader *reader, uint16_t code) {
  int low = 0;
  int high = reader->header.num_chars - 1;
  while (low <= high) {
    const int mid = (low + high) / 2;
    if (reader->chars[mid].code == code) {
      return &reader->chars[mid];
    }
    if (reader->chars[mid].code < code) {
      low = mid + 1;
    } else {
      high = mid - 1;
    }
  }
  return nullptr;
}

static char prv_digit(char letter) {
  static const char s_digits[] = "22233344455566677778889999";
  return s_digits[letter - 'a'];
}

//! Get the plain letters and the T9 digits of a text
//! @return False if it has a character that the file does not know
static bool prv_fold(const Reader *reader, const char *text, char letters[MAX_LETTERS + 1],
                     char digits[MAX_LETTERS + 1]) {
  size_t len = 0;
  bool known = true;
  while (*text) {
    uint16_t code = prv_next_char(&text);
    char plain[2] = {};
    if (code < 0x80 && ((code | 0x20) >= 'a' && (code | 0x20) <= 'z')) {
      plain[0] = (char)(code | 0x20);
    } else {
      const CharEntry *entry = prv_find_char(reader, code);
      if (!entry && code >= 0xc0 && code <= 0xde) {
        // A capital that only the small letter is in the file of
        entry = prv_find_char(reader, code + 0x20);
      }
      if (entry) {
        memcpy(plain, entry->letters, sizeof(plain));
      } else {
        known = false;
      }
    }
    for (size_t i = 0; i < sizeof(plain); i++) {
      if (plain[i] >= 'a' && plain[i] <= 'z' && len < MAX_LETTERS) {
        letters[len] = plain[i];
        digits[len++] = prv_digit(plain[i]);
      }
    }
  }
  letters[len] = '\0';
  digits[len] = '\0';
  return known;
}

static bool prv_take(Reader *reader, void *data, size_t size) {
  uint8_t *out = data;
  if (size > reader->header.words_size - reader->at) {
    return false;
  }
  while (size > 0) {
    if (reader->at < reader->buffer_at || reader->at >= reader->buffer_at + reader->buffer_size) {
      reader->buffer_at = reader->at;
      reader->buffer_size = (uint16_t)PBL_MIN(BUFFER_SIZE, reader->header.words_size - reader->at);
      if (!prv_read(reader, reader->start + reader->header.words_at + reader->at, reader->buffer,
                    reader->buffer_size)) {
        reader->buffer_size = 0;
        return false;
      }
    }
    const uint32_t offset = reader->at - reader->buffer_at;
    const size_t part = PBL_MIN(size, reader->buffer_size - offset);
    memcpy(out, &reader->buffer[offset], part);
    out += part;
    size -= part;
    reader->at += part;
  }
  return true;
}

//! Read the next word, which continues from the one before
static bool prv_next_word(Reader *reader) {
  uint8_t head[3];
  Word *word = &reader->word;
  if (!prv_take(reader, head, sizeof(head)) || head[0] > word->size || head[0] + head[1] > 255 ||
      !prv_take(reader, &word->text[head[0]], head[1])) {
    return false;
  }
  word->size = head[0] + head[1];
  word->text[word->size] = '\0';
  word->freq = head[2];
  prv_fold(reader, word->text, word->letters, word->digits);
  return true;
}

static bool prv_go_to_block(Reader *reader, uint32_t block) {
  uint32_t at;
  if (block >= reader->header.num_blocks ||
      !prv_read(reader, reader->start + reader->header.index_at + block * sizeof(at), &at,
                sizeof(at)) ||
      at >= reader->header.words_size) {
    return false;
  }
  reader->at = at;
  reader->word.size = 0;
  return true;
}

static bool prv_is_match(const Search *search, const Word *word) {
  return search->is_digits ? strncmp(word->digits, search->typed, search->typed_len) == 0
                           : strncmp(word->letters, search->letters, strlen(search->letters)) == 0;
}

//! Letters in capitals, more than one character
static bool prv_is_acronym(const char *text) {
  const char *next = text;
  prv_next_char(&next);
  if (!*next) {
    return false;
  }
  while (*text) {
    const uint16_t code = prv_next_char(&text);
    if ((code >= 'a' && code <= 'z') || (code >= 0xdf && code <= 0xff)) {
      return false;
    }
  }
  return true;
}

static uint16_t prv_score(const Search *search, const Word *word) {
  const size_t typed = strlen(search->digits);
  if (strlen(word->digits) != typed) {
    return word->freq;
  }
  if (typed > 2) {
    return word->freq + SCORE_COMPLETE;
  }
  return word->freq + (prv_is_acronym(word->text) ? 0 : SCORE_COMPLETE_SHORT);
}

//! Put a match in its place. One that is there already, from another file, keeps the best score.
static void prv_add(Search *search, const Word *word) {
  if (word->size >= WORDS_SIZE) {
    return;
  }
  WordMatches *matches = search->matches;
  const uint16_t score = prv_score(search, word);
  for (int i = 0; i < matches->count; i++) {
    if (strcmp(matches->list[i].text, word->text) == 0) {
      if (matches->list[i].score >= score) {
        return;
      }
      matches->count--;
      matches->total--;
      memmove(&matches->list[i], &matches->list[i + 1],
              (size_t)(matches->count - i) * sizeof(WordMatch));
      break;
    }
  }
  matches->total = (uint8_t)PBL_MIN(matches->total + 1, WORDS_MAX);
  int at = matches->count;
  while (at > 0 && matches->list[at - 1].score < score) {
    at--;
  }
  if (at == WORDS_MAX) {
    return;
  }
  matches->count = (uint8_t)PBL_MIN(matches->count + 1, WORDS_MAX);
  memmove(&matches->list[at + 1], &matches->list[at],
          (size_t)(matches->count - 1 - at) * sizeof(WordMatch));
  matches->list[at].score = score;
  strcpy(matches->list[at].text, word->text);
}

static void prv_check_exact(Search *search, const Word *word) {
  char *exact = search->matches->exact;
  if (search->is_digits || search->several_exact || strcmp(word->letters, search->letters) != 0 ||
      strcmp(exact, word->text) == 0) {
    return;
  }
  if (exact[0] || word->size >= WORDS_SIZE) {
    search->several_exact = true;
    exact[0] = '\0';
  } else {
    strcpy(exact, word->text);
  }
}

//! Go through the words that match
//! @param enough Stop at WORDS_MAX
static void prv_scan(Reader *reader, Search *search, bool enough) {
  // The first block that does not start before the digits
  uint32_t low = 0;
  uint32_t high = reader->header.num_blocks;
  while (low < high) {
    const uint32_t mid = (low + high) / 2;
    if (!prv_go_to_block(reader, mid) || !prv_next_word(reader)) {
      return;
    }
    if (strcmp(reader->word.digits, search->digits) < 0) {
      low = mid + 1;
    } else {
      high = mid;
    }
  }
  const uint32_t block = low > 0 ? low - 1 : 0;
  if (!prv_go_to_block(reader, block)) {
    return;
  }
  const size_t digits_len = strlen(search->digits);
  for (uint32_t i = block * reader->header.words_per_block; i < reader->header.num_words; i++) {
    if (i % reader->header.words_per_block == 0) {
      // Nothing is shared with the block before
      reader->word.size = 0;
    }
    if (!prv_next_word(reader)) {
      return;
    }
    const int order = strncmp(reader->word.digits, search->digits, digits_len);
    if (order > 0) {
      return;
    }
    if (order == 0 && prv_is_match(search, &reader->word)) {
      prv_check_exact(search, &reader->word);
      prv_add(search, &reader->word);
      if (enough && search->matches->total == WORDS_MAX) {
        return;
      }
    }
  }
}

//! Add the best words of the file for a short start, which it lists
static void prv_add_best(Reader *reader, Search *search) {
  const WordsHeader *header = &reader->header;
  const char *typed = search->is_digits ? search->digits : search->letters;
  const uint32_t base = search->is_digits ? 8 : 26;
  const char first = search->is_digits ? '2' : 'a';
  const uint8_t len = (uint8_t)strlen(typed);
  uint32_t row = 0;
  for (uint8_t i = 0; i < len; i++) {
    row = row * base + (uint32_t)(typed[i] - first);
  }
  row += prv_num_rows(base, len - 1);
  if (!search->is_digits) {
    row += prv_num_rows(8, header->digit_depth);
  }
  for (uint8_t i = 0; i < header->per_row; i++) {
    uint16_t number;
    if (!prv_read(reader,
                  reader->start + header->rows_at + (row * header->per_row + i) * sizeof(number),
                  &number, sizeof(number)) ||
        number == NO_WORD || !prv_go_to_block(reader, number / header->words_per_block)) {
      return;
    }
    for (uint8_t skip = number % header->words_per_block + 1; skip > 0; skip--) {
      if (!prv_next_word(reader)) {
        return;
      }
    }
    if (prv_is_match(search, &reader->word)) {
      prv_add(search, &reader->word);
    }
  }
}

//! Open the word file of a pack for a search
static bool prv_open_for(Reader *reader, uint8_t slot, Search *search) {
  if (!prv_open(reader, slot)) {
    return false;
  }
  reader->buffer_size = 0;
  if (!prv_read(reader, reader->start + reader->header.chars_at, reader->chars,
                reader->header.num_chars * sizeof(CharEntry))) {
    prv_close(reader);
    return false;
  }
  if (search->is_digits) {
    strcpy(search->digits, search->typed);
  } else if (!prv_fold(reader, search->typed, search->letters, search->digits) ||
             !search->letters[0]) {
    prv_close(reader);
    return false;
  }
  return true;
}

static bool prv_has_best(const Reader *reader, const Search *search) {
  return strlen(search->digits) <=
         (search->is_digits ? reader->header.digit_depth : reader->header.letter_depth);
}

bool words_are_installed(void) {
  Reader *reader = pbl_malloc(sizeof(*reader));
  bool found = false;
  for (uint8_t slot = 0; reader && !found && slot < LANGUAGE_PACK_COUNT; slot++) {
    if (prv_open(reader, slot)) {
      prv_close(reader);
      found = true;
    }
  }
  pbl_free(reader);
  return found;
}

void words_search(const char *typed, bool all, WordMatches *matches) {
  matches->total = 0;
  matches->count = 0;
  matches->partial = false;
  matches->exact[0] = '\0';
  Search search = {
    .typed = typed,
    .typed_len = strlen(typed),
    .is_digits = typed[0] >= '2' && typed[0] <= '9',
    .matches = matches,
  };
  Reader *reader = pbl_malloc(sizeof(*reader));
  if (!reader || search.typed_len == 0 || search.typed_len >= WORDS_SIZE) {
    pbl_free(reader);
    return;
  }

  // Many words start with a few letters. Their number and the best ones are found without them all.
  bool quick = !all;
  for (uint8_t slot = 0; slot < LANGUAGE_PACK_COUNT; slot++) {
    if (prv_open_for(reader, slot, &search)) {
      quick = quick && prv_has_best(reader, &search);
      prv_scan(reader, &search, quick);
      prv_close(reader);
    }
  }
  if (quick && matches->total == WORDS_MAX) {
    matches->partial = true;
    matches->count = 0;
    for (uint8_t slot = 0; slot < LANGUAGE_PACK_COUNT; slot++) {
      if (prv_open_for(reader, slot, &search)) {
        prv_add_best(reader, &search);
        prv_close(reader);
      }
    }
    matches->total = WORDS_MAX;
  }
  pbl_free(reader);
}
