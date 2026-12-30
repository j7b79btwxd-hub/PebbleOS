/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <pebble/ui/kino/reel.h>

//! A popup with a slider for the brightness, moved with a finger or with Up and Down. The display
//! shows the brightness while it moves. Its steps are the levels that the backlight has. In Auto,
//! the handle is the maximum that Auto uses, and the thick line ends at the brightness that it
//! chose.

typedef struct BrightnessSliderConfig {
  //! The popup closed and the user changed something
  //! @param intensity In percent, or 0 for off. The maximum in Auto, already saved by the popup.
  void (*save)(uint8_t intensity, bool is_auto);
  bool has_auto; //!< Select turns Auto on and off, instead of closing the popup
  bool has_off;  //!< The slider goes down to off
  //! Optional. Ask for the brightness to use in the ambient light, which is shown live. Select or a
  //! tap on "Add" measures it once more and submits, Back cancels. No other callback is used.
  void (*submit)(uint32_t lux, uint8_t intensity);
  //! With submit. @return Where the slider starts for an ambient light
  uint8_t (*suggest)(uint32_t lux);
} BrightnessSliderConfig;

//! @param title Copied
//! @param icon Taken by the popup. May be NULL.
//! @param intensity In percent, or 0 for off
//! @param config Must stay valid while the popup is open, e.g. static
void brightness_slider_push(const char *title, KinoReel *icon, uint8_t intensity, bool is_auto,
                            const BrightnessSliderConfig *config);

//! @return Where the slider is for an intensity, as a percentage to show to the user
uint8_t brightness_slider_get_percent(uint8_t intensity);
