/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pebble/shell/accent_colors.h>

static const struct {
  const char *name;
  GColor color;
} s_colors[ACCENT_COLOR_COUNT] = {
  {"Default", GColorClear},
  {"Red", GColorSunsetOrange},
  {"Orange", GColorChromeYellow},
  {"Yellow", GColorYellow},
  {"Green", GColorGreen},
  {"Cyan", GColorCyan},
  {"Light Blue", GColorVividCerulean},
  {"Periwinkle", GColorBabyBlueEyes},
  {"Purple", GColorLavenderIndigo},
  {"Magenta", GColorShockingPink},
  {"Pink", GColorBrilliantRose},
};

const char *accent_color_get_name(uint16_t index) {
  return s_colors[index].name;
}

GColor accent_color_get(uint16_t index) {
  return s_colors[index].color;
}

int accent_color_find(GColor color) {
  for (int i = 0; i < ACCENT_COLOR_COUNT; i++) {
    if (s_colors[i].color.argb == color.argb) {
      return i;
    }
  }
  return -1;
}
