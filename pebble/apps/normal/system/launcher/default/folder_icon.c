/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "folder_icon.h"

#include <pebble/graphics/draw/gcolor_definitions.h>
#include <pebble/graphics/draw/gtypes.h>
#include <pebble/ui/kino/reel_gbitmap.h>

#define ICON_SIZE 25

#ifdef CONFIG_GRAPHICS_DRAW_FORMAT_8BIT
static void prv_fill(GBitmap *bitmap, GRect rect, GColor color) {
  uint8_t *pixels = gbitmap_get_data(bitmap);
  const uint16_t row_bytes = gbitmap_get_bytes_per_row(bitmap);
  for (int16_t y = rect.origin.y; y < rect.origin.y + rect.size.h; y++) {
    for (int16_t x = rect.origin.x; x < rect.origin.x + rect.size.w; x++) {
      pixels[y * row_bytes + x] = color.argb;
    }
  }
}

static GBitmap *prv_create_clear(void) {
  GBitmap *bitmap = gbitmap_create_blank(GSize(ICON_SIZE, ICON_SIZE), GBitmapFormat8Bit);
  if (bitmap) {
    prv_fill(bitmap, GRect(0, 0, ICON_SIZE, ICON_SIZE), GColorClear);
  }
  return bitmap;
}
#endif

KinoReel *folder_icon_create(void) {
#ifdef CONFIG_GRAPHICS_DRAW_FORMAT_8BIT
  GBitmap *bitmap = prv_create_clear();
  if (!bitmap) {
    return nullptr;
  }
  // The tab, then the front over it: outlines first, then their insides
  prv_fill(bitmap, GRect(1, 4, 11, 6), GColorBlack);
  prv_fill(bitmap, GRect(1, 7, 23, 15), GColorBlack);
  prv_fill(bitmap, GRect(3, 6, 7, 3), GColorWhite);
  prv_fill(bitmap, GRect(3, 9, 19, 11), GColorWhite);
  return kino_reel_gbitmap_create(bitmap, true /* take_ownership */);
#else
  return nullptr;
#endif
}

KinoReel *order_icon_create(void) {
#ifdef CONFIG_GRAPHICS_DRAW_FORMAT_8BIT
  GBitmap *bitmap = prv_create_clear();
  if (!bitmap) {
    return nullptr;
  }
  for (int16_t i = 0; i < 3; i++) {
    const GRect bar = GRect(1, 2 + 8 * i, 23 - 6 * i, 6);
    prv_fill(bitmap, bar, GColorBlack);
    prv_fill(bitmap, grect_inset(bar, GEdgeInsets(2)), GColorWhite);
  }
  return kino_reel_gbitmap_create(bitmap, true /* take_ownership */);
#else
  return nullptr;
#endif
}
