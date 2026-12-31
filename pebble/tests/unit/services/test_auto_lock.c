/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "services/lock/auto_lock.h"

#include <pbl_test.h>

#define DELAY_MINS 5

static AutoLock s_lock;
static int16_t s_pos[3];

PBL_TEST_SETUP(auto_lock) {
  s_lock = (AutoLock){};
  s_pos[0] = 0;
  s_pos[1] = 0;
  s_pos[2] = -1000;
}

static bool prv_minute(void) {
  return auto_lock_minute(&s_lock) && auto_lock_add_position(&s_lock, s_pos, DELAY_MINS);
}

static void prv_still(int mins) {
  for (int i = 0; i < mins; i++) {
    pbl_test_assert(!prv_minute());
  }
}

PBL_TEST(auto_lock, locks_after_the_delay) {
  prv_still(DELAY_MINS - 1);
  pbl_test_assert(prv_minute());
}

PBL_TEST(auto_lock, use_restarts_the_delay) {
  prv_still(DELAY_MINS - 1);
  auto_lock_note_use(&s_lock);
  // The minute of the use, then the whole delay
  prv_still(DELAY_MINS);
  pbl_test_assert(prv_minute());
}

PBL_TEST(auto_lock, use_needs_no_reading) {
  auto_lock_note_use(&s_lock);
  pbl_test_assert(!auto_lock_minute(&s_lock));
  pbl_test_assert(auto_lock_minute(&s_lock));
}

PBL_TEST(auto_lock, does_not_lock_again_after_an_unlock) {
  prv_still(DELAY_MINS - 1);
  pbl_test_assert(prv_minute());
  // Unlocking is a use
  auto_lock_note_use(&s_lock);
  prv_still(DELAY_MINS);
  pbl_test_assert(prv_minute());
}

PBL_TEST(auto_lock, slow_turns_restart_the_delay) {
  prv_still(DELAY_MINS - 1);
  s_pos[0] = AUTO_LOCK_POSITION_DELTA_MG;
  prv_still(DELAY_MINS);
  pbl_test_assert(prv_minute());
}

PBL_TEST(auto_lock, delay_in_sleep_mode) {
  pbl_test_assert_eq(auto_lock_get_delay_mins(SleepAutoLockNormal, 5), 5);
  pbl_test_assert_eq(auto_lock_get_delay_mins(SleepAutoLockLessLikely, 5), AUTO_LOCK_SLEEP_MINS);
  pbl_test_assert_eq(auto_lock_get_delay_mins(SleepAutoLockLessLikely, 60), 60);
  pbl_test_assert_eq(auto_lock_get_delay_mins(SleepAutoLockNever, 5), 0);
  // Off in the other modes is off here too
  pbl_test_assert_eq(auto_lock_get_delay_mins(SleepAutoLockNormal, 0), 0);
  pbl_test_assert_eq(auto_lock_get_delay_mins(SleepAutoLockLessLikely, 0), 0);
}
