/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "apps/common/services/light/raise_core.h"

#include <pbl_test.h>

static RaiseState s_state;

static RaiseResult prv_read_all(int16_t x, int16_t y, int16_t z, int *reads) {
  RaiseResult result = RaiseWaiting;
  *reads = 0;
  raise_start(&s_state);
  while (result == RaiseWaiting) {
    result = raise_add(&s_state, x, y, z);
    (*reads)++;
  }
  return result;
}

PBL_TEST(raise, seen_when_held_up) {
  int reads;
  s_state = (RaiseState){0};
  pbl_test_assert_eq(prv_read_all(0, -500, -860, &reads), RaiseSeen);
  pbl_test_assert_eq(reads, RAISE_POSE_READS);
}

PBL_TEST(raise, not_flat_or_hanging) {
  int reads;
  s_state = (RaiseState){0};
  pbl_test_assert_eq(prv_read_all(0, 0, -1000, &reads), RaiseNone);
  pbl_test_assert_eq(prv_read_all(-1000, 0, 0, &reads), RaiseNone);
}

// Walking takes fewer readings over the same time, until the next raise.
PBL_TEST(raise, fewer_readings_after_misses) {
  int reads;
  s_state = (RaiseState){0};
  for (int i = 0; i < RAISE_BUSY_AFTER; i++) {
    pbl_test_assert_eq(prv_read_all(-1000, 0, 0, &reads), RaiseNone);
    pbl_test_assert_eq(reads, RAISE_MAX_READS);
  }
  pbl_test_assert_eq(prv_read_all(-1000, 0, 0, &reads), RaiseNone);
  pbl_test_assert_eq(reads, RAISE_MAX_READS / 2);
  pbl_test_assert_eq(raise_get_interval_ms(&s_state), 2 * RAISE_READ_INTERVAL_MS);
  pbl_test_assert(!raise_moved_again(&s_state));

  pbl_test_assert_eq(prv_read_all(0, -500, -860, &reads), RaiseSeen);
  pbl_test_assert_eq(raise_get_interval_ms(&s_state), RAISE_READ_INTERVAL_MS);
  pbl_test_assert(raise_moved_again(&s_state));
}

PBL_TEST(raise, hold_ends_when_lowered) {
  s_state = (RaiseState){0};
  pbl_test_assert(raise_hold(&s_state, 0, -500, -860));
  pbl_test_assert(raise_hold(&s_state, -1000, 0, 0));
  pbl_test_assert(!raise_hold(&s_state, -1000, 0, 0));
}
