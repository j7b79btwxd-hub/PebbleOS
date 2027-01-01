/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <pebble/ui/kino/reel.h>

//! Draw an icon made for a light background on another one: its dark colors take the tint, and its
//! light colors become see-through.
void kino_reel_draw_tinted(KinoReel *reel, GContext *ctx, GPoint offset, GColor tint_color);
