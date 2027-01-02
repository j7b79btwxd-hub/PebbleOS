/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <string.h>

#include <pbl/drivers/display.h>
#include <pbl/kernel/malloc.h>
#include <pbl/util/math.h>

#include <pebble/graphics/draw/gcolor_definitions.h>
#include <pebble/services/compositor/compositor_ring.h>

// A round display is a square with corners as large as they get
#if PBL_ROUND
#define CORNER_RADIUS (PBL_DISPLAY_WIDTH / 2)
#else
#define CORNER_RADIUS 7
#endif

#define HALF_WIDTH  (PBL_DISPLAY_WIDTH / 2)
#define HALF_HEIGHT (PBL_DISPLAY_HEIGHT / 2)

//! Columns of a row in the top left quarter, mirrored in the others
typedef struct {
  uint8_t first; //!< First visible pixel, black up to the rounded corner
  uint8_t start; //!< First colored pixel
  uint8_t gap;   //!< First black pixel
  uint8_t end;   //!< First pixel of the content
} RingRow;

typedef struct {
  RingRow rows[HALF_HEIGHT];
  uint8_t saved[]; //!< What the ring covers, for the rows of the flush in a row
} Ring;

static_assert(HALF_WIDTH <= UINT8_MAX);

//! Only allocated while there is a ring
static Ring *s_ring;
static uint8_t s_argb;
static uint8_t s_next_argb;

//! First pixel of a row inside the edge of the display moved inwards, or HALF_WIDTH if none is
static uint8_t prv_edge(uint16_t y, uint16_t inset) {
  if (y < inset) {
    return HALF_WIDTH;
  }
  const int32_t radius = CORNER_RADIUS - inset;
  // All in half pixels, between the centers of pixels and of the corner
  const int32_t dy = 2 * (CORNER_RADIUS - y) - 1;
  if (dy <= 0) {
    return inset;
  }
  const int32_t squared = 4 * radius * radius - dy * dy;
  if (squared <= 0) {
    return HALF_WIDTH;
  }
  // Pixels whose centers are outside: 2x + 1 < 2 * CORNER_RADIUS - dx
  const int32_t outside = 2 * CORNER_RADIUS - 1 - integer_sqrt(squared);
  return (outside > 0) ? PBL_DIV_ROUND_UP(outside, 2) : 0;
}

static RingRow prv_get_row(uint16_t y) {
  RingRow row = {
#if PBL_ROUND
    .first = pbl_display_round_inset(DISPLAY, y),
    .start = pbl_display_round_inset(DISPLAY, y),
#else
    .start = prv_edge(y, 0),
#endif
    .gap = prv_edge(y, COMPOSITOR_RING_COLOR_PX),
    .end = prv_edge(y, COMPOSITOR_RING_COLOR_PX + COMPOSITOR_RING_GAP_PX),
  };
  row.gap = PBL_MAX(row.gap, row.start);
  row.end = PBL_MAX(row.end, row.gap);
  return row;
}

static Ring *prv_create(void) {
  size_t covered = 0;
  for (uint16_t y = 0; y < HALF_HEIGHT; y++) {
    const RingRow row = prv_get_row(y);
    covered += 4U * (row.end - row.first);
  }
  Ring *ring = pbl_malloc(sizeof(*ring) + covered);
  for (uint16_t y = 0; ring != nullptr && y < HALF_HEIGHT; y++) {
    ring->rows[y] = prv_get_row(y);
  }
  return ring;
}

void compositor_ring_set(uint8_t argb) {
  s_next_argb = argb;
}

bool compositor_ring_is_pending(void) {
  return s_next_argb != s_argb;
}

bool compositor_ring_take(void) {
  if (!compositor_ring_is_pending()) {
    return false;
  }
  s_argb = s_next_argb;
  if (s_argb == 0) {
    pbl_free(s_ring);
    s_ring = nullptr;
  } else if (s_ring == nullptr) {
    // Without memory there is no ring until the next color
    s_ring = prv_create();
  }
  return true;
}

static const RingRow *prv_find_row(uint16_t y) {
  return &s_ring->rows[PBL_MIN(y, PBL_DISPLAY_HEIGHT - 1 - y)];
}

void compositor_ring_apply(FrameBuffer *fb, uint16_t y0, uint16_t y1) {
  if (s_ring == nullptr) {
    return;
  }
  uint8_t *saved = s_ring->saved;
  for (uint16_t y = y0; y <= y1; y++) {
    const RingRow *row = prv_find_row(y);
    uint8_t *line = (uint8_t *)framebuffer_get_line(fb, y);
    const size_t covered = row->end - row->first;
    uint8_t *left = &line[row->first];
    uint8_t *right = &line[PBL_DISPLAY_WIDTH - row->end];

    memcpy(saved, left, covered);
    memcpy(saved + covered, right, covered);
    saved += 2 * covered;

    memset(left, GColorBlackARGB8, covered);
    memset(right, GColorBlackARGB8, covered);
    const size_t colored = row->gap - row->start;
    memset(&line[row->start], s_argb, colored);
    memset(&line[PBL_DISPLAY_WIDTH - row->gap], s_argb, colored);
  }
}

void compositor_ring_restore(FrameBuffer *fb, uint16_t y0, uint16_t y1) {
  if (s_ring == nullptr) {
    return;
  }
  const uint8_t *saved = s_ring->saved;
  for (uint16_t y = y0; y <= y1; y++) {
    const RingRow *row = prv_find_row(y);
    uint8_t *line = (uint8_t *)framebuffer_get_line(fb, y);
    const size_t covered = row->end - row->first;

    memcpy(&line[row->first], saved, covered);
    memcpy(&line[PBL_DISPLAY_WIDTH - row->end], saved + covered, covered);
    saved += 2 * covered;
  }
}
