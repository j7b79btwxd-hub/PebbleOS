/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl_test.h>
#include <pebble/applib/platform.h>
#include <pebble/services/touch/edge_swipe.h>

static uint8_t s_allowed;

static EdgeSwipeResult prv_touch(TouchEventType type, int16_t x, int16_t y) {
  return edge_swipe_handle_touch(&(TouchEvent){.type = type, .x = x, .y = y}, s_allowed);
}

static EdgeSwipeResult prv_down(int16_t x, int16_t y) {
  return prv_touch(TouchEvent_Touchdown, x, y);
}

static EdgeSwipeResult prv_move(int16_t x, int16_t y) {
  return prv_touch(TouchEvent_PositionUpdate, x, y);
}

static EdgeSwipeResult prv_up(void) {
  return prv_touch(TouchEvent_Liftoff, 0, 0);
}

PBL_TEST_SETUP(edge_swipe) {
  s_allowed = EdgeSwipeEdge_Top | EdgeSwipeEdge_Left | EdgeSwipeEdge_Right | EdgeSwipeEdge_Bottom;
  prv_up();
}

PBL_TEST(edge_swipe, from_top) {
  pbl_test_assert_eq(prv_down(130, 5), EdgeSwipeResult_Pass);
  pbl_test_assert_eq(prv_move(130, 9), EdgeSwipeResult_Pass);
  pbl_test_assert_eq(prv_move(131, 15), EdgeSwipeResult_Claim);
  pbl_test_assert_eq(prv_move(131, 30), EdgeSwipeResult_Swallow);
  pbl_test_assert_eq(prv_move(131, 50), EdgeSwipeResult_Complete);
  pbl_test_assert_eq(edge_swipe_get_edge(), EdgeSwipeEdge_Top);
  // Once only, and the rest of the touch reaches nobody
  pbl_test_assert_eq(prv_move(131, 90), EdgeSwipeResult_Swallow);
  pbl_test_assert_eq(prv_up(), EdgeSwipeResult_Swallow);
  pbl_test_assert_eq(prv_down(130, 130), EdgeSwipeResult_Pass);
}

PBL_TEST(edge_swipe, from_left) {
  prv_down(5, 130);
  pbl_test_assert_eq(prv_move(15, 131), EdgeSwipeResult_Claim);
  pbl_test_assert_eq(prv_move(50, 131), EdgeSwipeResult_Complete);
  pbl_test_assert_eq(edge_swipe_get_edge(), EdgeSwipeEdge_Left);
}

PBL_TEST(edge_swipe, fast_swipe_opens_at_once) {
  prv_down(5, 130);
  pbl_test_assert_eq(prv_move(80, 131), EdgeSwipeResult_Complete);
  pbl_test_assert_eq(edge_swipe_get_edge(), EdgeSwipeEdge_Left);
}

PBL_TEST(edge_swipe, corner_goes_by_direction) {
  prv_down(5, 5);
  pbl_test_assert_eq(prv_move(6, 60), EdgeSwipeResult_Complete);
  pbl_test_assert_eq(edge_swipe_get_edge(), EdgeSwipeEdge_Top);
  prv_up();
  prv_down(5, 5);
  pbl_test_assert_eq(prv_move(60, 6), EdgeSwipeResult_Complete);
  pbl_test_assert_eq(edge_swipe_get_edge(), EdgeSwipeEdge_Left);
}

PBL_TEST(edge_swipe, short_swipe_does_nothing) {
  prv_down(130, 5);
  pbl_test_assert_eq(prv_move(130, 25), EdgeSwipeResult_Claim);
  pbl_test_assert_eq(prv_up(), EdgeSwipeResult_Swallow);
}

PBL_TEST(edge_swipe, tap_at_the_edge_is_passed_on) {
  prv_down(5, 130);
  pbl_test_assert_eq(prv_move(8, 131), EdgeSwipeResult_Pass);
  pbl_test_assert_eq(prv_up(), EdgeSwipeResult_Pass);
}

PBL_TEST(edge_swipe, scrolling_along_the_edge_is_passed_on) {
  prv_down(5, 130);
  pbl_test_assert_eq(prv_move(5, 118), EdgeSwipeResult_Pass);
  // The list has the touch now
  pbl_test_assert_eq(prv_move(90, 118), EdgeSwipeResult_Pass);
  pbl_test_assert_eq(prv_up(), EdgeSwipeResult_Pass);
}

PBL_TEST(edge_swipe, starts_away_from_the_edges) {
  prv_down(EDGE_SWIPE_ZONE_PX, EDGE_SWIPE_ZONE_PX);
  pbl_test_assert_eq(prv_move(EDGE_SWIPE_ZONE_PX, 150), EdgeSwipeResult_Pass);
}

PBL_TEST(edge_swipe, not_allowed) {
  TouchEvent touch = {.type = TouchEvent_Touchdown, .x = 130, .y = 5};
  pbl_test_assert_eq(edge_swipe_handle_touch(&touch, EdgeSwipeEdge_None), EdgeSwipeResult_Pass);
  pbl_test_assert_eq(prv_move(130, 90), EdgeSwipeResult_Pass);
}

PBL_TEST(edge_swipe, interrupted) {
  // A notification pops up during the swipe
  prv_down(130, 5);
  prv_move(130, 15);
  TouchEvent touch = {.type = TouchEvent_PositionUpdate, .x = 130, .y = 90};
  pbl_test_assert_eq(edge_swipe_handle_touch(&touch, EdgeSwipeEdge_None), EdgeSwipeResult_Swallow);
  pbl_test_assert_eq(prv_move(130, 120), EdgeSwipeResult_Swallow);
  pbl_test_assert_eq(prv_up(), EdgeSwipeResult_Swallow);
}

PBL_TEST(edge_swipe, from_bottom_and_right) {
  prv_down(PBL_DISPLAY_WIDTH / 2, PBL_DISPLAY_HEIGHT - 3);
  pbl_test_assert_eq(prv_move(PBL_DISPLAY_WIDTH / 2, PBL_DISPLAY_HEIGHT - 60),
                     EdgeSwipeResult_Complete);
  pbl_test_assert_eq(edge_swipe_get_edge(), EdgeSwipeEdge_Bottom);
  prv_up();
  prv_down(PBL_DISPLAY_WIDTH - 3, 80);
  pbl_test_assert_eq(prv_move(PBL_DISPLAY_WIDTH - 60, 80), EdgeSwipeResult_Complete);
  pbl_test_assert_eq(edge_swipe_get_edge(), EdgeSwipeEdge_Right);
}

PBL_TEST(edge_swipe, other_edges_are_passed_on) {
  s_allowed = EdgeSwipeEdge_Bottom;
  prv_down(70, 5);
  pbl_test_assert_eq(prv_move(70, 90), EdgeSwipeResult_Pass);
}
