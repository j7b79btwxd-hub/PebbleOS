/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/util/trig.h>

#include <pebble/shell/prefs.h>
#include <pebble/shell/system_theme.h>
#include <pebble/ui/separator.h>

bool separator_is_rounded(void) {
  return shell_prefs_get_rounded_separator();
}

GColor separator_get_line_color(void) {
#ifdef CONFIG_GRAPHICS_DRAW_FORMAT_8BIT
  return system_theme_is_dark_mode() ? GColorDarkGray : GColorBlack;
#else
  return system_theme_get_fg_color();
#endif
}

void separator_fill_outside(GContext *ctx, int16_t middle_x, int16_t bottom, GColor color) {
  graphics_context_set_fill_color(ctx, color);
  graphics_fill_radial_internal(ctx, GPoint(middle_x, bottom - SEPARATOR_RADIUS), SEPARATOR_RADIUS,
                                2 * SEPARATOR_RADIUS, 0, TRIG_MAX_ANGLE);
}

void separator_draw_line(GContext *ctx, int16_t middle_x, int16_t bottom, int16_t radius,
                         uint8_t line_width, GColor color) {
  graphics_context_set_stroke_color(ctx, color);
  graphics_context_set_stroke_width(ctx, line_width);
  graphics_draw_circle(ctx, GPoint(middle_x, bottom - radius), radius - line_width / 2);
}

void separator_fill_header(GContext *ctx, int16_t middle_x, int16_t bottom, int16_t radius,
                           GColor color) {
  graphics_context_set_fill_color(ctx, color);
  graphics_fill_circle(ctx, GPoint(middle_x, bottom - radius), radius);
}
