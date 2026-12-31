/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

//! At this rate, the 240 Hz of the vibration motor do not look like a slow movement
#define FLICK_SAMPLE_RATE_HZ 100
//! Samples averaged, which cancels most of the vibration motor
#define FLICK_FILTER_SAMPLES 8
//! Samples in a row the display has to be turned away for, then back
#define FLICK_AWAY_SAMPLES 4
#define FLICK_BACK_SAMPLES 6
//! The display has to be turned away by this sample, and stay away for no longer than this
#define FLICK_AWAY_BY_SAMPLES  30
#define FLICK_AWAY_MAX_SAMPLES 45

typedef enum {
  FlickWaiting, //!< add another sample
  FlickSeen,    //!< the wrist was turned away and back
  FlickNone,    //!< the movement was something else
} FlickResult;

typedef struct {
  int16_t x;
  int16_t y;
  int16_t z;
} FlickSample;

typedef struct {
  FlickSample base; //!< before the movement
  int32_t base_yz;  //!< length of its Y and Z
  FlickSample window[FLICK_FILTER_SAMPLES];
  uint8_t samples;
  uint8_t away;
  uint8_t back;
  uint8_t turned_at; //!< sample the display was turned away at, 0 if not yet
} FlickState;

//! @return True if the display can be seen, so that a flick can start from there. In mg, with X to
//!         the right, Y to 12 o'clock and Z out of the display.
bool flick_can_start(const FlickSample *sample);

//! Start over for a new movement, from the position before it
void flick_start(FlickState *state, const FlickSample *base);

//! Add a sample
FlickResult flick_add(FlickState *state, const FlickSample *sample);

//! @return The average of the last samples
FlickSample flick_get_position(const FlickState *state);
