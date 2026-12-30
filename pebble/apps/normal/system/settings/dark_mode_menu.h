/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stddef.h>

#include <pebble/applib/graphics/gtypes.h>
#include <pebble/apps/system/settings/menu.h>
#include <pebble/ui/time_range_selection_window.h>

//! The dark mode schedule of the Themes settings page. Each mode turns dark mode on or off itself.
typedef struct DarkModeMenu {
  //! Settings page that is reloaded when the dark mode prefs change
  SettingsMenuItem menu_item;
  //! Highlight color of the schedule window, read each time it is pushed
  GColor (*get_highlight_color)(void);
  TimeRangeSelectionWindowData schedule_window;
} DarkModeMenu;

void dark_mode_menu_init(DarkModeMenu *menu, SettingsMenuItem menu_item,
                         GColor (*get_highlight_color)(void));

void dark_mode_menu_deinit(DarkModeMenu *menu);

//! Pushes the schedule time range window. \a menu must outlive it.
void dark_mode_menu_schedule_push(DarkModeMenu *menu);

//! Formats the current schedule as "<from> - <to>".
void dark_mode_menu_format_schedule(char *buf, size_t buf_size);
