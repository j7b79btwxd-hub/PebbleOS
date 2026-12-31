/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "flick_core.h"

#include <stdlib.h>

#include <pbl/util/math.h>

// Positions the display can be seen in, in mg
#define START_X_MAX 600
#define START_Y_MIN (-950)
#define START_Y_MAX 300
#define START_Z_MAX (-300)

// Turned away: at least 35 degrees around the forearm, tan(35) = 0.7
#define AWAY_TAN_X10 7
#define AWAY_MIN_MG  400
// Most change along the forearm, which stays level in a flick
#define AWAY_X_MAX 700
#define BACK_X_MAX 350
// Turned back: within 25 degrees, tan(25) = 0.47
#define BACK_TAN_X100 47

bool flick_can_start(const FlickSample *sample) {
  return abs(sample->x) <= START_X_MAX && sample->y >= START_Y_MIN && sample->y <= START_Y_MAX &&
         sample->z <= START_Z_MAX;
}

void flick_start(FlickState *state, const FlickSample *base) {
  *state = (FlickState){
    .base = *base,
    .base_yz = integer_sqrt((int64_t)base->y * base->y + (int32_t)base->z * base->z),
  };
  for (int i = 0; i < FLICK_FILTER_SAMPLES; i++) {
    state->window[i] = *base;
  }
}

FlickSample flick_get_position(const FlickState *state) {
  int32_t x = 0;
  int32_t y = 0;
  int32_t z = 0;
  for (int i = 0; i < FLICK_FILTER_SAMPLES; i++) {
    x += state->window[i].x;
    y += state->window[i].y;
    z += state->window[i].z;
  }
  return (FlickSample){
    .x = (int16_t)(x / FLICK_FILTER_SAMPLES),
    .y = (int16_t)(y / FLICK_FILTER_SAMPLES),
    .z = (int16_t)(z / FLICK_FILTER_SAMPLES),
  };
}

FlickResult flick_add(FlickState *state, const FlickSample *sample) {
  state->window[state->samples % FLICK_FILTER_SAMPLES] = *sample;
  state->samples++;

  const FlickSample pos = flick_get_position(state);
  const FlickSample *base = &state->base;
  // Cosine and sine of the turn around the forearm, times both lengths. Away from the face is
  // positive.
  const int32_t dot = (int32_t)base->y * pos.y + (int32_t)base->z * pos.z;
  const int32_t cross = (int32_t)base->y * pos.z - (int32_t)base->z * pos.y;
  const int32_t x_change = abs(pos.x - base->x);

  if (state->turned_at == 0) {
    const bool away = cross >= AWAY_MIN_MG * state->base_yz && cross >= dot / 10 * AWAY_TAN_X10 &&
                      x_change <= AWAY_X_MAX;
    state->away = away ? state->away + 1 : 0;
    if (state->away >= FLICK_AWAY_SAMPLES) {
      state->turned_at = state->samples;
      return FlickWaiting;
    }
    return (state->samples < FLICK_AWAY_BY_SAMPLES) ? FlickWaiting : FlickNone;
  }

  const bool back = dot > 0 && abs(cross) <= dot / 100 * BACK_TAN_X100 && x_change <= BACK_X_MAX;
  state->back = back ? state->back + 1 : 0;
  if (state->back >= FLICK_BACK_SAMPLES) {
    return FlickSeen;
  }
  return (state->samples - state->turned_at < FLICK_AWAY_MAX_SAMPLES) ? FlickWaiting : FlickNone;
}
