/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "fake_pfs.h"
#include "fake_spi_flash.h"

#include <string.h>

#include <pbl_test.h>
#include <pebble/applib/app_malloc.h>
#include <pebble/graphics/draw/gcolor_definitions.h>
#include <pebble/process_management/watchface_previews.h>

#define W WATCHFACE_PREVIEW_W
#define H WATCHFACE_PREVIEW_H

static uint8_t s_pixels[H][W];
static const Uuid s_uuid = {.byte0 = 1, .byte15 = 2};
static const WatchfacePreviewInfo s_info = {.taken_at = 1234567890, .is_early = true};

static bool prv_get_row(int16_t y, uint8_t *row) {
  memcpy(row, s_pixels[y], W);
  return true;
}

static bool prv_give_up(int16_t y, uint8_t *row) {
  return y < H / 2 && prv_get_row(y, row);
}

//! No two pixels are the same in some rows, and other rows have one color
static void prv_draw(uint8_t seed) {
  for (int y = 0; y < H; y++) {
    for (int x = 0; x < W; x++) {
      const int value = (y % 3 == 0) ? y : (y % 3 == 1) ? x * 7 + y : x / 5;
      s_pixels[y][x] = (uint8_t)(GColorBlackARGB8 | ((value + seed) & 0x3f));
    }
  }
}

static void prv_assert_picture(const Uuid *uuid) {
  size_t len = 0;
  uint8_t *data = watchface_preview_load(uuid, &len);
  pbl_test_assert(data != nullptr);
  WatchfacePreviewReader reader = {.data = data, .end = data + len};
  uint8_t row[W];
  for (int y = 0; y < H; y++) {
    pbl_test_assert(watchface_preview_read_row(&reader, row));
    pbl_test_assert_mem_eq(row, s_pixels[y], W);
  }
  pbl_test_assert(!watchface_preview_read_row(&reader, row));
  app_free(data);
}

PBL_TEST_SETUP(watchface_preview_store) {
  fake_spi_flash_init(0, 0x1000000);
  fake_pfs_mount();
  prv_draw(0);
}

PBL_TEST(watchface_preview_store, reads_what_it_wrote) {
  pbl_test_assert(watchface_preview_write(&s_uuid, &s_info, prv_get_row));
  WatchfacePreviewInfo info;
  pbl_test_assert(watchface_preview_get_info(&s_uuid, &info));
  pbl_test_assert_eq(info.taken_at, s_info.taken_at);
  pbl_test_assert(info.is_early);
  prv_assert_picture(&s_uuid);
}

PBL_TEST(watchface_preview_store, replaces_the_picture) {
  pbl_test_assert(watchface_preview_write(&s_uuid, &s_info, prv_get_row));
  prv_draw(9);
  pbl_test_assert(watchface_preview_write(&s_uuid, &s_info, prv_get_row));
  prv_assert_picture(&s_uuid);
}

PBL_TEST(watchface_preview_store, keeps_the_old_picture_if_the_new_one_is_given_up) {
  pbl_test_assert(watchface_preview_write(&s_uuid, &s_info, prv_get_row));
  pbl_test_assert(!watchface_preview_write(&s_uuid, &s_info, prv_give_up));
  prv_assert_picture(&s_uuid);
}

PBL_TEST(watchface_preview_store, has_no_picture_of_others) {
  const Uuid other = {.byte0 = 3};
  WatchfacePreviewInfo info;
  size_t len;
  pbl_test_assert(watchface_preview_write(&s_uuid, &s_info, prv_get_row));
  pbl_test_assert(!watchface_preview_get_info(&other, &info));
  pbl_test_assert(watchface_preview_load(&other, &len) == nullptr);
  watchface_preview_delete(&s_uuid);
  pbl_test_assert(!watchface_preview_get_info(&s_uuid, &info));
}

PBL_TEST(watchface_preview_store, half_size_is_the_average) {
  memset(s_pixels, GColorBlackARGB8, sizeof(s_pixels));
  // One white column, so half of each pixel, and a white square of one pixel at half the size
  for (int y = 0; y < H; y++) {
    s_pixels[y][10] = GColorWhiteARGB8;
  }
  s_pixels[20][40] = s_pixels[20][41] = s_pixels[21][40] = s_pixels[21][41] = GColorWhiteARGB8;
  pbl_test_assert(watchface_preview_write(&s_uuid, &s_info, prv_get_row));

  static uint8_t s_half[WATCHFACE_PREVIEW_HALF_H][WATCHFACE_PREVIEW_HALF_W];
  pbl_test_assert(watchface_preview_read_half(&s_uuid, &s_half[0][0]));
  pbl_test_assert_eq(s_half[0][4], GColorBlackARGB8);
  pbl_test_assert_eq(s_half[0][5], GColorLightGrayARGB8);
  pbl_test_assert_eq(s_half[WATCHFACE_PREVIEW_HALF_H - 1][5], GColorLightGrayARGB8);
  pbl_test_assert_eq(s_half[10][20], GColorWhiteARGB8);
  pbl_test_assert_eq(s_half[10][21], GColorBlackARGB8);
}

PBL_TEST(watchface_preview_store, rejects_bad_data) {
  uint8_t row[W];
  // Longer than a row, empty, and cut
  static const uint8_t s_bad[][4] = {{0xff, 1, 0xff, 1}, {0x00, 1, 2, 3}, {0x05, 1, 2, 3}};
  for (size_t i = 0; i < 3; i++) {
    WatchfacePreviewReader reader = {.data = s_bad[i], .end = s_bad[i] + sizeof(s_bad[i])};
    pbl_test_assert(!watchface_preview_read_row(&reader, row));
  }
}
