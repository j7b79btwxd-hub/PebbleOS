/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "raise_core.h"

#include <stdlib.h>

// The viewing pose. Flat on a table is Y = 0, an arm hanging down is mostly X.
#define POSE_Y_MIN (-1100)
#define POSE_Z_MAX 100
//! How far out of the pose the watch has to go before it can be raised again
#define AWAY_SLACK 100
//! How far out of the pose the watch may drift once it is held up
#define HOLD_SLACK 150
//! Change between readings, over all axes, below which the watch is still
#define STILL_DELTA 100

static bool prv_in_pose(const RaiseLimits *limits, int16_t x, int16_t y, int16_t z, int16_t slack) {
  return abs(x) <= limits->side_max + slack && y >= POSE_Y_MIN - slack &&
         y <= -limits->tilt_min + slack && z <= POSE_Z_MAX + slack;
}

bool raise_is_viewing_pose(const RaiseLimits *limits, int16_t x, int16_t y, int16_t z) {
  return prv_in_pose(limits, x, y, z, 0);
}

void raise_start(RaiseState *state) {
  *state = (RaiseState){.misses = state->misses, .in_view = state->in_view};
}

static bool prv_is_busy(const RaiseState *state) {
  return state->misses >= RAISE_BUSY_AFTER;
}

uint32_t raise_get_interval_ms(const RaiseState *state) {
  return prv_is_busy(state) ? 2 * RAISE_READ_INTERVAL_MS : RAISE_READ_INTERVAL_MS;
}

static void prv_count_still(RaiseState *state, int16_t x, int16_t y, int16_t z) {
  const int delta = abs(x - state->x) + abs(y - state->y) + abs(z - state->z);
  state->still = (state->reads > 1 && delta < STILL_DELTA) ? state->still + 1 : 0;
  state->x = x;
  state->y = y;
  state->z = z;
}

RaiseResult raise_add(RaiseState *state, const RaiseLimits *limits, int16_t x, int16_t y,
                      int16_t z) {
  state->reads++;
  prv_count_still(state, x, y, z);
  if (!prv_in_pose(limits, x, y, z, AWAY_SLACK)) {
    state->in_view = false;
  }
  state->in_pose = raise_is_viewing_pose(limits, x, y, z) ? state->in_pose + 1 : 0;
  if (!state->in_view && state->in_pose >= RAISE_POSE_READS) {
    state->misses = 0;
    state->in_view = true;
    return RaiseSeen;
  }
  if (state->still < RAISE_STILL_READS &&
      state->reads < (prv_is_busy(state) ? RAISE_MAX_READS / 2 : RAISE_MAX_READS)) {
    return RaiseWaiting;
  }
  if (!prv_is_busy(state)) {
    state->misses++;
  }
  return RaiseNone;
}

bool raise_hold(RaiseState *state, const RaiseLimits *limits, int16_t x, int16_t y, int16_t z) {
  state->hold_reads++;
  state->lowered = prv_in_pose(limits, x, y, z, HOLD_SLACK) ? 0 : state->lowered + 1;
  if (state->lowered >= RAISE_LOWERED_READS) {
    state->in_view = false;
    return false;
  }
  return state->hold_reads < limits->max_hold_reads;
}
