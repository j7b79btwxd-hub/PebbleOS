/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <stdint.h>

#include <pebble/applib/graphics/graphics.h>

//! The edge between a header and a list: a straight black line, or the arc of the notification
//! banner. The user chooses.

bool separator_is_rounded(void);

//! @return The color of edges within dark content: black, or dark gray in dark mode
GColor separator_get_line_color(void);

//! Close to the banner of a notification
#define SEPARATOR_RADIUS 150

//! Paint everything outside of a rounded header, within the clip box
//! @param bottom The lowest point of the header
void separator_fill_outside(GContext *ctx, int16_t middle_x, int16_t bottom, GColor color);

//! Draw the edge of a rounded header, inside of it
void separator_draw_line(GContext *ctx, int16_t middle_x, int16_t bottom, int16_t radius,
                         uint8_t line_width, GColor color);

//! Fill a rounded header, within the clip box
void separator_fill_header(GContext *ctx, int16_t middle_x, int16_t bottom, int16_t radius,
                           GColor color);
