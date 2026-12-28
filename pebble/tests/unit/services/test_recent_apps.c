/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "fake_pfs.h"
#include "fake_spi_flash.h"

#include <string.h>

#include <pbl/kernel/work.h>

#include <pbl_test.h>
#include <pebble/applib/app_malloc.h>
#include <pebble/process_management/app_manager.h>
#include <pebble/process_management/process_manager.h>
#include <pebble/process_management/recent_apps.h>

#define WIDTH  RECENT_APPS_THUMB_W
#define HEIGHT RECENT_APPS_THUMB_H

static PebbleProcessMd s_running;
static struct pbl_work *s_work;
static AppLaunchReason s_reason;
static uintptr_t s_args;

const PebbleProcessMd *app_manager_get_current_app_md(void) {
  return &s_running;
}

AppLaunchReason process_manager_get_current_process_launch_reason(void) {
  return s_reason;
}

const void *process_manager_get_current_process_args(void) {
  return (const void *)s_args;
}

bool pbl_work_submit(struct pbl_workq *q, struct pbl_work *work) {
  s_work = work;
  return true;
}

static void prv_store(void) {
  if (s_work) {
    s_work->fn(s_work);
    s_work = nullptr;
  }
}

static Uuid prv_uuid(uint8_t app) {
  return (Uuid){.byte15 = app};
}

//! Launch an app that shows its number as a color, and close it
static void prv_use(uint8_t app) {
  static uint8_t s_pixels[WIDTH * HEIGHT];
  memset(s_pixels, app, sizeof(s_pixels));
  const GBitmap bitmap = {
    .addr = s_pixels,
    .row_size_bytes = WIDTH,
    .info.format = GBitmapFormat8Bit,
    .bounds = GRect(0, 0, WIDTH, HEIGHT),
  };
  const Uuid uuid = prv_uuid(app);
  s_running.uuid = uuid;
  recent_apps_record_launch(&uuid);
  prv_store();
  recent_apps_capture_thumbnail(&uuid, &bitmap);
  prv_store();
}

static void prv_assert_apps(const uint8_t *apps, size_t count) {
  pbl_test_assert_eq(recent_apps_count(), count);
  for (size_t i = 0; i < count; i++) {
    RecentAppInfo info;
    pbl_test_assert(recent_apps_get(i, &info));
    pbl_test_assert_eq(info.uuid.byte15, apps[i]);

    size_t len;
    uint8_t *thumb = recent_apps_thumb_load(&info.uuid, &len);
    pbl_test_assert(thumb != nullptr);
    RecentAppsThumbReader reader;
    recent_apps_thumb_open(thumb, len, &reader);
    for (int row = 0; row < HEIGHT; row++) {
      uint8_t pixels[WIDTH] = {};
      recent_apps_thumb_read_row(&reader, pixels);
      pbl_test_assert_eq(pixels[0], apps[i]);
      pbl_test_assert_eq(pixels[WIDTH - 1], apps[i]);
    }
    app_free(thumb);
  }
}

static uint32_t prv_place(size_t index) {
  RecentAppInfo info = {};
  pbl_test_assert(recent_apps_get(index, &info));
  return info.place;
}

PBL_TEST_SETUP(recent_apps) {
  fake_spi_flash_init(0, 0x1000000);
  fake_pfs_mount();
  RecentAppInfo info;
  while (recent_apps_get(0, &info)) {
    recent_apps_remove(&info.uuid);
  }
  s_work = nullptr;
}

PBL_TEST(recent_apps, keeps_the_last_five_with_their_screenshots) {
  for (uint8_t app = 1; app <= 7; app++) {
    prv_use(app);
  }
  prv_assert_apps((const uint8_t[]){7, 6, 5, 4, 3}, 5);
}

PBL_TEST(recent_apps, using_an_app_again_moves_it_to_the_front) {
  for (uint8_t app = 1; app <= 5; app++) {
    prv_use(app);
  }
  prv_use(2);
  prv_assert_apps((const uint8_t[]){2, 5, 4, 3, 1}, 5);
}

PBL_TEST(recent_apps, removed_app_gives_its_file_to_the_next_one) {
  for (uint8_t app = 1; app <= 5; app++) {
    prv_use(app);
  }
  recent_apps_remove(&(Uuid){.byte15 = 3});
  prv_assert_apps((const uint8_t[]){5, 4, 2, 1}, 4);
  prv_use(6);
  prv_use(7);
  prv_assert_apps((const uint8_t[]){7, 6, 5, 4, 2}, 5);
}

PBL_TEST(recent_apps, lost_file_leaves_no_screenshot) {
  prv_use(1);
  prv_use(2);
  fake_spi_flash_erase();
  fake_pfs_mount();
  size_t len;
  pbl_test_assert(recent_apps_thumb_load(&(Uuid){.byte15 = 1}, &len) == nullptr);
}

PBL_TEST(recent_apps, place_lasts_until_the_next_launch) {
  prv_use(1);
  recent_apps_set_place(42);
  prv_use(2);
  pbl_test_assert_eq(prv_place(0), 0);
  pbl_test_assert_eq(prv_place(1), 42);
  prv_use(1);
  pbl_test_assert_eq(prv_place(0), 0);
}

PBL_TEST(recent_apps, held_back_button_keeps_the_place_of_its_press) {
  prv_use(1);
  recent_apps_set_place(42);
  recent_apps_hold_place();
  recent_apps_set_place(7);
  pbl_test_assert_eq(prv_place(0), 7);
  recent_apps_restore_held_place();
  pbl_test_assert_eq(prv_place(0), 42);
}

PBL_TEST(recent_apps, only_a_launch_by_the_user_has_a_place) {
  s_args = 42;
  s_reason = APP_LAUNCH_USER;
  pbl_test_assert_eq(recent_apps_get_launch_place(), 42);
  s_reason = APP_LAUNCH_TIMELINE_ACTION;
  pbl_test_assert_eq(recent_apps_get_launch_place(), 0);
}
