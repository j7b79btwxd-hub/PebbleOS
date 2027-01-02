/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

//! Words for the keyboard, from the word files in the installed language packs. The format is in
//! docs/reference/formats/words.md.

//! Size of a word including its end. Longer ones are left out.
#define WORDS_SIZE 32
//! Most matches of a search
#define WORDS_MAX 100

typedef struct WordMatch {
  uint32_t corrected; //!< a bit for each letter that is not the one typed, accents aside
  uint16_t score;
  uint8_t drawn; //!< how many bytes of it a finger drew so far, or 0 for all
  char text[WORDS_SIZE];
} WordMatch;

typedef struct WordMatches {
  uint8_t total; //!< how many words match, WORDS_MAX for that many or more
  uint8_t count; //!< how many are in the list, the best first
  bool partial;  //!< a search with all set has more in the list
  //! What a corrected word has to score above to take the place of what was typed
  uint16_t typed_score;
  WordMatch list[WORDS_MAX];
} WordMatches;

//! In pixels
typedef struct WordPoint {
  int16_t x;
  int16_t y;
} WordPoint;

//! A letter that no finger touched is taken as it is
#define WORD_POINT_NONE ((WordPoint){-1, -1})

//! The middle of the key of each letter, from a to z
typedef struct WordKeys {
  WordPoint keys[26];
} WordKeys;

//! What is in the word files, for the searches that read many words
typedef struct WordPacks WordPacks;

#ifdef CONFIG_SERVICE_LANGUAGE_PACK
//! @return There is a word file
bool words_are_installed(void);

//! Find the words that start with what was typed.
//! @param typed Keypad digits from 2 to 9, or letters with or without accents
//! @param all Fill the list, which reads more. Otherwise it may only have the very best.
void words_search(const char *typed, bool all, WordMatches *matches);

//! Get ready for the searches below. Takes up to 20 KB, so free it once the keyboard closes.
//! @return NULL if there are none, or no memory
WordPacks *words_load(void);
void words_unload(WordPacks *packs);

//! Find the words that were probably meant, from where the fingers landed.
//! @param typed Letters with or without accents
//! @param touches Where each byte of it was touched, or WORD_POINT_NONE
//! @param complete Also find longer words
void words_correct(WordPacks *packs, const WordKeys *keys, const char *typed,
                   const WordPoint *touches, bool complete, WordMatches *matches);

//! Find the words that a finger drew from key to key
//! @param complete Also find longer words, for a path that has not ended
void words_trace(WordPacks *packs, const WordKeys *keys, const WordPoint *path, size_t num_points,
                 bool complete, WordMatches *matches);
#else
static inline bool words_are_installed(void) {
  return false;
}

static inline void words_search(const char *typed, bool all, WordMatches *matches) {
  *matches = (WordMatches){};
}

static inline WordPacks *words_load(void) {
  return nullptr;
}

static inline void words_unload(WordPacks *packs) {
}

static inline void words_correct(WordPacks *packs, const WordKeys *keys, const char *typed,
                                 const WordPoint *touches, bool complete, WordMatches *matches) {
  *matches = (WordMatches){};
}

static inline void words_trace(WordPacks *packs, const WordKeys *keys, const WordPoint *path,
                               size_t num_points, bool complete, WordMatches *matches) {
  *matches = (WordMatches){};
}
#endif
