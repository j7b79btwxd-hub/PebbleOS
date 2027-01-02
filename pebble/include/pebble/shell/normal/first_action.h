/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stdbool.h>

#include <pebble/graphics/ui/click.h>

//! Keeps the first button or touch from the system and the apps while the watch is asleep, if the
//! user wants it to only wake the watch. Call on Main, before the action counts as a use.

//! @return True if the button event must do nothing but wake the watch. The release of a blocked
//!         press is blocked too.
bool first_action_handle_button(ButtonId button, bool down);

//! A touch or gesture starts that would do something, or that wakes the watch.
//! @return True if it must do nothing but wake the watch
bool first_action_handle_touch(void);

//! @return True if a touch would be blocked now
bool first_action_is_blocked(void);
