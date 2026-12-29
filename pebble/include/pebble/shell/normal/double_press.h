/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stdbool.h>

#include <pebble/graphics/ui/click.h>

//! Follows the buttons to find two quick presses. The first one is not delayed: it does what it
//! always does, and the second one opens the app or action set in Quick Launch in its place.
//! On the watchface any button counts. In an app only Back does, and unless it is set to work in
//! every app, only if the first one closed the app, to open the last app.
//! Call on Main for every button event, before anything else handles it.
//! @return True if the event is part of a double press, so nothing else may handle it
bool double_press_handle_button(ButtonId button, bool down);
