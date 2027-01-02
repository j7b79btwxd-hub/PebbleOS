/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <pebble/graphics/ui/window_stack.h>

//! A text that pops up to be read. Up, Down and a finger scroll it, Select and Back close it.
//! @param title Name of what the text is, already translated. Copied.
//! @param text The start of it, copied
//! @param more What follows it, copied. May be "".
//! @return False if there is no memory for it
bool popup_text_push(WindowStack *stack, const char *title, const char *text, size_t text_len,
                     const char *more);
