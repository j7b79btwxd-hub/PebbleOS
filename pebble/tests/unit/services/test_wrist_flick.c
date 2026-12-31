/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "apps/common/services/wrist_flick/flick_core.h"

#include <math.h>

#include <pbl_test.h>

#define PI     3.14159265358979
#define DEG(a) ((a) * PI / 180)
//! Distance of the accelerometer from the axis of the forearm, in m
#define RADIUS 0.03
#define TILT   25

typedef struct {
  double turn_deg; //!< Away from the face is positive
  double turn_s;   //!< There and back
  double hold_s;   //!< Time spent turned away
  double vibe_g;
  double vibe_hz;
} Movement;

static double prv_angle(const Movement *m, double t) {
  const double half = m->turn_s / 2;
  if (t > half) {
    t = fmax(half, t - m->hold_s);
  }
  if (t < 0 || t > m->turn_s) {
    return 0;
  }
  return DEG(m->turn_deg) * (1 - cos(2 * PI * t / m->turn_s)) / 2;
}

//! What an accelerometer on the wrist measures, with the forces of the movement
static FlickSample prv_measure(const Movement *m, double t) {
  const double dt = 1e-3;
  const double before = prv_angle(m, t - dt);
  const double now = prv_angle(m, t);
  const double after = prv_angle(m, t + dt);
  const double speed = (after - before) / (2 * dt);
  const double accel = (after - 2 * now + before) / (dt * dt);
  const double angle = now - DEG(TILT);
  const double vibe = m->vibe_g * sin(2 * PI * m->vibe_hz * t);
  return (FlickSample){
    .x = (int16_t)(vibe * 500),
    .y = (int16_t)((sin(angle) - accel * RADIUS / 9.81 + vibe) * 1000),
    .z = (int16_t)((-cos(angle) + speed * speed * RADIUS / 9.81 + vibe * 0.7) * 1000),
  };
}

static FlickResult prv_run(const Movement *m) {
  FlickState state;
  const FlickSample base = prv_measure(&(Movement){.turn_s = 1}, -1);
  pbl_test_assert(flick_can_start(&base));
  flick_start(&state, &base);
  // The accelerometer needs a moment to find the movement
  double t = 0.08;
  FlickResult result = FlickWaiting;
  for (int i = 0; result == FlickWaiting; i++) {
    pbl_test_assert(i <= FLICK_AWAY_BY_SAMPLES + FLICK_AWAY_MAX_SAMPLES);
    const FlickSample sample = prv_measure(m, t);
    result = flick_add(&state, &sample);
    t += 1.0 / FLICK_SAMPLE_RATE_HZ;
  }
  return result;
}

PBL_TEST(wrist_flick, sees_flicks) {
  for (int deg = 45; deg <= 105; deg += 15) {
    for (int ms = 300; ms <= 600; ms += 50) {
      const Movement m = {.turn_deg = deg, .turn_s = ms / 1000.0};
      pbl_test_assert_eq(prv_run(&m), FlickSeen);
    }
  }
}

PBL_TEST(wrist_flick, sees_flicks_while_vibrating) {
  for (int hz = 220; hz <= 260; hz++) {
    const Movement m = {.turn_deg = 75, .turn_s = 0.4, .vibe_g = 1, .vibe_hz = hz};
    pbl_test_assert_eq(prv_run(&m), FlickSeen);
  }
}

// The motor of both watches is tuned to 240 Hz, 20 Hz more or less
PBL_TEST(wrist_flick, ignores_vibrations) {
  for (int hz = 220; hz <= 260; hz++) {
    for (int g = 1; g <= 3; g++) {
      const Movement m = {.turn_s = 1, .vibe_g = g, .vibe_hz = hz};
      pbl_test_assert_eq(prv_run(&m), FlickNone);
    }
  }
}

PBL_TEST(wrist_flick, ignores_other_turns) {
  // Towards the face
  pbl_test_assert_eq(prv_run(&(Movement){.turn_deg = -75, .turn_s = 0.4}), FlickNone);
  // Too small
  pbl_test_assert_eq(prv_run(&(Movement){.turn_deg = 20, .turn_s = 0.5}), FlickNone);
  // Too slow
  pbl_test_assert_eq(prv_run(&(Movement){.turn_deg = 75, .turn_s = 1.2}), FlickNone);
  // The arm goes down and stays there
  pbl_test_assert_eq(prv_run(&(Movement){.turn_deg = 75, .turn_s = 0.4, .hold_s = 5}), FlickNone);
}

PBL_TEST(wrist_flick, ignores_a_lowered_arm) {
  FlickState state;
  flick_start(&state, &(FlickSample){.y = -400, .z = -900});
  FlickResult result = FlickWaiting;
  while (result == FlickWaiting) {
    result = flick_add(&state, &(FlickSample){.x = -950, .y = 200, .z = -100});
  }
  pbl_test_assert_eq(result, FlickNone);
}

PBL_TEST(wrist_flick, starts_where_the_display_is_seen) {
  pbl_test_assert(flick_can_start(&(FlickSample){.y = -500, .z = -860}));
  pbl_test_assert(flick_can_start(&(FlickSample){.z = -1000}));
  pbl_test_assert(!flick_can_start(&(FlickSample){.x = -1000}));
  pbl_test_assert(!flick_can_start(&(FlickSample){.z = 1000}));
}
