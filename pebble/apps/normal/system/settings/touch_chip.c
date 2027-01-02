/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "touch_chip.h"

#ifdef CONFIG_TOUCH

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <pbl/drivers/input/touch.h>
#include <pbl/i18n/i18n.h>
#include <pbl/util/math.h>
#include <pbl/util/size.h>

#include <pebble/applib/graphics/fonts.h>
#include <pebble/applib/graphics/graphics.h>
#include <pebble/applib/graphics/text.h>

//! Registers of the Hynitron CST816 family
#define REG_GESTURE     0x01
#define REG_FINGERS     0x02
#define REG_POINT_1     0x03
#define REG_POINT_2     0x09 //!< Where related controllers put it
#define REG_CHIP_ID     0xA7
#define REG_PROJECT     0xA8
#define REG_FIRMWARE    0xA9
#define REG_MOTION_MASK 0xEC
#define REG_IRQ_CTL     0xFA

//! Registers read at each poll, on top of the live ones
#define SCAN_CHUNK 64

#define MAP_COLUMNS 16
#define MAP_CELL    PBL_IF_RECT_ELSE(9, 10)

static bool prv_get_bit(const uint8_t *bitmap, uint8_t reg) {
  return bitmap[reg / 8] & (1 << (reg % 8));
}

static void prv_set_bit(uint8_t *bitmap, uint8_t reg) {
  bitmap[reg / 8] |= 1 << (reg % 8);
}

void touch_chip_clear(TouchChip *chip) {
  memset(chip->changed, 0, sizeof(chip->changed));
  chip->has_change = false;
  chip->max_fingers = 0;
  chip->num_seen = 0;
}

static bool prv_store(TouchChip *chip, uint8_t first, const uint8_t *values, size_t count) {
  bool is_new = false;
  for (size_t i = 0; i < count; i++) {
    const uint8_t reg = first + i;
    if (!prv_get_bit(chip->known, reg)) {
      prv_set_bit(chip->known, reg);
    } else if (chip->regs[reg] == values[i]) {
      continue;
    } else {
      prv_set_bit(chip->changed, reg);
      if (reg >= TOUCH_CHIP_LIVE) {
        chip->has_change = true;
        chip->last_reg = reg;
        chip->last_old = chip->regs[reg];
      }
    }
    chip->regs[reg] = values[i];
    is_new = true;
  }
  return is_new;
}

static uint8_t prv_num_fingers(const TouchChip *chip) {
  return chip->regs[REG_FINGERS] & 0x0F;
}

static void prv_add_gesture(TouchChip *chip, uint8_t code) {
  const size_t kept = PBL_MIN(chip->num_seen, TOUCH_CHIP_MAX_SEEN - 1);
  memmove(&chip->seen[1], &chip->seen[0], kept);
  chip->seen[0] = code;
  chip->num_seen = kept + 1;
}

bool touch_chip_poll(TouchChip *chip) {
  uint8_t values[SCAN_CHUNK];
  const int old_error = chip->error;

  chip->error = pbl_touch_read_regs(TOUCH, 0, values, TOUCH_CHIP_LIVE);
  if (chip->error != 0) {
    return chip->error != old_error;
  }

  const bool is_first = !prv_get_bit(chip->known, REG_GESTURE);
  const uint8_t old_gesture = chip->regs[REG_GESTURE];
  bool is_new = prv_store(chip, 0, values, TOUCH_CHIP_LIVE);
  const uint8_t gesture = chip->regs[REG_GESTURE];
  // At first it may be the tap that opened the screen
  if (!is_first && gesture != 0 && gesture != old_gesture) {
    prv_add_gesture(chip, gesture);
  }
  chip->max_fingers = PBL_MAX(chip->max_fingers, prv_num_fingers(chip));

  if (pbl_touch_read_regs(TOUCH, chip->next_reg, values, SCAN_CHUNK) == 0) {
    // The live ones are more recent already
    const size_t skip = (chip->next_reg == 0) ? TOUCH_CHIP_LIVE : 0;
    is_new |= prv_store(chip, chip->next_reg + skip, &values[skip], SCAN_CHUNK - skip);
    chip->next_reg = (chip->next_reg + SCAN_CHUNK) % TOUCH_CHIP_REGS;
  }

  return is_new || old_error != 0;
}

static const char *prv_get_gesture_name(uint8_t code) {
  switch (code) {
    case 0x01:
      return pbl_i18n_noop("Swipe Up");
    case 0x02:
      return pbl_i18n_noop("Swipe Down");
    case 0x03:
      return pbl_i18n_noop("Swipe Left");
    case 0x04:
      return pbl_i18n_noop("Swipe Right");
    case 0x05:
      return pbl_i18n_noop("Tap");
    case 0x0B:
      return pbl_i18n_noop("Double Tap");
    case 0x0C:
      return pbl_i18n_noop("Long Press");
    case 0xAA:
      return pbl_i18n_noop("Palm");
    default:
      /// A touch gesture that the watch does not know
      return pbl_i18n_noop("Unknown");
  }
}

static const char *prv_get_chip_name(uint8_t id) {
  switch (id) {
    case 0xB4:
      return "CST816S";
    case 0xB5:
      return "CST816T";
    case 0xB6:
      return "CST816D";
    case 0xB7:
      return "CST820";
    default:
      return "?";
  }
}

static void prv_draw_text(GContext *ctx, const GRect *box, const char *font_key, const char *text) {
  graphics_draw_text(ctx, text, fonts_get_system_font(font_key), *box,
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);
}

static void prv_draw_line(GContext *ctx, const GRect *bounds, int16_t y, const char *font_key,
                          const char *text) {
  prv_draw_text(ctx, &GRect(0, y, bounds->size.w, 32), font_key, text);
}

static GPoint prv_get_point(const TouchChip *chip, uint8_t reg) {
  return GPoint(((chip->regs[reg] & 0x0F) << 8) | chip->regs[reg + 1],
                ((chip->regs[reg + 2] & 0x0F) << 8) | chip->regs[reg + 3]);
}

static void prv_draw_gestures(const TouchChip *chip, GContext *ctx, const GRect *bounds,
                              const void *i18n_owner) {
  const int16_t top = bounds->size.h / 2 - 92;
  const uint8_t fingers = prv_num_fingers(chip);
  char text[48];

  graphics_context_set_stroke_color(ctx, GColorGreen);
  graphics_context_set_stroke_width(ctx, 3);
  for (uint8_t i = 0; i < PBL_MIN(fingers, 2); i++) {
    graphics_draw_circle(ctx, prv_get_point(chip, (i == 0) ? REG_POINT_1 : REG_POINT_2), 45);
  }

  snprintf(text, sizeof(text), pbl_i18n_get("Fingers: %u", i18n_owner), fingers);
  prv_draw_line(ctx, bounds, top, FONT_KEY_GOTHIC_28_BOLD, text);
  snprintf(text, sizeof(text), pbl_i18n_get("Most seen: %u", i18n_owner), chip->max_fingers);
  prv_draw_line(ctx, bounds, top + 30, FONT_KEY_GOTHIC_18, text);

  for (uint8_t i = 0; i < PBL_MIN(chip->num_seen, 3); i++) {
    const uint8_t code = chip->seen[i];
    snprintf(text, sizeof(text), "%s (%02X)", pbl_i18n_get(prv_get_gesture_name(code), i18n_owner),
             code);
    prv_draw_line(ctx, bounds, (i == 0) ? top + 56 : top + 68 + i * 20,
                  (i == 0) ? FONT_KEY_GOTHIC_24_BOLD : FONT_KEY_GOTHIC_18, text);
  }
  if (chip->num_seen == 0) {
    prv_draw_line(ctx, bounds, top + 56, FONT_KEY_GOTHIC_24_BOLD,
                  pbl_i18n_get("No gesture", i18n_owner));
  }
}

static void prv_draw_data(const TouchChip *chip, GContext *ctx, const GRect *bounds) {
  const GSize cell = GSize(38, 32);
  const int16_t left = (bounds->size.w - 4 * cell.w) / 2;
  const int16_t top = bounds->size.h / 2 - 84;
  char text[4];

  for (uint8_t reg = 0; reg < TOUCH_CHIP_LIVE; reg++) {
    const GRect box =
        GRect(left + (reg % 4) * cell.w, top + (reg / 4) * (cell.h + 4), cell.w, cell.h);
    graphics_context_set_text_color(ctx, GColorLightGray);
    snprintf(text, sizeof(text), "%02X", reg);
    prv_draw_text(ctx, &GRect(box.origin.x, box.origin.y - 4, cell.w, 14), FONT_KEY_GOTHIC_14,
                  text);
    graphics_context_set_text_color(ctx,
                                    prv_get_bit(chip->changed, reg) ? GColorGreen : GColorWhite);
    snprintf(text, sizeof(text), "%02X", chip->regs[reg]);
    prv_draw_text(ctx, &GRect(box.origin.x, box.origin.y + 6, cell.w, 26), FONT_KEY_GOTHIC_24_BOLD,
                  text);
  }
}

static void prv_draw_map(const TouchChip *chip, GContext *ctx, const GRect *bounds) {
  const int16_t left = (bounds->size.w - MAP_COLUMNS * MAP_CELL) / 2;
  const int16_t top = bounds->size.h / 2 - 100;

  for (unsigned int reg = 0; reg < TOUCH_CHIP_REGS; reg++) {
    GColor color = GColorDarkGray;
    if (!prv_get_bit(chip->known, reg)) {
      color = GColorBlack;
    } else if (prv_get_bit(chip->changed, reg)) {
      color = GColorGreen;
    } else if (chip->regs[reg] != 0) {
      color = GColorWhite;
    }
    graphics_context_set_fill_color(ctx, color);
    graphics_fill_rect(
        ctx, &GRect(left + (reg % MAP_COLUMNS) * MAP_CELL, top + (reg / MAP_COLUMNS) * MAP_CELL,
                    MAP_CELL - 1, MAP_CELL - 1));
  }

  if (chip->has_change) {
    char text[20];
    snprintf(text, sizeof(text), "%02X: %02X > %02X", chip->last_reg, chip->last_old,
             chip->regs[chip->last_reg]);
    prv_draw_line(ctx, bounds, top + MAP_COLUMNS * MAP_CELL - 2, FONT_KEY_GOTHIC_18_BOLD, text);
  }
}

static void prv_draw_info(const TouchChip *chip, GContext *ctx, const GRect *bounds,
                          const void *i18n_owner) {
  const int16_t top = bounds->size.h / 2 - 84;
  const uint8_t id = chip->regs[REG_CHIP_ID];
  char text[40];

  prv_draw_line(ctx, bounds, top, FONT_KEY_GOTHIC_28_BOLD, prv_get_chip_name(id));
  const struct {
    const char *label;
    uint8_t reg;
  } rows[] = {
    {pbl_i18n_noop("Chip"), REG_CHIP_ID},
    {pbl_i18n_noop("Firmware"), REG_FIRMWARE},
    /// Number of the project that the maker of the touch chip gave to this watch
    {pbl_i18n_noop("Project"), REG_PROJECT},
    /// Which gestures the touch chip looks for
    {pbl_i18n_noop("Gestures"), REG_MOTION_MASK},
    /// When the touch chip calls the watch
    {pbl_i18n_noop("Interrupts"), REG_IRQ_CTL},
  };
  for (size_t i = 0; i < PBL_ARRAY_SIZE(rows); i++) {
    snprintf(text, sizeof(text), "%s: %02X", pbl_i18n_get(rows[i].label, i18n_owner),
             chip->regs[rows[i].reg]);
    prv_draw_line(ctx, bounds, top + 34 + i * 21, FONT_KEY_GOTHIC_18_BOLD, text);
  }
}

static bool prv_is_complete(const TouchChip *chip) {
  for (size_t i = 0; i < sizeof(chip->known); i++) {
    if (chip->known[i] != 0xFF) {
      return false;
    }
  }
  return true;
}

void touch_chip_draw(const TouchChip *chip, TouchChipPage page, GContext *ctx, const GRect *bounds,
                     const void *i18n_owner) {
  graphics_context_set_fill_color(ctx, GColorBlack);
  graphics_fill_rect(ctx, bounds);
  graphics_context_set_text_color(ctx, GColorWhite);

  const char *message = nullptr;
  if (chip->error == -ENOTSUP) {
    message = pbl_i18n_noop("Not available");
  } else if (!prv_is_complete(chip)) {
    // It only answers for a while after a touch
    message = pbl_i18n_noop("Touch the screen");
  }
  if (message != nullptr) {
    prv_draw_line(ctx, bounds, bounds->size.h / 2 - 18, FONT_KEY_GOTHIC_24_BOLD,
                  pbl_i18n_get(message, i18n_owner));
    return;
  }

  switch (page) {
    case TouchChipPageGestures:
      prv_draw_gestures(chip, ctx, bounds, i18n_owner);
      break;
    case TouchChipPageData:
      prv_draw_data(chip, ctx, bounds);
      break;
    case TouchChipPageMap:
      prv_draw_map(chip, ctx, bounds);
      break;
    default:
      prv_draw_info(chip, ctx, bounds, i18n_owner);
      break;
  }
}

#endif // CONFIG_TOUCH
