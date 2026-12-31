/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

//! Time between readings after a movement, and how many are taken at most
#define RAISE_READ_INTERVAL_MS 100
#define RAISE_MAX_READS        12
//! After this many movements in a row that were no raise, e.g. while walking, the same time is
//! covered with half of the readings
#define RAISE_BUSY_AFTER 3
//! Readings in a row the watch has to be held up for
#define RAISE_POSE_READS 2
//! Unchanged readings in a row that end them early, as the movement is over
#define RAISE_STILL_READS 3

//! While the watch is held up: time between readings, and readings in a row that end it
#define RAISE_HOLD_INTERVAL_MS 500
#define RAISE_LOWERED_READS    2
//! The longest hold, two minutes, as a watch may also rest in the viewing pose, e.g. on a stand
#define RAISE_MAX_HOLD_READS 240

//! The viewing pose, in mg
typedef struct {
  int16_t tilt_min; //!< towards the face
  int16_t side_max; //!< to the left or right
} RaiseLimits;

typedef enum {
  RaiseWaiting, //!< take another reading
  RaiseSeen,    //!< the watch is held up to be read
  RaiseNone,    //!< the movement was something else
} RaiseResult;

typedef struct {
  uint8_t reads;
  uint8_t misses; //!< movements in a row that were no raise
  uint8_t in_pose;
  uint8_t hold_reads;
  uint8_t lowered;
  uint8_t still;
  bool in_view; //!< in the viewing pose since the last raise: it has to leave it first
  int16_t x;
  int16_t y;
  int16_t z;
} RaiseState;

//! @return True if the watch is held as when reading it: display tilted towards the face, not
//!         sideways. In mg, with X to the right, Y to 12 o'clock and Z out of the display.
bool raise_is_viewing_pose(const RaiseLimits *limits, int16_t x, int16_t y, int16_t z);

//! Start over for a new movement
void raise_start(RaiseState *state);

//! @return Time until the next reading, in ms
uint32_t raise_get_interval_ms(const RaiseState *state);

//! Add a reading
RaiseResult raise_add(RaiseState *state, const RaiseLimits *limits, int16_t x, int16_t y,
                      int16_t z);

//! Add a reading after \ref RaiseSeen, while the light is kept on
//! @return False once the watch is lowered, or was held for too long
bool raise_hold(RaiseState *state, const RaiseLimits *limits, int16_t x, int16_t y, int16_t z);
