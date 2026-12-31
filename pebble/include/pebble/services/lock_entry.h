/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stdint.h>

#define LOCK_PIN_LEN 4

//! Input from buttons or touch, already mapped to these events.
typedef enum {
  PinEventUp,
  PinEventDown,
  PinEventSelect,
  PinEventBack,
  PinEventTapDigit,
  PinEventTapBackspace,
} PinEvent;

typedef enum {
  PinOutcomeEditing,
  PinOutcomeSubmitted,
  PinOutcomeCancelled,
} PinOutcome;

//! No digit is chosen yet with Up and Down
#define PIN_CURSOR_NONE UINT8_MAX

typedef struct {
  char digits[LOCK_PIN_LEN]; //!< the entered ones
  uint8_t count;
  uint8_t cursor; //!< the digit that Select enters, or PIN_CURSOR_NONE
} PinEntry;

#ifdef CONFIG_SERVICE_LOCK

//! Starts with an empty entry and no digit chosen.
void pin_entry_reset(PinEntry *entry);

//! Applies one input event. `digit` is only read for PinEventTapDigit.
PinOutcome pin_entry_handle(PinEntry *entry, PinEvent event, char digit);

#else // !CONFIG_SERVICE_LOCK

static inline void pin_entry_reset(PinEntry *entry) {
}
static inline PinOutcome pin_entry_handle(PinEntry *entry, PinEvent event, char digit) {
  return PinOutcomeCancelled;
}

#endif // CONFIG_SERVICE_LOCK
