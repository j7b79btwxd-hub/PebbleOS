/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <stdlib.h>
#include <string.h>

#include <pbl/drivers/display/driver.h>
#include <pbl/util/math.h>
#include <pbl/util/size.h>

#include <pbl_test.h>
#include <pebble/applib/graphics/framebuffer.h>
#include <pebble/graphics/draw/gcolor_definitions.h>
#include <pebble/services/compositor/compositor_ring.h>

#define CONTENT 0x5aU
#define RING    GColorRedARGB8
#define DASH    GColorDarkGrayARGB8
#define GAP     GColorBlackARGB8

#define LAST_X (PBL_DISPLAY_WIDTH - 1)
#define LAST_Y (PBL_DISPLAY_HEIGHT - 1)

static const struct pbl_display s_display;
const struct pbl_display *const DISPLAY = &s_display;

#if PBL_ROUND
static uint8_t s_mask[PBL_DISPLAY_HEIGHT / 2];
#endif

// Pixels hidden by the edge of a round display, 0 on the others
static uint16_t prv_hidden(uint16_t y) {
#if PBL_ROUND
  return s_mask[PBL_MIN(y, LAST_Y - y)];
#else
  return 0;
#endif
}

uint16_t pbl_display_round_inset(const struct pbl_display *disp, uint16_t y) {
  return prv_hidden(y);
}

static FrameBuffer s_fb;

uint8_t *framebuffer_get_line(FrameBuffer *f, uint16_t y) {
  return &f->buffer[y * FRAMEBUFFER_BYTES_PER_ROW];
}

static uint8_t prv_pixel(uint16_t x, uint16_t y) {
  return framebuffer_get_line(&s_fb, y)[x];
}

static void prv_assert_untouched(void) {
  for (uint16_t y = 0; y < PBL_DISPLAY_HEIGHT; y++) {
    for (uint16_t x = 0; x < PBL_DISPLAY_WIDTH; x++) {
      pbl_test_assert_eq(prv_pixel(x, y), CONTENT);
    }
  }
}

PBL_TEST_SETUP(compositor_ring) {
#if PBL_ROUND
  pbl_display_round_mask_circle(s_mask, PBL_DISPLAY_WIDTH, PBL_DISPLAY_HEIGHT);
#endif
  memset(s_fb.buffer, CONTENT, sizeof(s_fb.buffer));
  compositor_ring_set((CompositorRing){});
  compositor_ring_take();
}

PBL_TEST_TEARDOWN(compositor_ring) {
  compositor_ring_set((CompositorRing){});
  compositor_ring_take();
}

PBL_TEST(compositor_ring, changes_once) {
  pbl_test_assert(!compositor_ring_is_pending());
  compositor_ring_set((CompositorRing){.argb = RING});
  pbl_test_assert(compositor_ring_is_pending());
  pbl_test_assert(compositor_ring_take());
  pbl_test_assert(!compositor_ring_is_pending());
  pbl_test_assert(!compositor_ring_take());

  // Back to the same one before a flush
  compositor_ring_set((CompositorRing){});
  compositor_ring_set((CompositorRing){.argb = RING});
  pbl_test_assert(!compositor_ring_take());
}

PBL_TEST(compositor_ring, none_draws_nothing) {
  compositor_ring_apply(&s_fb, 0, LAST_Y);
  prv_assert_untouched();
  compositor_ring_restore(&s_fb, 0, LAST_Y);
  prv_assert_untouched();
}

PBL_TEST(compositor_ring, two_colored_pixels_and_a_black_one) {
  compositor_ring_set((CompositorRing){.argb = RING});
  compositor_ring_take();
  compositor_ring_apply(&s_fb, 0, LAST_Y);

  const uint16_t mid_x = PBL_DISPLAY_WIDTH / 2;
  const uint16_t mid_y = PBL_DISPLAY_HEIGHT / 2;
  static const uint8_t s_expected[] = {RING, RING, GAP, CONTENT};
  for (uint16_t i = 0; i < PBL_ARRAY_SIZE(s_expected); i++) {
    pbl_test_assert_eq(prv_pixel(i, mid_y), s_expected[i]);
    pbl_test_assert_eq(prv_pixel(LAST_X - i, mid_y), s_expected[i]);
    pbl_test_assert_eq(prv_pixel(mid_x, i), s_expected[i]);
    pbl_test_assert_eq(prv_pixel(mid_x, LAST_Y - i), s_expected[i]);
  }

  compositor_ring_restore(&s_fb, 0, LAST_Y);
  prv_assert_untouched();
}

PBL_TEST(compositor_ring, follows_the_edge_without_holes) {
  compositor_ring_set((CompositorRing){.argb = RING});
  compositor_ring_take();
  compositor_ring_apply(&s_fb, 0, LAST_Y);

  for (uint16_t y = 0; y < PBL_DISPLAY_HEIGHT; y++) {
    const uint16_t first = prv_hidden(y);
    if (first > 0) {
      pbl_test_assert_eq(prv_pixel(first - 1, y), CONTENT);
    }
    pbl_test_assert(prv_pixel(first, y) != CONTENT);
    for (uint16_t x = first; x < PBL_DISPLAY_WIDTH / 2; x++) {
      const uint8_t pixel = prv_pixel(x, y);
      pbl_test_assert_eq(prv_pixel(LAST_X - x, y), pixel);
      pbl_test_assert_eq(prv_pixel(x, LAST_Y - y), pixel);
      // The color never touches the content
      if (pixel == CONTENT) {
        pbl_test_assert(prv_pixel(x - 1, y) != RING);
        pbl_test_assert(y > 0 && prv_pixel(x, y - 1) != RING);
      }
    }
  }
}

PBL_TEST(compositor_ring, outer_corners_are_round) {
  compositor_ring_set((CompositorRing){.argb = RING});
  compositor_ring_take();
  compositor_ring_apply(&s_fb, 0, LAST_Y);
  // A round display has no corners to cut
  const uint8_t corner = PBL_IF_ROUND_ELSE(RING, GAP);
  const uint16_t x = prv_hidden(0);
  pbl_test_assert_eq(prv_pixel(x, 0), corner);
  pbl_test_assert_eq(prv_pixel(LAST_X - x, 0), corner);
  pbl_test_assert_eq(prv_pixel(x, LAST_Y), corner);
  pbl_test_assert_eq(prv_pixel(LAST_X - x, LAST_Y), corner);
}

PBL_TEST(compositor_ring, glow_over_black_fades_towards_the_center) {
  compositor_ring_set((CompositorRing){.argb = RING});
  compositor_ring_take();
  compositor_ring_set((CompositorRing){.argb = RING, .glows = true});
  pbl_test_assert(compositor_ring_take());
  compositor_ring_apply(&s_fb, 0, LAST_Y);

  // Columns next to the middle of the left edge, which is straight there on both shapes
  const uint16_t top = PBL_DISPLAY_HEIGHT / 2 - 4;
  int previous_glow = 8;
  int previous_content = 0;
  for (uint16_t x = 3; x < 10; x++) {
    int glow = 0;
    int content = 0;
    for (uint16_t y = top; y < top + 8; y++) {
      glow += (prv_pixel(x, y) == RING);
      content += (prv_pixel(x, y) == CONTENT);
      pbl_test_assert_eq(prv_pixel(LAST_X - x, y), prv_pixel(x, y));
    }
    pbl_test_assert(glow <= previous_glow);
    pbl_test_assert(content >= previous_content);
    // The first two hide the content, and the glow ends after four
    pbl_test_assert(x >= 5 || content == 0);
    pbl_test_assert(x < 7 || glow == 0);
    previous_glow = glow;
    previous_content = content;
  }
  pbl_test_assert(previous_content >= 6);
  pbl_test_assert_eq(prv_pixel(10, top), CONTENT);

  compositor_ring_restore(&s_fb, 0, LAST_Y);
  prv_assert_untouched();
}

PBL_TEST(compositor_ring, dashes_over_the_line) {
  compositor_ring_set((CompositorRing){.argb = RING});
  compositor_ring_take();
  compositor_ring_set((CompositorRing){.argb = RING, .dash_argb = DASH});
  pbl_test_assert(compositor_ring_take());
  compositor_ring_apply(&s_fb, 0, LAST_Y);

  int dash = 0;
  int line = 0;
  for (uint16_t y = 0; y < PBL_DISPLAY_HEIGHT; y++) {
    for (uint16_t x = prv_hidden(y); x < PBL_DISPLAY_WIDTH / 2; x++) {
      const uint8_t pixel = prv_pixel(x, y);
      pbl_test_assert_eq(prv_pixel(LAST_X - x, y), pixel);
      pbl_test_assert_eq(prv_pixel(x, LAST_Y - y), pixel);
      dash += (pixel == DASH);
      line += (pixel == RING);
    }
  }
  // About as much of each
  pbl_test_assert(abs(dash - line) < (dash + line) / 10);
  pbl_test_assert_eq(prv_pixel(PBL_DISPLAY_WIDTH / 2, 0), DASH);
  pbl_test_assert_eq(prv_pixel(0, PBL_DISPLAY_HEIGHT / 2), DASH);

  compositor_ring_restore(&s_fb, 0, LAST_Y);
  prv_assert_untouched();
}

PBL_TEST(compositor_ring, draws_only_the_rows_of_the_flush) {
  compositor_ring_set((CompositorRing){.argb = RING});
  compositor_ring_take();
  compositor_ring_apply(&s_fb, 100, 110);
  pbl_test_assert_eq(prv_pixel(prv_hidden(99), 99), CONTENT);
  pbl_test_assert_eq(prv_pixel(prv_hidden(100), 100), RING);
  pbl_test_assert_eq(prv_pixel(prv_hidden(110), 110), RING);
  pbl_test_assert_eq(prv_pixel(prv_hidden(111), 111), CONTENT);
  compositor_ring_restore(&s_fb, 100, 110);
  prv_assert_untouched();
}
