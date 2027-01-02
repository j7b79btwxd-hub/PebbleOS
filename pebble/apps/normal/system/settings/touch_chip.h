/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <pebble/applib/graphics/gtypes.h>

#define TOUCH_CHIP_REGS     256
#define TOUCH_CHIP_LIVE     16 //!< First registers, read at every poll
#define TOUCH_CHIP_MAX_SEEN 8

typedef enum {
  TouchChipPageGestures,
  TouchChipPageData,
  TouchChipPageMap,
  TouchChipPageInfo,
  TouchChipPageCount,
} TouchChipPage;

typedef struct {
  int error; //!< Of the last read
  uint8_t regs[TOUCH_CHIP_REGS];
  uint8_t known[TOUCH_CHIP_REGS / 8];   //!< Bitmap of the registers read at least once
  uint8_t changed[TOUCH_CHIP_REGS / 8]; //!< Bitmap of the registers that changed since a clear
  bool has_change;
  uint8_t last_reg; //!< Last one that changed, outside of the live ones
  uint8_t last_old;
  uint16_t next_reg; //!< Of the scan
  uint8_t max_fingers;
  uint8_t num_seen;
  uint8_t seen[TOUCH_CHIP_MAX_SEEN]; //!< Gesture codes, the newest first
} TouchChip;

//! Forget what was seen
void touch_chip_clear(TouchChip *chip);

//! Read the controller. Returns true if there is something new to draw.
bool touch_chip_poll(TouchChip *chip);

//! @param i18n_owner Owner of the translated strings
void touch_chip_draw(const TouchChip *chip, TouchChipPage page, GContext *ctx, const GRect *bounds,
                     const void *i18n_owner);
