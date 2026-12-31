/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/kernel/compiler.h>

#include <pebble/ui/text_entry.h>

TextEntry *PBL_WEAK text_entry_push_message(WindowStack *stack, const char *title, size_t max_len,
                                            TextEntryDone done, TextEntryClosed closed,
                                            void *context) {
  return nullptr;
}

void PBL_WEAK text_entry_close(TextEntry *entry) {
}
