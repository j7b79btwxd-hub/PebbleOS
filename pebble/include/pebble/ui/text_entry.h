/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include <pebble/graphics/ui/window_stack.h>

//! Called with the text when OK is pressed. Not called when the user goes back.
//! @return False to reject the text and keep the window open
typedef bool (*TextEntryDone)(const char *text, void *context);

//! Called once the window is gone, after TextEntryDone if there was a text
typedef void (*TextEntryClosed)(void *context);

//! The display has room for the keys
#define TEXT_ENTRY_HAS_KEYBOARD (PBL_DISPLAY_WIDTH >= 200 && PBL_DISPLAY_HEIGHT >= 220)

//! Pop up a small keyboard, for touch and buttons, that also takes dictation.
//! Displays too small for the keyboard start dictation instead, or say that there is no input.
//! @param title Shown above the text
//! @param initial Text to start with. Typing replaces it, delete edits it.
//! @param max_len Size of the text including its end
void text_entry_push(const char *title, const char *initial, size_t max_len, TextEntryDone done,
                     void *context);

//! Pop up the keyboard to write a message: sentences, on several lines. Holding Back closes it.
//! Needs TEXT_ENTRY_HAS_KEYBOARD.
//! @param stack Where to push the window, for use out of apps
//! @param closed Always called at the end, unless this returns false
//! @return False if out of memory
bool text_entry_push_message(WindowStack *stack, const char *title, size_t max_len,
                             TextEntryDone done, TextEntryClosed closed, void *context);
