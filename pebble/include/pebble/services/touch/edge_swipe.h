/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <pebble/graphics/ui/touch_event.h>

/**
 * @defgroup services_touch_edge_swipe Edge swipes
 * @ingroup services_touch
 * @brief Slides into the display from its edges, which open and close system apps.
 *
 * Main asks this before it passes a touch on. They work on the watchface, and in the apps that
 * allow them.
 * @{
 */

/** @brief A touch has to start this close to the edge. */
#define EDGE_SWIPE_ZONE_PX 20
/** @brief Travel that takes the touch from the app. Has to be less than what starts a pan. */
#define EDGE_SWIPE_CLAIM_PX 8
/** @brief Travel that completes the swipe. */
#define EDGE_SWIPE_OPEN_PX 45

/** @brief Launch arguments, with APP_LAUNCH_USER, of an app that a swipe opens over another. */
#define EDGE_SWIPE_LAUNCH_ARGS ((const void *)1)

/** @brief Edges that a swipe starts from, as a mask. */
typedef enum EdgeSwipeEdge {
  EdgeSwipeEdge_None = 0,
  /** Opens the notifications. */
  EdgeSwipeEdge_Top = 1 << 0,
  /** Opens the control center. */
  EdgeSwipeEdge_Left = 1 << 1,
  /** Closes the app. */
  EdgeSwipeEdge_Right = 1 << 2,
  /** Switches between the watchface and the launcher, and closes an app. */
  EdgeSwipeEdge_Bottom = 1 << 3,
} EdgeSwipeEdge;

/** @brief What to do with a touch. */
typedef enum EdgeSwipeResult {
  /** It is not an edge swipe: pass it on. */
  EdgeSwipeResult_Pass,
  /** The swipe takes over: cancel what the app made of the touch so far. */
  EdgeSwipeResult_Claim,
  /** It belongs to a swipe: do not pass it on. */
  EdgeSwipeResult_Swallow,
  /** The swipe is complete: act on edge_swipe_get_edge(). */
  EdgeSwipeResult_Complete,
} EdgeSwipeResult;

#ifdef CONFIG_TOUCH_EDGE_SWIPES

/**
 * @brief Follow a touch. Runs on Main.
 *
 * @param touch Touch, in display coordinates.
 * @param edges Mask of the edges whose swipes may start or go on.
 * @return What to do with the touch.
 */
EdgeSwipeResult edge_swipe_handle_touch(const TouchEvent *touch, uint8_t edges);

/** @return The edge of the swipe that completed. */
EdgeSwipeEdge edge_swipe_get_edge(void);

/**
 * @brief Allow edge swipes in the running app, until it exits.
 *
 * @param edges Mask of the edges, while the app shows a screen that they may leave.
 */
void edge_swipe_set_app_edges(uint8_t edges);

/** @return Mask of the edges that the running app allows. */
uint8_t edge_swipe_get_app_edges(void);

#else

static inline void edge_swipe_set_app_edges(uint8_t edges) {
  (void)edges;
}

#endif

/** @brief Allow the swipes to the notifications, the control center and the watchface, or none. */
static inline void edge_swipe_set_app_allowed(bool allowed) {
  edge_swipe_set_app_edges(allowed ? (EdgeSwipeEdge_Top | EdgeSwipeEdge_Left | EdgeSwipeEdge_Bottom)
                                   : EdgeSwipeEdge_None);
}

/** @} */
