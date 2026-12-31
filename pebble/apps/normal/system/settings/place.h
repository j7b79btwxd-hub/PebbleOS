/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stdint.h>

//! Where Settings is, to open it there again from the recent apps
typedef union SettingsPlace {
  struct {
    uint8_t menu_row;
    uint8_t in_page;  //!< Whether the page of that row is open
    uint8_t page_row; //!< Selected row of the page
  };
  uint32_t raw;
} SettingsPlace;

//! The main menu is shown, with this row selected.
void settings_place_set_menu(uint16_t row);

//! The page of this row of the main menu is open, at its first row.
void settings_place_set_page(uint16_t menu_row);

void settings_place_set_page_row(uint16_t row);

//! @return The place to open Settings at
SettingsPlace settings_place_get_launch(void);
