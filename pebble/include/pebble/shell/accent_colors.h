/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <stdint.h>

#include <pebble/applib/graphics/gtypes.h>

//! The accent colors to choose from. The first is the default, with GColorClear as its color.

#define ACCENT_COLOR_COUNT 11

const char *accent_color_get_name(uint16_t index);

GColor accent_color_get(uint16_t index);

//! @return The index of a color, or -1 if it is not one of them
int accent_color_find(GColor color);
