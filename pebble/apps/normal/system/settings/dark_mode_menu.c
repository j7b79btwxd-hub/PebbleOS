/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "dark_mode_menu.h"

#include <pbl/i18n/i18n.h>
#include <pbl/util/size.h>

#include <pebble/apps/system/dark_mode_hours.h>
#include <pebble/apps/system/settings/option_menu.h>
#include <pebble/services/device_mode.h>
#include <pebble/ui/ui.h>

static const char *const s_dark_mode_labels[] = {
  [DarkModeOff] = pbl_i18n_noop("Off"),
  [DarkModeOn] = pbl_i18n_noop("On"),
  [DarkModeScheduled] = pbl_i18n_noop("Schedule"),
};

static void prv_refresh_parent(DarkModeMenu *menu) {
  settings_menu_reload_data(menu->menu_item);
  settings_menu_mark_dirty(menu->menu_item);
}

static void prv_menu_select(OptionMenu *option_menu, int selection, void *context) {
  DarkModeMenu *menu = settings_option_menu_get_context(context);
  const DarkMode mode = (DarkMode)selection;
  device_mode_set_dark_mode(device_mode_get(), mode);
  if (mode == DarkModeScheduled) {
    app_window_stack_remove(&option_menu->window, false /* animated */);
    dark_mode_hours_push(device_mode_get());
  } else {
    app_window_stack_remove(&option_menu->window, true /* animated */);
  }
  prv_refresh_parent(menu);
}

void dark_mode_menu_init(DarkModeMenu *menu, SettingsMenuItem menu_item) {
  *menu = (DarkModeMenu){.menu_item = menu_item};
}

void dark_mode_menu_push(DarkModeMenu *menu) {
  const int index = (int)device_mode_get_dark_mode(device_mode_get());
  const OptionMenuCallbacks callbacks = {
    .select = prv_menu_select,
  };
  const char *title = PBL_IF_RECT_ELSE(pbl_i18n_noop("DARK MODE"), pbl_i18n_noop("Dark Mode"));
  settings_option_menu_push(title, OptionMenuContentType_SingleLine, index, &callbacks,
                            PBL_ARRAY_SIZE(s_dark_mode_labels), true /* icons_enabled */,
                            (const char **)s_dark_mode_labels, menu);
}

bool dark_mode_menu_has_schedule(void) {
  return device_mode_get_dark_mode(device_mode_get()) == DarkModeScheduled;
}

const char *dark_mode_menu_get_mode_label(void) {
  return s_dark_mode_labels[device_mode_get_dark_mode(device_mode_get())];
}
