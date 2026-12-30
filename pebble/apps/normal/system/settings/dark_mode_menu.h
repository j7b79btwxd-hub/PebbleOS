/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stdbool.h>

#include <pebble/apps/system/settings/menu.h>

//! Dark mode option menu of the Themes settings page.
typedef struct DarkModeMenu {
  //! Settings page that is reloaded when the dark mode prefs change
  SettingsMenuItem menu_item;
} DarkModeMenu;

void dark_mode_menu_init(DarkModeMenu *menu, SettingsMenuItem menu_item);

//! Pushes the Off/On/Schedule option menu. \a menu must outlive it.
void dark_mode_menu_push(DarkModeMenu *menu);

//! @return True if the dark mode of the current mode follows the schedule
bool dark_mode_menu_has_schedule(void);

//! @return The i18n key for the label of the current dark mode.
const char *dark_mode_menu_get_mode_label(void);
