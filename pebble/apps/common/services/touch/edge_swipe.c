/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/util/math.h>

#include <pebble/applib/platform.h>
#include <pebble/services/touch/edge_swipe.h>

typedef enum State {
  StateIdle,     //!< The touch is the app's
  StatePossible, //!< It started at an edge
  StateClaimed,  //!< It is a swipe, not far enough yet
  StateDone,     //!< The rest of the touch does nothing
} State;

static State s_state;
static uint8_t s_edges; //!< The edges it may come from, then the one it does
static int16_t s_start_x;
static int16_t s_start_y;
static uint8_t s_app_edges;

void edge_swipe_set_app_edges(uint8_t edges) {
  s_app_edges = edges;
}

uint8_t edge_swipe_get_app_edges(void) {
  return s_app_edges;
}

EdgeSwipeEdge edge_swipe_get_edge(void) {
  return (EdgeSwipeEdge)s_edges;
}

static void prv_touchdown(const TouchEvent *touch, uint8_t edges) {
  s_start_x = touch->x;
  s_start_y = touch->y;
  s_edges = 0;
  s_edges |= (touch->y < EDGE_SWIPE_ZONE_PX) ? EdgeSwipeEdge_Top : 0;
  s_edges |= (touch->x < EDGE_SWIPE_ZONE_PX) ? EdgeSwipeEdge_Left : 0;
  s_edges |= (touch->x >= PBL_DISPLAY_WIDTH - EDGE_SWIPE_ZONE_PX) ? EdgeSwipeEdge_Right : 0;
  s_edges |= (touch->y >= PBL_DISPLAY_HEIGHT - EDGE_SWIPE_ZONE_PX) ? EdgeSwipeEdge_Bottom : 0;
  s_edges &= edges;
  s_state = s_edges ? StatePossible : StateIdle;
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
  if (vertical) {
    s_edges &= (dy > 0) ? EdgeSwipeEdge_Top : EdgeSwipeEdge_Bottom;
  } else {
    s_edges &= (dx > 0) ? EdgeSwipeEdge_Left : EdgeSwipeEdge_Right;
  }
  s_state = s_edges ? StateClaimed : StateIdle;
  return s_edges ? EdgeSwipeResult_Claim : EdgeSwipeResult_Pass;
}

//! @return How far the swipe went into the display
static int32_t prv_travel(int32_t dx, int32_t dy) {
  switch (s_edges) {
    case EdgeSwipeEdge_Top:
      return dy;
    case EdgeSwipeEdge_Bottom:
      return -dy;
    case EdgeSwipeEdge_Left:
      return dx;
    default:
      return -dx;
  }
}

EdgeSwipeResult edge_swipe_handle_touch(const TouchEvent *touch, uint8_t edges) {
  if (touch->type == TouchEvent_Touchdown) {
    prv_touchdown(touch, edges);
    return EdgeSwipeResult_Pass;
  }

  if ((s_edges & edges) == 0) {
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
  if (s_state == StateClaimed && prv_travel(dx, dy) >= EDGE_SWIPE_OPEN_PX) {
    s_state = StateDone;
    return EdgeSwipeResult_Complete;
  }
  return result;
}
