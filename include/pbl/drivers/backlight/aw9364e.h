/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <pbl/drivers/backlight/driver.h>
#include <pbl/drivers/gpio.h>
#include <pbl/kernel/timer.h>

/**
 * @defgroup drivers_backlight_aw9364e AW9364E
 * @ingroup drivers_backlight
 * @brief Awinic AW9364E LED driver @ref drivers_backlight driver.
 *
 * Brightness is set by pulse counting on a single enable line, in 16 steps. Dithering adds two
 * levels between each step and the next.
 *
 * @{
 */

/** @brief Part of the dithering cycle that is running. */
enum pbl_backlight_aw9364e_phase {
  /** Not dithering. */
  PBL_BACKLIGHT_AW9364E_STEADY,
  /** On the brighter step. */
  PBL_BACKLIGHT_AW9364E_HIGH,
  /** On the dimmer step, for levels above the dimmest one. */
  PBL_BACKLIGHT_AW9364E_LOW,
  /** Shut down for the rest of the cycle, for levels below the dimmest step. */
  PBL_BACKLIGHT_AW9364E_RESTART,
};

/** @brief AW9364E driver state, owned by the driver. */
struct pbl_backlight_aw9364e_state {
  /** Pulse count latched by the chip, 0 if shut down. */
  uint8_t pulse_count;
  /** Level shown, in 18ths of a step. */
  uint16_t level;
  /** Phase of the cycle, changed by the timer. */
  enum pbl_backlight_aw9364e_phase phase;
  /** Round the time on the brighter step up in this cycle, changed at each one. */
  bool round_up;
  /** Uptime at the start of the shutdown of the cycle. */
  uint64_t off_since_us;
  /** Ends the phase. */
  struct pbl_timer timer;
  /** Backlight, for the timer. */
  const struct pbl_backlight_aw9364e *dev;
};

/** @brief AW9364E LED driver. */
struct pbl_backlight_aw9364e {
  /** Backlight. */
  struct pbl_backlight backlight;
  /** Driver state. */
  struct pbl_backlight_aw9364e_state *state;
  /** Enable line, also used for the dimming pulses. */
  struct pbl_gpio enable;
};

/** @cond INTERNAL_HIDDEN */
extern const struct pbl_backlight_ops pbl_backlight_aw9364e_ops;
/** @endcond */

/**
 * @brief Define an AW9364E.
 *
 * @param sym Symbol of the instance; the backlight is @c sym.backlight.
 * @param _enable Enable line (struct pbl_gpio).
 */
#define PBL_BACKLIGHT_AW9364E_DEFINE(sym, _enable)                                            \
  PBL_BACKLIGHT_STATE_DEFINE(sym);                                                            \
  static struct pbl_backlight_aw9364e_state sym##_aw9364e_state;                              \
  PBL_DEVICE_INSTANCE(sym, struct pbl_backlight_aw9364e, struct pbl_backlight, backlight) = { \
    .backlight = PBL_BACKLIGHT_INIT(sym, "aw9364e", nullptr, &pbl_backlight_aw9364e_ops),     \
    .state = &sym##_aw9364e_state,                                                            \
    .enable = _enable,                                                                        \
  }

/** @} */
