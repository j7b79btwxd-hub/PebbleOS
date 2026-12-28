/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <stdbool.h>
#include <stddef.h>

//! Called with the text when OK is pressed. Not called when the user goes back.
//! @return False to reject the text and keep the window open
typedef bool (*TextEntryDone)(const char *text, void *context);

//! Pop up a small keyboard, for touch and buttons, that also takes dictation.
//! Displays too small for the keyboard start dictation instead, or say that there is no input.
//! @param title Shown above the text
//! @param initial Text to start with. Typing replaces it, delete edits it.
//! @param max_len Size of the text including its end, at most TEXT_ENTRY_MAX_LEN
void text_entry_push(const char *title, const char *initial, size_t max_len, TextEntryDone done,
                     void *context);

#define TEXT_ENTRY_MAX_LEN 24
