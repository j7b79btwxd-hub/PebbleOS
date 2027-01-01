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
  uint16_t score;
  char text[WORDS_SIZE];
} WordMatch;

typedef struct WordMatches {
  uint8_t total; //!< how many words match, WORDS_MAX for that many or more
  uint8_t count; //!< how many are in the list, the best first
  bool partial;  //!< a search with all set has more in the list
  //! The only word with the letters that were typed, maybe with accents or capitals, or ""
  char exact[WORDS_SIZE];
  WordMatch list[WORDS_MAX];
} WordMatches;

#ifdef CONFIG_SERVICE_LANGUAGE_PACK
//! @return There is a word file
bool words_are_installed(void);

//! Find the words that start with what was typed.
//! @param typed T9 digits from 2 to 9, or letters with or without accents
//! @param all Fill the list, which reads more. Otherwise it may only have the very best.
void words_search(const char *typed, bool all, WordMatches *matches);
#else
static inline bool words_are_installed(void) {
  return false;
}

static inline void words_search(const char *typed, bool all, WordMatches *matches) {
  *matches = (WordMatches){};
}
#endif
