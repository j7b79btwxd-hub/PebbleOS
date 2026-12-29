/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stdbool.h>

#include <pebble/graphics/ui/touch_event.h>

/**
 * @defgroup services_touch_edge_swipe Edge swipes
 * @ingroup services_touch
 * @brief Slides into the display from its top or left edge, which open system apps.
 *
 * Main asks this before it passes a touch on. They work on the watchface, and in the apps that
 * allow them.
 * @{
 */

/** @brief A touch has to start this close to the edge. */
#define EDGE_SWIPE_ZONE_PX 30
/** @brief Travel that takes the touch from the app. Has to be less than what starts a pan. */
#define EDGE_SWIPE_CLAIM_PX 8
/** @brief Travel that completes the swipe. */
#define EDGE_SWIPE_OPEN_PX 45

/** @brief What to do with a touch. */
typedef enum EdgeSwipeResult {
  /** It is not an edge swipe: pass it on. */
  EdgeSwipeResult_Pass,
  /** The swipe takes over: cancel what the app made of the touch so far. */
  EdgeSwipeResult_Claim,
  /** It belongs to a swipe: do not pass it on. */
  EdgeSwipeResult_Swallow,
  /** The swipe from the top is complete. */
  EdgeSwipeResult_OpenTop,
  /** The swipe from the left is complete. */
  EdgeSwipeResult_OpenLeft,
} EdgeSwipeResult;

#ifdef CONFIG_TOUCH_EDGE_SWIPES

/**
 * @brief Follow a touch. Runs on Main.
 *
 * @param touch Touch, in display coordinates.
 * @param allowed Whether an edge swipe may start or go on.
 * @return What to do with the touch.
 */
EdgeSwipeResult edge_swipe_handle_touch(const TouchEvent *touch, bool allowed);

/**
 * @brief Allow edge swipes in the running app, until it exits.
 *
 * @param allowed True while the app shows a screen that they may leave.
 */
void edge_swipe_set_app_allowed(bool allowed);

/** @return Whether the running app allows edge swipes. */
bool edge_swipe_is_app_allowed(void);

#else

static inline void edge_swipe_set_app_allowed(bool allowed) {
  (void)allowed;
}

#endif

/** @} */
