/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "fake_pfs.h"
#include "fake_spi_flash.h"

#include <pbl/kernel/work.h>

#include <pbl_test.h>
#include <pebble/process_management/kept_apps.h>

extern bool s_loaded;
static struct pbl_work *s_work;

bool pbl_work_submit(struct pbl_workq *q, struct pbl_work *work) {
  s_work = work;
  return true;
}

static bool prv_set(uint8_t app, bool keep) {
  const bool done = kept_apps_set(&(Uuid){.byte15 = app}, keep);
  if (s_work) {
    s_work->fn(s_work);
    s_work = nullptr;
  }
  return done;
}

static bool prv_is_kept(uint8_t app) {
  return kept_apps_contains(&(Uuid){.byte15 = app});
}

PBL_TEST_SETUP(kept_apps) {
  fake_spi_flash_init(0, 0x1000000);
  fake_pfs_mount();
  s_work = nullptr;
  s_loaded = false;
}

PBL_TEST(kept_apps, survives_a_restart) {
  pbl_test_assert(!kept_apps_any());
  pbl_test_assert(prv_set(1, true));
  pbl_test_assert(prv_set(2, true));
  pbl_test_assert(prv_set(3, true));
  pbl_test_assert(prv_set(1, false));
  s_loaded = false;
  pbl_test_assert(kept_apps_any());
  pbl_test_assert(!prv_is_kept(1));
  pbl_test_assert(prv_is_kept(2));
  pbl_test_assert(prv_is_kept(3));
}

PBL_TEST(kept_apps, last_one_removed) {
  prv_set(1, true);
  prv_set(1, false);
  s_loaded = false;
  pbl_test_assert(!kept_apps_any());
}

PBL_TEST(kept_apps, same_again_is_not_stored) {
  prv_set(1, true);
  pbl_test_assert(kept_apps_set(&(Uuid){.byte15 = 1}, true));
  pbl_test_assert(kept_apps_set(&(Uuid){.byte15 = 2}, false));
  pbl_test_assert(s_work == nullptr);
}

PBL_TEST(kept_apps, no_room_for_one_more) {
  for (uint8_t app = 1; app <= KEPT_APPS_MAX; app++) {
    pbl_test_assert(prv_set(app, true));
  }
  pbl_test_assert(!prv_set(KEPT_APPS_MAX + 1, true));
  pbl_test_assert(!prv_is_kept(KEPT_APPS_MAX + 1));
  pbl_test_assert(prv_set(1, true));
  pbl_test_assert(prv_set(1, false));
  pbl_test_assert(prv_set(KEPT_APPS_MAX + 1, true));
}
