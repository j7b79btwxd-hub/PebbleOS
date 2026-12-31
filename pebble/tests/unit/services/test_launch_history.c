/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "fake_pfs.h"
#include "fake_spi_flash.h"

#include <pbl/kernel/work.h>

#include <pbl_test.h>
#include <pebble/process_management/launch_history.h>

extern bool s_loaded;
static struct pbl_work *s_work;

bool pbl_work_submit(struct pbl_workq *q, struct pbl_work *work) {
  s_work = work;
  return true;
}

static void prv_run_work(void) {
  if (s_work) {
    s_work->fn(s_work);
    s_work = nullptr;
  }
}

static void prv_open(uint8_t app) {
  launch_history_record(&(Uuid){.byte15 = app});
  prv_run_work();
}

static int prv_rank(uint8_t app) {
  return launch_history_rank(&(Uuid){.byte15 = app});
}

PBL_TEST_SETUP(launch_history) {
  fake_spi_flash_init(0, 0x1000000);
  fake_pfs_mount();
  s_work = nullptr;
  s_loaded = false;
}

PBL_TEST(launch_history, last_opened_first) {
  pbl_test_assert_eq(prv_rank(1), -1);
  prv_open(1);
  prv_open(2);
  prv_open(3);
  prv_open(1);
  pbl_test_assert_eq(prv_rank(1), 0);
  pbl_test_assert_eq(prv_rank(3), 1);
  pbl_test_assert_eq(prv_rank(2), 2);
  pbl_test_assert_eq(prv_rank(4), -1);
}

PBL_TEST(launch_history, survives_a_restart) {
  prv_open(1);
  prv_open(2);
  s_loaded = false;
  pbl_test_assert_eq(prv_rank(2), 0);
  pbl_test_assert_eq(prv_rank(1), 1);
  pbl_test_assert_eq(prv_rank(3), -1);
}

PBL_TEST(launch_history, forgets_the_oldest) {
  for (uint8_t app = 0; app <= LAUNCH_HISTORY_MAX; app++) {
    prv_open(app + 1);
  }
  pbl_test_assert_eq(prv_rank(1), -1);
  pbl_test_assert_eq(prv_rank(2), LAUNCH_HISTORY_MAX - 1);
  pbl_test_assert_eq(prv_rank(LAUNCH_HISTORY_MAX + 1), 0);
}

PBL_TEST(launch_history, same_app_again_is_not_stored) {
  prv_open(1);
  launch_history_record(&(Uuid){.byte15 = 1});
  pbl_test_assert(s_work == nullptr);
}

PBL_TEST(launch_history, install_counts_once) {
  prv_open(1);
  launch_history_record_install(&(Uuid){.byte15 = 2});
  pbl_test_assert_eq(prv_rank(2), 0);
  // Sent again by the phone
  launch_history_record_install(&(Uuid){.byte15 = 1});
  pbl_test_assert_eq(prv_rank(1), 1);
}

PBL_TEST(launch_history, removed_app_is_forgotten) {
  prv_open(1);
  prv_open(2);
  prv_open(3);
  launch_history_forget(&(Uuid){.byte15 = 2});
  prv_run_work();
  s_loaded = false;
  pbl_test_assert_eq(prv_rank(3), 0);
  pbl_test_assert_eq(prv_rank(2), -1);
  pbl_test_assert_eq(prv_rank(1), 1);
  launch_history_record_install(&(Uuid){.byte15 = 2});
  pbl_test_assert_eq(prv_rank(2), 0);
}
