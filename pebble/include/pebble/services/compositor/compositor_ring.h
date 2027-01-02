/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <pebble/applib/graphics/framebuffer.h>

/**
 * @defgroup services_compositor_compositor_ring Ring around the display
 * @ingroup services_compositor
 * @brief Thin colored line along the edge of the display, over everything else.
 *
 * It is only in the framebuffer while rows are sent to the display, so nothing else has to know
 * about it. All functions are for Main only.
 * @{
 */

/** @brief Width of the colored line. */
#define COMPOSITOR_RING_COLOR_PX 2
/** @brief Width of the black line that separates it from the content. */
#define COMPOSITOR_RING_GAP_PX 1
/** @brief Width of the optional glow, which has the color of the line and fades out inwards. */
#define COMPOSITOR_RING_GLOW_PX 4
/** @brief Width of the black under the glow, which fades out further in. */
#define COMPOSITOR_RING_SHADE_PX 7

/** @brief Look of the ring. */
typedef struct {
  uint8_t argb;      /**< Color, or 0 for no ring. */
  uint8_t dash_argb; /**< Color of the dashes over the line, or 0 for none. */
  bool glows;        /**< Whether to add the glow and the black under it. */
} CompositorRing;

/**
 * @brief Choose the ring to draw from the next flush on.
 *
 * Use compositor_set_ring() to also show it.
 */
void compositor_ring_set(CompositorRing ring);

/** @brief Whether the display still shows an older ring. */
bool compositor_ring_is_pending(void);

/**
 * @brief Take the ring chosen last, at the start of a flush.
 *
 * @return Whether it changed, so that every row has to be sent.
 */
bool compositor_ring_take(void);

/** @brief Draw the ring over the rows @p y0 to @p y1, and keep what it covers. */
void compositor_ring_apply(FrameBuffer *fb, uint16_t y0, uint16_t y1);

/** @brief Undo compositor_ring_apply(), called with the same rows. */
void compositor_ring_restore(FrameBuffer *fb, uint16_t y0, uint16_t y1);

/** @} */
