/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <string.h>

#include <pbl/fs/fs.h>

#include <fake_pfs.h>
#include <fake_spi_flash.h>
#include <pbl_test.h>
#include <pebble/resource/language_pack.h>
#include <pebble/resource/resource_storage_impl.h>
#include <pebble/services/words.h>
#include <stubs_logging.h>
#include <stubs_pbl_malloc.h>

#define PER_BLOCK   4
#define PER_ROW     2
#define NUM_ROWS    (8 + 26) // one digit, one letter
#define HEADER_SIZE 88
#define ENTRY       32

typedef struct {
  const char *text;
  const char *digits;
  uint8_t freq;
} TestWord;

// Sorted like in a file
static const TestWord s_french[] = {
  {"ça", "22", 180},   {"cas", "227", 170},           {"due", "383", 120},
  {"été", "383", 190}, {"Étés", "3837", 90},          {"cœur", "26387", 130},
  {"élu", "358", 100}, {"élection", "35328466", 140}, {"électrique", "3532874783", 150},
};

static const struct {
  uint16_t code;
  char letters[2];
} s_chars[] = {{'\'', {}}, {0xc9, "e"}, {0xe7, "c"}, {0xe9, "e"}, {0x153, "oe"}};

static uint8_t s_pack[16 * 1024];
static size_t s_pack_size;
static WordMatches s_matches;

static void prv_put16(size_t at, uint16_t value) {
  memcpy(&s_pack[at], &value, sizeof(value));
}

static void prv_put32(size_t at, uint32_t value) {
  memcpy(&s_pack[at], &value, sizeof(value));
}

static int prv_compare(const void *a, const void *b) {
  const TestWord *first = a;
  const TestWord *second = b;
  const int order = strcmp(first->digits, second->digits);
  return order ? order : second->freq - first->freq;
}

static void prv_make_pack(const TestWord *source, uint16_t count) {
  TestWord words[count];
  memcpy(words, source, sizeof(words));
  qsort(words, count, sizeof(words[0]), prv_compare);
  memset(s_pack, 0, sizeof(s_pack));

  const size_t start = RESOURCE_STORE_METADATA_BYTES;
  const uint16_t num_blocks = (count + PER_BLOCK - 1) / PER_BLOCK;
  const uint32_t chars_at = HEADER_SIZE;
  const uint32_t index_at = chars_at + sizeof(s_chars);
  const uint32_t rows_at = index_at + num_blocks * 4;
  const uint32_t words_at = rows_at + NUM_ROWS * PER_ROW * 2;
  memcpy(&s_pack[start + chars_at], s_chars, sizeof(s_chars));
  memset(&s_pack[start + rows_at], 0xff, NUM_ROWS * PER_ROW * 2);

  size_t at = start + words_at;
  const char *previous = "";
  for (uint16_t i = 0; i < count; i++) {
    size_t same = 0;
    if (i % PER_BLOCK == 0) {
      prv_put32(start + index_at + i / PER_BLOCK * 4, at - start - words_at);
    } else {
      while (previous[same] && previous[same] == words[i].text[same]) {
        same++;
      }
    }
    previous = words[i].text;
    const size_t rest = strlen(&previous[same]);
    s_pack[at++] = same;
    s_pack[at++] = rest;
    s_pack[at++] = words[i].freq;
    memcpy(&s_pack[at], &previous[same], rest);
    at += rest;
    // The first words of a digit are its best ones here
    const size_t row = start + rows_at + (words[i].digits[0] - '2') * PER_ROW * 2;
    for (int column = 0; column < PER_ROW; column++) {
      if (s_pack[row + column * 2] == 0xff) {
        prv_put16(row + column * 2, i);
        break;
      }
    }
  }
  s_pack_size = at;

  memcpy(&s_pack[start], "PBWL", 4);
  s_pack[start + 4] = 1;
  s_pack[start + 5] = HEADER_SIZE;
  s_pack[start + 6] = PER_BLOCK;
  prv_put32(start + 48, at - start);
  prv_put16(start + 56, count);
  prv_put16(start + 58, num_blocks);
  s_pack[start + 62] = PER_ROW;
  s_pack[start + 63] = 1;
  s_pack[start + 64] = 1;
  prv_put16(start + 66, sizeof(s_chars) / sizeof(s_chars[0]));
  prv_put32(start + 68, chars_at);
  prv_put32(start + 72, index_at);
  prv_put32(start + 76, rows_at);
  prv_put32(start + 80, words_at);
  prv_put32(start + 84, at - start - words_at);

  const size_t entry = MANIFEST_SIZE + (ENTRY - 1) * TABLE_ENTRY_SIZE;
  prv_put32(entry, ENTRY);
  prv_put32(entry + 8, at - start);
}

static void prv_install(uint8_t slot) {
  struct pbl_fs_file file;
  pbl_fs_unlink(language_pack_filename(slot));
  pbl_test_assert_eq(fake_pfs_create(&file, language_pack_filename(slot), s_pack_size), 0);
  pbl_test_assert_eq(pbl_fs_write(&file, s_pack, s_pack_size), (ssize_t)s_pack_size);
  pbl_fs_close(&file);
}

static void prv_assert_words(const char *typed, const char *expected) {
  words_search(typed, false, &s_matches);
  char found[256] = "";
  for (int i = 0; i < s_matches.count; i++) {
    strcat(found, i ? " " : "");
    strcat(found, s_matches.list[i].text);
  }
  pbl_test_assert_str_eq(found, expected);
}

PBL_TEST_SETUP(words) {
  fake_spi_flash_init(0, 0x1000000);
  fake_pfs_mount();
  pbl_fs_format("/");
}

static void prv_install_french(uint8_t slot) {
  prv_make_pack(s_french, sizeof(s_french) / sizeof(s_french[0]));
  prv_install(slot);
}

PBL_TEST(words, no_word_file) {
  pbl_test_assert(!words_are_installed());
  prv_assert_words("383", "");
  pbl_test_assert_eq(s_matches.total, 0);
}

PBL_TEST(words, t9_lists_the_best_first) {
  for (uint8_t slot = 0; slot < LANGUAGE_PACK_COUNT; slot++) {
    pbl_fs_format("/");
    prv_install_french(slot);
    pbl_test_assert(words_are_installed());
    // Whole words come first, whatever their frequency
    prv_assert_words("383", "été due Étés");
    pbl_test_assert_eq(s_matches.total, 3);
    prv_assert_words("3532", "électrique élection");
    prv_assert_words("22", "ça cas");
    prv_assert_words("2638", "cœur");
    prv_assert_words("9", "");
  }
}

PBL_TEST(words, letters_match_with_and_without_accents) {
  prv_install_french(1);
  prv_assert_words("elec", "électrique élection");
  prv_assert_words("Éle", "électrique élection");
  prv_assert_words("coeu", "cœur");
  prv_assert_words("et", "été Étés");
  prv_assert_words("ex", "");
}

PBL_TEST(words, exact_word_is_the_only_one_with_these_letters) {
  static const TestWord s_words[] =
      {{"due", "383", 120}, {"été", "383", 190}, {"cote", "2683", 100}, {"côté", "2683", 120}};
  prv_make_pack(s_words, 4);
  prv_install(0);
  words_search("ete", false, &s_matches);
  pbl_test_assert_str_eq(s_matches.exact, "été");
  words_search("cote", false, &s_matches);
  pbl_test_assert_str_eq(s_matches.exact, "");
  words_search("et", false, &s_matches);
  pbl_test_assert_str_eq(s_matches.exact, "");
}

PBL_TEST(words, languages_are_merged) {
  static const TestWord s_english[] = {
    {"due", "383", 200},
    {"duet", "3838", 50},
    {"ete", "383", 10}
  };
  prv_install_french(0);
  prv_make_pack(s_english, 3);
  prv_install(2);
  prv_assert_words("383", "due été ete Étés duet");
  pbl_test_assert_eq(s_matches.total, 5);
  words_search("ete", false, &s_matches);
  pbl_test_assert_str_eq(s_matches.exact, "");
}

PBL_TEST(words, many_matches_stop_the_count) {
  static char s_texts[150][5];
  static TestWord s_words[150];
  for (int i = 0; i < 150; i++) {
    // aaaa, aaab, ... which are all on the key 2
    for (int c = 0, rest = i; c < 4; c++, rest /= 3) {
      s_texts[i][3 - c] = (char)('a' + rest % 3);
    }
    if (i >= 81) {
      s_texts[i][0] = 'd';
    }
    s_words[i] = (TestWord){s_texts[i], i >= 81 ? "3222" : "2222", (uint8_t)(200 - i)};
  }
  prv_make_pack(s_words, 81);
  prv_install(0);
  words_search("2", false, &s_matches);
  pbl_test_assert_eq(s_matches.total, 81);
  pbl_test_assert(!s_matches.partial);

  for (int i = 0; i < 27; i++) {
    s_texts[81 + i][0] = (char)('A' + i % 3);
    s_words[81 + i].digits = "2222";
  }
  prv_make_pack(s_words, 108);
  prv_install(0);
  words_search("2", false, &s_matches);
  pbl_test_assert_eq(s_matches.total, WORDS_MAX);
  pbl_test_assert(s_matches.partial);
  pbl_test_assert_eq(s_matches.count, PER_ROW);
  pbl_test_assert_str_eq(s_matches.list[0].text, "aaaa");

  words_search("2", true, &s_matches);
  pbl_test_assert_eq(s_matches.count, WORDS_MAX);
  pbl_test_assert(!s_matches.partial);
  pbl_test_assert_str_eq(s_matches.list[0].text, "aaaa");
  pbl_test_assert(s_matches.list[98].score >= s_matches.list[99].score);
}

PBL_TEST(words, broken_files_are_safe) {
  prv_make_pack(s_french, sizeof(s_french) / sizeof(s_french[0]));
  static uint8_t s_good[sizeof(s_pack)];
  memcpy(s_good, s_pack, sizeof(s_pack));
  const size_t size = s_pack_size;
  uint32_t seed = 1;
  for (int i = 0; i < 300; i++) {
    memcpy(s_pack, s_good, sizeof(s_pack));
    for (int change = 0; change < 3; change++) {
      seed = seed * 1103515245 + 12345;
      s_pack[RESOURCE_STORE_METADATA_BYTES + (seed >> 8) % (size - RESOURCE_STORE_METADATA_BYTES)] =
          (uint8_t)(seed >> 24);
    }
    prv_install(0);
    words_search("3", false, &s_matches);
    words_search("3532", true, &s_matches);
    words_search("e", false, &s_matches);
    pbl_test_assert(s_matches.count <= s_matches.total);
  }
  // A short file
  s_pack_size = RESOURCE_STORE_METADATA_BYTES + 40;
  prv_install(0);
  pbl_test_assert(!words_are_installed());
}
