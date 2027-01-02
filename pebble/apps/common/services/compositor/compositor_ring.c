/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <string.h>

#include <pbl/drivers/display.h>
#include <pbl/kernel/malloc.h>
#include <pbl/util/math.h>
#include <pbl/util/trig.h>

#include <pebble/applib/graphics/framebuffer.h>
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
  uint8_t first;                           //!< First visible pixel, black up to the rounded corner
  uint8_t start;                           //!< First colored pixel
  uint8_t gap;                             //!< First black pixel
  uint8_t end;                             //!< First pixel of the content
  uint8_t shade[COMPOSITOR_RING_SHADE_PX]; //!< First pixel after each step of the shading
} RingRow;

typedef struct {
  RingRow rows[HALF_HEIGHT];
  uint8_t saved[]; //!< What the ring covers, for the rows of the flush in a row
} Ring;

static_assert(HALF_WIDTH <= UINT8_MAX);

//! Dashes in a quarter of the ring, each as long as the space after it
#define DASHES_PER_QUARTER 8
//! Length of a quarter of the ring, as an angle on a round display and in pixels on the others
#if PBL_ROUND
#define QUARTER_LENGTH (TRIG_MAX_ANGLE / 4)
#else
#define QUARTER_LENGTH (HALF_WIDTH + HALF_HEIGHT)
#endif

//! Pixels out of 16 in each step from the ring towards the center. The glow is always over black.
static const uint8_t s_shade_levels[COMPOSITOR_RING_SHADE_PX] = {16, 16, 14, 11, 8, 5, 2};
static const uint8_t s_glow_levels[COMPOSITOR_RING_SHADE_PX] = {14, 10, 6, 2};
//! Order in which the pixels of a 4x4 square are set
static const uint8_t s_dither[4][4] = {
  {0, 8, 2, 10},
  {12, 4, 14, 6},
  {3, 11, 1, 9},
  {15, 7, 13, 5},
};

//! Only allocated while there is a ring
static Ring *s_ring;
static CompositorRing s_look;
static CompositorRing s_next_look;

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
  uint8_t previous = row.end;
  for (uint16_t i = 0; i < COMPOSITOR_RING_SHADE_PX; i++) {
    const uint16_t inset = COMPOSITOR_RING_COLOR_PX + COMPOSITOR_RING_GAP_PX + 1 + i;
    row.shade[i] = PBL_MAX(prv_edge(y, inset), previous);
    previous = row.shade[i];
  }
  return row;
}

static Ring *prv_create(void) {
  size_t covered = 0;
  for (uint16_t y = 0; y < HALF_HEIGHT; y++) {
    const RingRow row = prv_get_row(y);
    covered += 4U * (row.shade[COMPOSITOR_RING_SHADE_PX - 1] - row.first);
  }
  Ring *ring = pbl_malloc(sizeof(*ring) + covered);
  for (uint16_t y = 0; ring != nullptr && y < HALF_HEIGHT; y++) {
    ring->rows[y] = prv_get_row(y);
  }
  return ring;
}

void compositor_ring_set(CompositorRing ring) {
  s_next_look = ring;
}

bool compositor_ring_is_pending(void) {
  return s_next_look.argb != s_look.argb || s_next_look.dash_argb != s_look.dash_argb ||
         s_next_look.glows != s_look.glows;
}

bool compositor_ring_take(void) {
  if (!compositor_ring_is_pending()) {
    return false;
  }
  s_look = s_next_look;
  if (s_look.argb == 0) {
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

//! Number of pixels to keep at each end of a row
static size_t prv_get_covered(const RingRow *row) {
  return (s_look.glows ? row->shade[COMPOSITOR_RING_SHADE_PX - 1] : row->end) - row->first;
}

//! Whether a pixel of the top left quarter is in a dash. One is centered on the middle of each
//! side.
static bool prv_is_dash(uint16_t x, uint16_t y) {
#if PBL_ROUND
  const uint32_t pos = atan2_lookup(2 * (HALF_HEIGHT - y) - 1, 2 * (HALF_WIDTH - x) - 1);
#else
  const uint32_t pos = (x <= y) ? HALF_HEIGHT - 1 - y : HALF_HEIGHT + x;
#endif
  // In quarters of a dash and its space
  return (4 * DASHES_PER_QUARTER * pos / QUARTER_LENGTH + 1) % 4 < 2;
}

static void prv_dash_row(uint8_t *line, const RingRow *row, uint16_t y) {
  const uint16_t quarter_y = PBL_MIN(y, PBL_DISPLAY_HEIGHT - 1 - y);
  for (uint16_t x = row->start; x < row->gap; x++) {
    if (prv_is_dash(x, quarter_y)) {
      line[x] = s_look.dash_argb;
      line[PBL_DISPLAY_WIDTH - 1 - x] = s_look.dash_argb;
    }
  }
}

static void prv_glow_row(uint8_t *line, const RingRow *row, uint16_t y) {
  const uint8_t *dither = s_dither[PBL_MIN(y, PBL_DISPLAY_HEIGHT - 1 - y) % 4];
  uint16_t x = row->end;
  for (uint16_t i = 0; i < COMPOSITOR_RING_SHADE_PX; i++) {
    for (; x < row->shade[i]; x++) {
      const uint8_t level = dither[x % 4];
      if (level < s_shade_levels[i]) {
        const uint8_t argb = (level < s_glow_levels[i]) ? s_look.argb : GColorBlackARGB8;
        line[x] = argb;
        line[PBL_DISPLAY_WIDTH - 1 - x] = argb;
      }
    }
  }
}

void compositor_ring_apply(FrameBuffer *fb, uint16_t y0, uint16_t y1) {
  if (s_ring == nullptr) {
    return;
  }
  uint8_t *saved = s_ring->saved;
  for (uint16_t y = y0; y <= y1; y++) {
    const RingRow *row = prv_find_row(y);
    uint8_t *line = (uint8_t *)framebuffer_get_line(fb, y);
    const size_t covered = prv_get_covered(row);
    uint8_t *left = &line[row->first];
    uint8_t *right = &line[PBL_DISPLAY_WIDTH - row->first - covered];

    memcpy(saved, left, covered);
    memcpy(saved + covered, right, covered);
    saved += 2 * covered;

    const size_t width = row->end - row->first;
    memset(left, GColorBlackARGB8, width);
    memset(&line[PBL_DISPLAY_WIDTH - row->end], GColorBlackARGB8, width);
    const size_t colored = row->gap - row->start;
    memset(&line[row->start], s_look.argb, colored);
    memset(&line[PBL_DISPLAY_WIDTH - row->gap], s_look.argb, colored);
    if (s_look.dash_argb != 0) {
      prv_dash_row(line, row, y);
    }
    if (s_look.glows) {
      prv_glow_row(line, row, y);
    }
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
    const size_t covered = prv_get_covered(row);

    memcpy(&line[row->first], saved, covered);
    memcpy(&line[PBL_DISPLAY_WIDTH - row->first - covered], saved + covered, covered);
    saved += 2 * covered;
  }
}
