/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/i18n/i18n.h>

#include <pebble/shell/accent_colors.h>

static const struct {
  const char *name;
  GColor color;
} s_colors[ACCENT_COLOR_COUNT] = {
  {pbl_i18n_noop("Default"), GColorClear},
  {pbl_i18n_noop("Red"), GColorSunsetOrange},
  {pbl_i18n_noop("Orange"), GColorChromeYellow},
  {pbl_i18n_noop("Yellow"), GColorYellow},
  {pbl_i18n_noop("Green"), GColorGreen},
  {pbl_i18n_noop("Cyan"), GColorCyan},
  {pbl_i18n_noop("Light Blue"), GColorVividCerulean},
  {pbl_i18n_noop("Periwinkle"), GColorBabyBlueEyes},
  {pbl_i18n_noop("Purple"), GColorLavenderIndigo},
  {pbl_i18n_noop("Magenta"), GColorShockingPink},
  {pbl_i18n_noop("Pink"), GColorBrilliantRose},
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
