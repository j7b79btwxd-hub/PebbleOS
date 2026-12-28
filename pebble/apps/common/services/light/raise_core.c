/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "raise_core.h"

// The viewing pose. Flat on a table is Y = 0, an arm hanging down is mostly X.
#define POSE_X_MAX 400
#define POSE_Y_MIN (-1100)
#define POSE_Y_MAX (-250)
#define POSE_Z_MAX 100
//! How far out of the pose the watch may drift once it is held up
#define HOLD_SLACK 150

static bool prv_in_pose(int16_t x, int16_t y, int16_t z, int16_t slack) {
  return x >= -POSE_X_MAX - slack && x <= POSE_X_MAX + slack && y >= POSE_Y_MIN - slack &&
         y <= POSE_Y_MAX + slack && z <= POSE_Z_MAX + slack;
}

bool raise_is_viewing_pose(int16_t x, int16_t y, int16_t z) {
  return prv_in_pose(x, y, z, 0);
}

void raise_start(RaiseState *state) {
  *state = (RaiseState){.misses = state->misses};
}

static bool prv_is_busy(const RaiseState *state) {
  return state->misses >= RAISE_BUSY_AFTER;
}

static void prv_count_miss(RaiseState *state) {
  if (!prv_is_busy(state)) {
    state->misses++;
  }
}

bool raise_moved_again(RaiseState *state) {
  if (prv_is_busy(state)) {
    return false;
  }
  prv_count_miss(state);
  return true;
}

uint32_t raise_get_interval_ms(const RaiseState *state) {
  return prv_is_busy(state) ? 2 * RAISE_READ_INTERVAL_MS : RAISE_READ_INTERVAL_MS;
}

RaiseResult raise_add(RaiseState *state, int16_t x, int16_t y, int16_t z) {
  state->reads++;
  state->in_pose = raise_is_viewing_pose(x, y, z) ? state->in_pose + 1 : 0;
  if (state->in_pose >= RAISE_POSE_READS) {
    state->misses = 0;
    return RaiseSeen;
  }
  if (state->reads < (prv_is_busy(state) ? RAISE_MAX_READS / 2 : RAISE_MAX_READS)) {
    return RaiseWaiting;
  }
  prv_count_miss(state);
  return RaiseNone;
}

bool raise_hold(RaiseState *state, int16_t x, int16_t y, int16_t z) {
  state->hold_reads++;
  state->lowered = prv_in_pose(x, y, z, HOLD_SLACK) ? 0 : state->lowered + 1;
  return state->lowered < RAISE_LOWERED_READS && state->hold_reads < RAISE_MAX_HOLD_READS;
}
