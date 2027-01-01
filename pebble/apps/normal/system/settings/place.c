/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "place.h"

#include <pbl/util/math.h>

#include <pebble/apps/system/settings/menu.h>
#include <pebble/process_management/recent_apps.h>

static SettingsPlace s_place;

void settings_place_set_menu(uint16_t row) {
  s_place = (SettingsPlace){.menu_row = (uint8_t)row};
  recent_apps_set_place(s_place.raw);
}

void settings_place_set_page(uint16_t menu_row) {
  s_place = (SettingsPlace){.menu_row = (uint8_t)menu_row, .in_page = true};
  recent_apps_set_place(s_place.raw);
}

void settings_place_set_page_row(uint16_t row) {
  s_place.page_row = (uint8_t)PBL_MIN(row, UINT8_MAX);
  recent_apps_set_place(s_place.raw);
}

SettingsPlace settings_place_get_launch(void) {
  const SettingsPlace place = {.raw = recent_apps_get_launch_place()};
  return (place.menu_row < SettingsMenuItem_Count) ? place : (SettingsPlace){};
}
