/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <string.h>

#include <pbl/fs/fs.h>
#include <pbl/fs/pfs.h>
#include <pbl/kernel/compiler.h>
#include <pbl/kernel/malloc.h>
#include <pbl/util/math.h>
#include <pbl/util/size.h>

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

static const CharEntry *prv_find_char(const CharEntry *chars, uint16_t num_chars, uint16_t code) {
  int low = 0;
  int high = num_chars - 1;
  while (low <= high) {
    const int mid = (low + high) / 2;
    if (chars[mid].code == code) {
      return &chars[mid];
    }
    if (chars[mid].code < code) {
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

//! Get the plain letters of the character at the start of a text
//! @return False if it is not in the file
static bool prv_fold_char(const CharEntry *chars, uint16_t num_chars, const char **text,
                          char plain[2]) {
  const uint16_t code = prv_next_char(text);
  plain[0] = '\0';
  plain[1] = '\0';
  if (code < 0x80 && ((code | 0x20) >= 'a' && (code | 0x20) <= 'z')) {
    plain[0] = (char)(code | 0x20);
    return true;
  }
  const CharEntry *entry = prv_find_char(chars, num_chars, code);
  if (!entry && code >= 0xc0 && code <= 0xde) {
    // A capital that only the small letter is in the file of
    entry = prv_find_char(chars, num_chars, code + 0x20);
  }
  if (entry) {
    memcpy(plain, entry->letters, 2);
  }
  return entry != nullptr;
}

//! Get the plain letters and the digits of a text
//! @return False if it has a character that the file does not know
static bool prv_fold(const Reader *reader, const char *text, char letters[MAX_LETTERS + 1],
                     char digits[MAX_LETTERS + 1]) {
  size_t len = 0;
  bool known = true;
  while (*text) {
    char plain[2];
    known = prv_fold_char(reader->chars, reader->header.num_chars, &text, plain) && known;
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
//! @return Where it is in the list, or NULL
static WordMatch *prv_insert(WordMatches *matches, const char *text, uint16_t score,
                             uint32_t corrected) {
  for (int i = 0; i < matches->count; i++) {
    if (strcmp(matches->list[i].text, text) == 0) {
      if (matches->list[i].score >= score) {
        return nullptr;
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
    return nullptr;
  }
  matches->count = (uint8_t)PBL_MIN(matches->count + 1, WORDS_MAX);
  memmove(&matches->list[at + 1], &matches->list[at],
          (size_t)(matches->count - 1 - at) * sizeof(WordMatch));
  matches->list[at].score = score;
  matches->list[at].corrected = corrected;
  matches->list[at].drawn = 0;
  strcpy(matches->list[at].text, text);
  return &matches->list[at];
}

static void prv_add(Search *search, const Word *word) {
  if (word->size < WORDS_SIZE) {
    prv_insert(search->matches, word->text, prv_score(search, word), 0);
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
  matches->typed_score = 0;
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

/////////////////////
// Searches through all the words that start close enough. Scores are in eighths of a natural
// logarithm.

//! Keeps scores above 0
#define SCORE_BASE 8000
//! The frequencies of the files have 13 steps for each
#define SCORE_FREQ(freq) ((int32_t)(freq) * 8 / 13)
//! Bonus of a word with the letters that were typed
#define SCORE_EXACT 36
//! For what was typed, as if it were a word. Long words that no file has are more often mistakes.
#define SCORE_UNKNOWN(letters) PBL_MAX(8, 44 - 4 * (letters))
//! Cost of a word longer than what was typed, and of each of its other letters
#define COST_LONGER      24
#define COST_MORE_LETTER 6
//! Much less likely than the best word, so not worth a place in the list
#define MAX_BEHIND 64
//! Cost of a letter that can't have been meant
#define COST_NEVER 255

//! Square of the distance from a key that costs one: fingers land about 1 mm around it
#define TOUCH_COST_PX2 15

//! Points that are compared along the way from the first letter to the last
#define TRACE_POINTS 24
//! Lengths of a trace have this many steps per pixel
#define TRACE_UNIT 16
//! How far it can start and end from the keys
#define TRACE_MAX_PX 32
//! Divides the sum of the squared distances, to get a cost
#define TRACE_COST_DIV  31744
#define TRACE_MAX_WORDS 20

//! Digits of the start of a word, 4 bits each
#define START_DIGITS 8
//! Words are read together up to this size
#define READ_SIZE 2048
//! Blocks are put together in this many groups at most, to keep less in memory
#define MAX_GROUPS 768

//! What tells which groups of blocks of a file to read
typedef struct {
  uint32_t *starts; //!< digits of the first word of each group
  uint16_t *sizes;  //!< of each group
  uint16_t num_groups;
  uint16_t blocks_per_group;
  WordsHeader header;
} Pack;

struct WordPacks {
  Pack packs[LANGUAGE_PACK_COUNT];
  Reader reader; //!< its word has letters from 0
  union {
    uint8_t data[READ_SIZE];
    uint32_t index[READ_SIZE / sizeof(uint32_t)];
  };

  // Of words_correct()
  uint8_t typed[WORDS_SIZE];
  uint8_t costs[WORDS_SIZE][26];      //!< of each letter in the place of a typed one
  uint8_t digit_costs[WORDS_SIZE][8]; //!< of the best letter of a digit

  // Of words_trace()
  uint16_t key_distances[26][26];
  WordPoint trace[TRACE_POINTS];
  const WordKeys *keys;
  uint32_t first; //!< letters it can start with, a bit for each
  uint32_t last;
  uint32_t first_digits;
  int32_t length;
};

typedef struct {
  WordPacks *packs;
  const Pack *pack;
  WordMatches *matches;
  int len; //!< letters typed
  int32_t max_cost;
  bool complete;
} Scan;

typedef bool (*CanSkip)(const Scan *scan, uint16_t group);
typedef void (*HandleWord)(const Scan *scan, const Word *word, int num_letters);

//! The next word of a block, with its plain letters
//! @return How many letters, or -1 if the file is broken
static int prv_next_in_memory(Reader *reader, const uint8_t **at, const uint8_t *end) {
  const uint8_t *data = *at;
  Word *word = &reader->word;
  if (end - data < 3) {
    return -1;
  }
  const uint32_t size = (uint32_t)data[0] + data[1];
  if (data[0] > word->size || size > 255 || end - data - 3 < data[1]) {
    return -1;
  }
  memcpy(&word->text[data[0]], &data[3], data[1]);
  word->text[size] = '\0';
  word->size = (uint8_t)size;
  word->freq = data[2];
  *at += 3 + data[1];

  int len = 0;
  for (const char *text = word->text; *text && len < MAX_LETTERS - 1;) {
    const uint8_t small = (uint8_t)(*text | 0x20) - 'a';
    if ((uint8_t)*text < 0x80) {
      text++;
      if (small < 26) {
        word->letters[len++] = (char)small;
      }
      continue;
    }
    char plain[2];
    prv_fold_char(reader->chars, reader->header.num_chars, &text, plain);
    for (size_t i = 0; i < sizeof(plain); i++) {
      if (plain[i] >= 'a' && plain[i] <= 'z') {
        word->letters[len++] = (char)(plain[i] - 'a');
      }
    }
  }
  return len;
}

static uint32_t prv_get_start(const Word *word, int num_letters) {
  uint32_t start = 0;
  for (int i = 0; i < START_DIGITS; i++) {
    start <<= 4;
    if (i < num_letters) {
      start |= (uint32_t)(prv_digit((char)(word->letters[i] + 'a')) - '0');
    }
  }
  return start;
}

static bool prv_open_pack(WordPacks *packs, uint8_t slot) {
  Reader *reader = &packs->reader;
  if (!prv_open(reader, slot)) {
    return false;
  }
  if (prv_read(reader, reader->start + reader->header.chars_at, reader->chars,
               reader->header.num_chars * sizeof(CharEntry))) {
    return true;
  }
  prv_close(reader);
  return false;
}

//! Go through the groups that can't be skipped
static void prv_scan_groups(const Scan *scan, CanSkip can_skip, HandleWord handle_word) {
  WordPacks *packs = scan->packs;
  Reader *reader = &packs->reader;
  const Pack *pack = scan->pack;
  uint32_t file_at = reader->start + pack->header.words_at;
  for (uint16_t group = 0; group < pack->num_groups;) {
    if (can_skip(scan, group)) {
      file_at += pack->sizes[group++];
      continue;
    }
    uint32_t size = pack->sizes[group++];
    while (group < pack->num_groups && size + pack->sizes[group] <= READ_SIZE &&
           !can_skip(scan, group)) {
      size += pack->sizes[group++];
    }
    // Only the start of a group that is too large
    const uint32_t read_size = PBL_MIN(size, READ_SIZE);
    if (!prv_read(reader, file_at, packs->data, read_size)) {
      return;
    }
    file_at += size;
    const uint8_t *at = packs->data;
    reader->word.size = 0;
    for (;;) {
      const int len = prv_next_in_memory(reader, &at, &packs->data[read_size]);
      if (len < 0) {
        break;
      }
      handle_word(scan, &reader->word, len);
    }
  }
}

static bool prv_load_sizes(WordPacks *packs, Pack *pack) {
  const WordsHeader *header = &pack->header;
  const uint32_t per_read = PBL_ARRAY_SIZE(packs->index);
  uint32_t before = 0;
  for (uint32_t block = 0; block < header->num_blocks; block++) {
    if (block % per_read == 0 &&
        !prv_read(&packs->reader, packs->reader.start + header->index_at + block * sizeof(uint32_t),
                  packs->index, PBL_MIN(per_read, header->num_blocks - block) * sizeof(uint32_t))) {
      return false;
    }
    if (block % pack->blocks_per_group != 0) {
      continue;
    }
    const uint32_t at = packs->index[block % per_read];
    if (at < before || at - before > UINT16_MAX || (block == 0 && at != 0)) {
      return false;
    }
    if (block > 0) {
      pack->sizes[block / pack->blocks_per_group - 1] = (uint16_t)(at - before);
    }
    before = at;
  }
  if (before > header->words_size || header->words_size - before > UINT16_MAX) {
    return false;
  }
  pack->sizes[pack->num_groups - 1] = (uint16_t)(header->words_size - before);
  return true;
}

static bool prv_load_starts(WordPacks *packs, Pack *pack) {
  Reader *reader = &packs->reader;
  const WordsHeader *header = &pack->header;
  uint32_t data_at = 0;
  uint32_t data_size = 0;
  uint32_t group_at = 0;
  for (uint16_t group = 0; group < pack->num_groups; group++) {
    // Only the first word of each
    const uint32_t size = PBL_MIN(pack->sizes[group], 3 + 255);
    if (group_at + size > data_at + data_size) {
      data_at = group_at;
      data_size = PBL_MIN(READ_SIZE, header->words_size - group_at);
      if (!prv_read(reader, reader->start + header->words_at + data_at, packs->data, data_size)) {
        return false;
      }
    }
    const uint8_t *at = &packs->data[group_at - data_at];
    reader->word.size = 0;
    const int len = prv_next_in_memory(reader, &at, at + size);
    if (len < 0) {
      return false;
    }
    pack->starts[group] = prv_get_start(&reader->word, len);
    group_at += pack->sizes[group];
  }
  return true;
}

static bool prv_load_pack(WordPacks *packs, Pack *pack) {
  pack->header = packs->reader.header;
  pack->blocks_per_group = (uint16_t)PBL_DIV_ROUND_UP(pack->header.num_blocks, MAX_GROUPS);
  pack->num_groups = (uint16_t)PBL_DIV_ROUND_UP(pack->header.num_blocks, pack->blocks_per_group);
  pack->starts = pbl_malloc(pack->num_groups * (sizeof(uint32_t) + sizeof(uint16_t)));
  if (!pack->starts) {
    return false;
  }
  pack->sizes = (uint16_t *)&pack->starts[pack->num_groups];
  if (!prv_load_sizes(packs, pack) || !prv_load_starts(packs, pack)) {
    pbl_free(pack->starts);
    pack->starts = nullptr;
  }
  return pack->starts;
}

//! Open the file of a pack that was loaded, if it is still the same
static bool prv_open_loaded(WordPacks *packs, uint8_t slot) {
  const Pack *pack = &packs->packs[slot];
  if (!pack->starts || !prv_open_pack(packs, slot)) {
    return false;
  }
  if (memcmp(&pack->header, &packs->reader.header, sizeof(pack->header)) != 0) {
    prv_close(&packs->reader);
    return false;
  }
  return true;
}

WordPacks *words_load(void) {
  WordPacks *packs = pbl_zalloc(sizeof(*packs));
  if (!packs) {
    return nullptr;
  }
  bool found = false;
  for (uint8_t slot = 0; slot < LANGUAGE_PACK_COUNT; slot++) {
    if (prv_open_pack(packs, slot)) {
      found = prv_load_pack(packs, &packs->packs[slot]) || found;
      prv_close(&packs->reader);
    }
  }
  if (!found) {
    pbl_free(packs);
    return nullptr;
  }
  return packs;
}

void words_unload(WordPacks *packs) {
  if (!packs) {
    return;
  }
  for (uint8_t slot = 0; slot < LANGUAGE_PACK_COUNT; slot++) {
    pbl_free(packs->packs[slot].starts);
  }
  pbl_free(packs);
}

static void prv_clear(WordMatches *matches) {
  matches->total = 0;
  matches->count = 0;
  matches->partial = false;
  matches->typed_score = 0;
}

static WordMatch *prv_insert_scored(WordMatches *matches, const Word *word, int32_t score,
                                    uint32_t corrected) {
  if (word->size >= WORDS_SIZE || score <= 0 ||
      (matches->count == WORDS_MAX && score <= matches->list[WORDS_MAX - 1].score)) {
    return nullptr;
  }
  return prv_insert(matches, word->text, (uint16_t)score, corrected);
}

//! Get how much each letter costs in the place of each typed one
//! @return How many letters were typed, or 0 if the file does not know a character
static int prv_get_costs(WordPacks *packs, const WordKeys *keys, const char *typed,
                         const WordPoint *touches) {
  const Reader *reader = &packs->reader;
  int len = 0;
  for (const char *c = typed; *c;) {
    const WordPoint touch = touches[c - typed];
    char plain[2];
    if (!prv_fold_char(reader->chars, reader->header.num_chars, &c, plain)) {
      return 0;
    }
    for (size_t i = 0; i < sizeof(plain) && plain[i] && len < WORDS_SIZE; i++, len++) {
      packs->typed[len] = (uint8_t)(plain[i] - 'a');
      memset(packs->digit_costs[len], COST_NEVER, sizeof(packs->digit_costs[len]));
      for (uint8_t letter = 0; letter < 26; letter++) {
        int32_t cost = letter == packs->typed[len] ? 0 : COST_NEVER;
        if (touch.x >= 0) {
          const int32_t dx = touch.x - keys->keys[letter].x;
          const int32_t dy = touch.y - keys->keys[letter].y;
          cost = PBL_MIN((dx * dx + dy * dy) / TOUCH_COST_PX2, COST_NEVER);
        }
        packs->costs[len][letter] = (uint8_t)cost;
        uint8_t *digit_cost = &packs->digit_costs[len][prv_digit((char)('a' + letter)) - '2'];
        *digit_cost = (uint8_t)PBL_MIN(*digit_cost, cost);
      }
    }
  }
  return len;
}

//! @return The digits that all words of a group start with, and how many they are
static uint32_t prv_get_shared_start(const Pack *pack, uint16_t group, int *count) {
  *count = 0;
  const uint32_t start = pack->starts[group];
  if (group + 1 < pack->num_groups) {
    const uint32_t different = start ^ pack->starts[group + 1];
    *count = different ? __builtin_clz(different) / 4 : START_DIGITS;
  }
  return start;
}

//! @return No word of the group can be close to what was typed
static bool prv_can_skip(const Scan *scan, uint16_t group) {
  int count;
  const uint32_t start = prv_get_shared_start(scan->pack, group, &count);
  int32_t cost = 0;
  for (int i = 0; i < PBL_MIN(count, scan->len); i++) {
    const uint32_t digit = (start >> (28 - 4 * i)) & 0xf;
    if (digit == 0) {
      // All of them are shorter
      return true;
    }
    cost += scan->packs->digit_costs[i][digit - 2];
  }
  return cost > scan->max_cost;
}

static void prv_correct_word(const Scan *scan, const Word *word, int num_letters) {
  const WordPacks *packs = scan->packs;
  const int len = scan->len;
  if (num_letters < len || (num_letters > len && !scan->complete)) {
    return;
  }
  int32_t cost = 0;
  uint32_t corrected = 0;
  for (int i = 0; i < len; i++) {
    const uint8_t letter = (uint8_t)word->letters[i];
    cost += packs->costs[i][letter];
    if (cost > scan->max_cost) {
      return;
    }
    if (letter != packs->typed[i]) {
      corrected |= 1u << i;
    }
  }
  int32_t score = SCORE_BASE - cost + SCORE_FREQ(word->freq);
  if (corrected == 0) {
    score += SCORE_EXACT;
  }
  if (num_letters > len) {
    score -= COST_LONGER + COST_MORE_LETTER * (num_letters - len);
  } else if (len <= 2 && prv_is_acronym(word->text)) {
    score -= COST_LONGER;
  }
  prv_insert_scored(scan->matches, word, score, corrected);
}

void words_correct(WordPacks *packs, const WordKeys *keys, const char *typed,
                   const WordPoint *touches, bool complete, WordMatches *matches) {
  prv_clear(matches);
  if (strlen(typed) >= WORDS_SIZE) {
    return;
  }
  for (uint8_t slot = 0; slot < LANGUAGE_PACK_COUNT; slot++) {
    if (!prv_open_loaded(packs, slot)) {
      continue;
    }
    const int len = prv_get_costs(packs, keys, typed, touches);
    if (len > 0) {
      int32_t score = SCORE_BASE + SCORE_UNKNOWN(len);
      for (int i = 0; i < len; i++) {
        score -= packs->costs[i][packs->typed[i]];
      }
      matches->typed_score = (uint16_t)PBL_MAX(score, 0);
      const Scan scan = {
        .packs = packs,
        .pack = &packs->packs[slot],
        .matches = matches,
        .len = len,
        .max_cost = 36 + 13 * len,
        .complete = complete,
      };
      prv_scan_groups(&scan, prv_can_skip, prv_correct_word);
    }
    prv_close(&packs->reader);
  }
  // Corrections that are unlikely only hide the other words
  const int best = matches->count > 0 ? matches->list[0].score : 0;
  uint8_t kept = 0;
  for (uint8_t i = 0; i < matches->count; i++) {
    if (matches->list[i].corrected == 0 || matches->list[i].score >= best - MAX_BEHIND) {
      matches->list[kept++] = matches->list[i];
    }
  }
  if (kept < matches->count) {
    matches->total = kept;
  }
  matches->count = kept;
}

static int32_t prv_distance(WordPoint a, WordPoint b) {
  const int32_t dx = a.x - b.x;
  const int32_t dy = a.y - b.y;
  return integer_sqrt(dx * dx + dy * dy);
}

static WordPoint prv_between(WordPoint from, WordPoint to, int32_t part, int32_t whole) {
  if (whole <= 0) {
    return from;
  }
  return (WordPoint){
    .x = (int16_t)(from.x + (to.x - from.x) * part / whole),
    .y = (int16_t)(from.y + (to.y - from.y) * part / whole),
  };
}

static WordPoint prv_scale(WordPoint point) {
  return (WordPoint){(int16_t)(point.x * TRACE_UNIT), (int16_t)(point.y * TRACE_UNIT)};
}

//! Put points at the same distance from each other along the path
//! @return Its length
static int32_t prv_space_out(const WordPoint *path, size_t num_points,
                             WordPoint out[TRACE_POINTS]) {
  int32_t length = 0;
  for (size_t i = 1; i < num_points; i++) {
    length += prv_distance(prv_scale(path[i - 1]), prv_scale(path[i]));
  }
  size_t at = 1;
  int32_t before = 0;
  for (int i = 0; i < TRACE_POINTS; i++) {
    const int32_t target = length * i / (TRACE_POINTS - 1);
    WordPoint from = prv_scale(path[at - 1]);
    WordPoint to = prv_scale(path[at]);
    int32_t step = prv_distance(from, to);
    while (before + step < target && at + 1 < num_points) {
      before += step;
      at++;
      from = to;
      to = prv_scale(path[at]);
      step = prv_distance(from, to);
    }
    out[i] = prv_between(from, to, PBL_MIN(target - before, step), step);
  }
  return length;
}

//! @return The cost of a word as what was drawn
static int32_t prv_trace_cost(const WordPacks *packs, const WordKeys *keys, const Word *word,
                              int num_letters, int32_t length) {
  const uint8_t *letters = (const uint8_t *)word->letters;
  uint32_t sum = 0;
  int at = 1;
  int32_t before = 0;
  int32_t step = packs->key_distances[letters[0]][letters[1]];
  for (int i = 0; i < TRACE_POINTS; i++) {
    const int32_t target = length * i / (TRACE_POINTS - 1);
    while (before + step < target && at + 1 < num_letters) {
      before += step;
      at++;
      step = packs->key_distances[letters[at - 1]][letters[at]];
    }
    const WordPoint point =
        prv_between(prv_scale(keys->keys[letters[at - 1]]), prv_scale(keys->keys[letters[at]]),
                    PBL_MIN(target - before, step), step);
    const int32_t dx = point.x - packs->trace[i].x;
    const int32_t dy = point.y - packs->trace[i].y;
    sum += (uint32_t)(dx * dx + dy * dy);
  }
  return (int32_t)(sum / TRACE_COST_DIV);
}

//! @return A bit for each letter with a key close to a point
static uint32_t prv_get_letters_near(const WordKeys *keys, WordPoint point) {
  uint32_t near = 0;
  for (uint8_t letter = 0; letter < 26; letter++) {
    if (prv_distance(keys->keys[letter], point) <= TRACE_MAX_PX) {
      near |= 1u << letter;
    }
  }
  return near;
}

static bool prv_can_skip_trace(const Scan *scan, uint16_t group) {
  int count;
  const uint32_t start = prv_get_shared_start(scan->pack, group, &count);
  return count > 0 && !(scan->packs->first_digits & (1u << (start >> 28)));
}

//! @return The size in bytes of the first letters of a text
static uint8_t prv_get_size(const Reader *reader, const char *text, int num_letters) {
  const char *at = text;
  while (*at && num_letters > 0) {
    char plain[2];
    prv_fold_char(reader->chars, reader->header.num_chars, &at, plain);
    num_letters -= (plain[0] != '\0') + (plain[1] != '\0');
  }
  return (uint8_t)(at - text);
}

static void prv_trace_word(const Scan *scan, const Word *word, int num_letters) {
  const WordPacks *packs = scan->packs;
  const uint8_t *letters = (const uint8_t *)word->letters;
  if (num_letters < 2 || !(packs->first & (1u << letters[0])) ||
      (!scan->complete && !(packs->last & (1u << letters[num_letters - 1])))) {
    return;
  }
  int32_t best = scan->matches->count > 0 ? scan->matches->list[0].score - MAX_BEHIND : 0;
  int best_drawn = 0;
  int32_t length = 0;
  for (int drawn = 2; drawn <= num_letters; drawn++) {
    length += packs->key_distances[letters[drawn - 2]][letters[drawn - 1]];
    const int more = num_letters - drawn;
    if ((more > 0 && !scan->complete) || !(packs->last & (1u << letters[drawn - 1]))) {
      continue;
    }
    const int32_t score = SCORE_BASE + SCORE_FREQ(word->freq) -
                          (more > 0 ? COST_LONGER + COST_MORE_LETTER * more : 0);
    if (score < best || PBL_ABS(length - packs->length) >
                            40 * TRACE_UNIT + PBL_MAX(length, packs->length) * 2 / 5) {
      continue;
    }
    const int32_t traced = score - prv_trace_cost(packs, packs->keys, word, drawn, length);
    if (traced >= best) {
      best = traced;
      best_drawn = drawn;
    }
  }
  if (best_drawn == 0) {
    return;
  }
  WordMatch *match = prv_insert_scored(scan->matches, word, best, 0);
  if (match && best_drawn < num_letters) {
    match->drawn = prv_get_size(&packs->reader, word->text, best_drawn);
  }
}

void words_trace(WordPacks *packs, const WordKeys *keys, const WordPoint *path, size_t num_points,
                 bool complete, WordMatches *matches) {
  prv_clear(matches);
  if (num_points < 2) {
    return;
  }
  packs->keys = keys;
  packs->length = prv_space_out(path, num_points, packs->trace);
  for (uint8_t from = 0; from < 26; from++) {
    for (uint8_t to = 0; to < 26; to++) {
      packs->key_distances[from][to] =
          (uint16_t)prv_distance(prv_scale(keys->keys[from]), prv_scale(keys->keys[to]));
    }
  }
  packs->first = prv_get_letters_near(keys, path[0]);
  packs->last = prv_get_letters_near(keys, path[num_points - 1]);
  packs->first_digits = 0;
  for (uint8_t letter = 0; letter < 26; letter++) {
    if (packs->first & (1u << letter)) {
      packs->first_digits |= 1u << (prv_digit((char)('a' + letter)) - '0');
    }
  }
  for (uint8_t slot = 0; slot < LANGUAGE_PACK_COUNT; slot++) {
    if (prv_open_loaded(packs, slot)) {
      const Scan scan =
          {.packs = packs, .pack = &packs->packs[slot], .matches = matches, .complete = complete};
      prv_scan_groups(&scan, prv_can_skip_trace, prv_trace_word);
      prv_close(&packs->reader);
    }
  }
  matches->count = (uint8_t)PBL_MIN(matches->count, TRACE_MAX_WORDS);
  while (matches->count > 0 &&
         matches->list[matches->count - 1].score + MAX_BEHIND < matches->list[0].score) {
    matches->count--;
  }
  matches->total = matches->count;
}
