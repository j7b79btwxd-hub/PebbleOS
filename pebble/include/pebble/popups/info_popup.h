/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <pebble/graphics/ui/click.h>
#include <pebble/graphics/ui/touch_event.h>

//! Shows a TitleBox over everything but alarms. It stays while the screens below it change, and
//! replaces the one before. Call on Main, with strings that stay valid.
void info_popup_show(const char *title, const char *text);

//! Back or Select dismisses the box. True if nothing else should get the button.
bool info_popup_handle_button(ButtonId id, bool down);

//! A touch on the box dismisses the box. True if nothing else should get the touch.
bool info_popup_handle_touch(const TouchEvent *touch);
