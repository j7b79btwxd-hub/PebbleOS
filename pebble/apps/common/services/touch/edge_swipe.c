/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/util/math.h>

#include <pebble/services/touch/edge_swipe.h>

typedef enum State {
  StateIdle,     //!< The touch is the app's
  StatePossible, //!< It started at an edge
  StateClaimed,  //!< It is a swipe, not far enough yet
  StateDone,     //!< The rest of the touch does nothing
} State;

static State s_state;
static bool s_from_top;
static bool s_from_left;
static int16_t s_start_x;
static int16_t s_start_y;
static bool s_app_allowed;

void edge_swipe_set_app_allowed(bool allowed) {
  s_app_allowed = allowed;
}

bool edge_swipe_is_app_allowed(void) {
  return s_app_allowed;
}

static EdgeSwipeResult prv_touchdown(const TouchEvent *touch) {
  s_start_x = touch->x;
  s_start_y = touch->y;
  s_from_top = touch->y < EDGE_SWIPE_ZONE_PX;
  s_from_left = touch->x < EDGE_SWIPE_ZONE_PX;
  s_state = (s_from_top || s_from_left) ? StatePossible : StateIdle;
  return EdgeSwipeResult_Pass;
}

//! The first clear direction decides, with the same rule as the pan recognizer
static EdgeSwipeResult prv_decide(int32_t dx, int32_t dy) {
  const int32_t adx = PBL_ABS(dx);
  const int32_t ady = PBL_ABS(dy);
  const bool vertical = ady > 2 * adx;
  const bool horizontal = adx > 2 * ady;
  if ((!vertical && !horizontal) || PBL_MAX(adx, ady) < EDGE_SWIPE_CLAIM_PX) {
    return EdgeSwipeResult_Pass;
  }
  s_from_top = s_from_top && vertical && dy > 0;
  s_from_left = s_from_left && horizontal && dx > 0;
  if (!s_from_top && !s_from_left) {
    s_state = StateIdle;
    return EdgeSwipeResult_Pass;
  }
  s_state = StateClaimed;
  return EdgeSwipeResult_Claim;
}

EdgeSwipeResult edge_swipe_handle_touch(const TouchEvent *touch, bool allowed) {
  if (touch->type == TouchEvent_Touchdown) {
    s_state = StateIdle;
    return allowed ? prv_touchdown(touch) : EdgeSwipeResult_Pass;
  }

  if (!allowed) {
    s_state = (s_state >= StateClaimed) ? StateDone : StateIdle;
  }

  if (touch->type == TouchEvent_Liftoff) {
    // Its coordinates mean nothing
    const bool mine = s_state >= StateClaimed;
    s_state = StateIdle;
    return mine ? EdgeSwipeResult_Swallow : EdgeSwipeResult_Pass;
  }

  const int32_t dx = touch->x - s_start_x;
  const int32_t dy = touch->y - s_start_y;
  EdgeSwipeResult result = EdgeSwipeResult_Pass;
  if (s_state == StatePossible) {
    result = prv_decide(dx, dy);
  } else if (s_state != StateIdle) {
    result = EdgeSwipeResult_Swallow;
  }
  if (s_state == StateClaimed && (s_from_top ? dy : dx) >= EDGE_SWIPE_OPEN_PX) {
    s_state = StateDone;
    return s_from_top ? EdgeSwipeResult_OpenTop : EdgeSwipeResult_OpenLeft;
  }
  return result;
}
