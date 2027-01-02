/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "apps/common/services/light/raise_core.h"

#include <pbl_test.h>

static RaiseState s_state;
static const RaiseLimits s_limits = {.tilt_min = 208, .side_max = 500, .max_hold_reads = 4};

static RaiseResult prv_read_all(int16_t x, int16_t y, int16_t z, int *reads) {
  RaiseResult result = RaiseWaiting;
  *reads = 0;
  raise_start(&s_state);
  while (result == RaiseWaiting) {
    result = raise_add(&s_state, &s_limits, x, y, z);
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
  s_state = (RaiseState){0};
  for (int i = 0; i <= RAISE_BUSY_AFTER; i++) {
    const int max = (i < RAISE_BUSY_AFTER) ? RAISE_MAX_READS : RAISE_MAX_READS / 2;
    raise_start(&s_state);
    for (int read = 1; read <= max; read++) {
      // An arm that swings
      const RaiseResult result = raise_add(&s_state, &s_limits, -900, (read % 2) ? 400 : 0, 0);
      pbl_test_assert_eq(result, (read < max) ? RaiseWaiting : RaiseNone);
    }
  }
  pbl_test_assert_eq(raise_get_interval_ms(&s_state), 2 * RAISE_READ_INTERVAL_MS);

  int reads;
  pbl_test_assert_eq(prv_read_all(0, -500, -860, &reads), RaiseSeen);
  pbl_test_assert_eq(raise_get_interval_ms(&s_state), RAISE_READ_INTERVAL_MS);
}

// Readings end early once the watch is still
PBL_TEST(raise, stops_when_still) {
  int reads;
  s_state = (RaiseState){0};
  pbl_test_assert_eq(prv_read_all(-1000, 0, 0, &reads), RaiseNone);
  pbl_test_assert_eq(reads, 1 + RAISE_STILL_READS);
}

// Small movements of a watch that rests in the pose, e.g. while typing, are no raise
PBL_TEST(raise, has_to_leave_the_pose_first) {
  int reads;
  s_state = (RaiseState){0};
  pbl_test_assert_eq(prv_read_all(0, -500, -860, &reads), RaiseSeen);
  pbl_test_assert_eq(prv_read_all(0, -450, -890, &reads), RaiseNone);
  // Just out of the pose
  pbl_test_assert_eq(prv_read_all(0, -150, -980, &reads), RaiseNone);
  pbl_test_assert_eq(prv_read_all(0, -500, -860, &reads), RaiseNone);

  pbl_test_assert_eq(prv_read_all(0, 0, -1000, &reads), RaiseNone);
  pbl_test_assert_eq(prv_read_all(0, -500, -860, &reads), RaiseSeen);
}

PBL_TEST(raise, hold_ends_when_lowered) {
  int reads;
  s_state = (RaiseState){0};
  pbl_test_assert_eq(prv_read_all(0, -500, -860, &reads), RaiseSeen);
  pbl_test_assert(raise_hold(&s_state, &s_limits, 0, -500, -860));
  pbl_test_assert(raise_hold(&s_state, &s_limits, -1000, 0, 0));
  pbl_test_assert(!raise_hold(&s_state, &s_limits, -1000, 0, 0));
  // It can be raised again
  pbl_test_assert_eq(prv_read_all(0, -500, -860, &reads), RaiseSeen);
}

PBL_TEST(raise, hold_ends_after_its_longest_time) {
  int reads;
  s_state = (RaiseState){0};
  pbl_test_assert_eq(prv_read_all(0, -500, -860, &reads), RaiseSeen);
  for (int i = 1; i < s_limits.max_hold_reads; i++) {
    pbl_test_assert(raise_hold(&s_state, &s_limits, 0, -500, -860));
  }
  pbl_test_assert(!raise_hold(&s_state, &s_limits, 0, -500, -860));
  // Not lowered
  pbl_test_assert(s_state.in_view);
}

PBL_TEST(raise, limits_can_be_changed) {
  const RaiseLimits strict = {.tilt_min = 600, .side_max = 300};
  pbl_test_assert(raise_is_viewing_pose(&s_limits, 0, -500, -860));
  pbl_test_assert(!raise_is_viewing_pose(&strict, 0, -500, -860));
  pbl_test_assert(raise_is_viewing_pose(&s_limits, -400, -650, -650));
  pbl_test_assert(!raise_is_viewing_pose(&strict, -400, -650, -650));
}
