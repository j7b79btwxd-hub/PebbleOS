/* SPDX-FileCopyrightText: 2025 Elad Dvash */
/* SPDX-License-Identifier: Apache-2.0 */

#include "themes.h"

#include "dark_mode_menu.h"
#include "window.h"

#include <pbl/i18n/i18n.h>
#include <pbl/logging/logging.h>

#include <pebble/applib/app_malloc.h>
#include <pebble/applib/graphics/gtypes.h>
#include <pebble/apps/system/settings/menu.h>
#include <pebble/apps/system/settings/option_menu.h>
#include <pebble/graphics/ui/menu_layer.h>
#include <pebble/shell/accent_colors.h>
#include <pebble/shell/prefs.h>
#include <pebble/ui/dialogs/expandable_dialog.h>

#define DEFAULT_THEME_HIGHLIGHT_COLOR GColorVividCerulean

typedef struct SettingsThemesData {
  SettingsCallbacks callbacks;
  DarkModeMenu dark_mode_menu;
} SettingsThemesData;

static const char *s_color_names[ACCENT_COLOR_COUNT];

static const char **prv_get_color_names(void) {
  for (uint16_t i = 0; i < ACCENT_COLOR_COUNT; i++) {
    s_color_names[i] = accent_color_get_name(i);
  }
  return s_color_names;
}

static int prv_color_to_index(GColor color, GColor default_color) {
  return (color.argb == default_color.argb) ? 0 : accent_color_find(color);
}

/////////////////////////////
// Unified Accent Color Settings
/////////////////////////////

static void prv_color_menu_select(OptionMenu *option_menu, int selection, void *context) {
  GColor color;
  if (selection == 0) {
    /* Default option selected -> restore default color. */
    color = DEFAULT_THEME_HIGHLIGHT_COLOR;
  } else {
    color = accent_color_get(selection);
  }

  /* Set the theme highlight color */
  shell_prefs_set_theme_highlight_color(color);
  settings_menu_reload_data(SettingsMenuItemThemes);
  settings_menu_mark_dirty(SettingsMenuItemThemes);

  app_window_stack_remove(&option_menu->window, true /* animated */);
}

static void prv_option_menu_selection_will_change(OptionMenu *option_menu, uint16_t new_row,
                                                  uint16_t old_row, void *context) {
  if (new_row == old_row) {
    return;
  }
  GColor color = accent_color_get(new_row);
  if (color.argb != GColorClear.argb) {
    option_menu_set_highlight_colors(option_menu, color, gcolor_legible_over(color));
  } else {
    option_menu_set_highlight_colors(option_menu, DEFAULT_THEME_HIGHLIGHT_COLOR,
                                     gcolor_legible_over(DEFAULT_THEME_HIGHLIGHT_COLOR));
  }
}

static OptionMenu *prv_push_color_menu(void) {
  const char *title = pbl_i18n_noop("Accent Color");
  int selected =
      prv_color_to_index(shell_prefs_get_theme_highlight_color(), DEFAULT_THEME_HIGHLIGHT_COLOR);
  const char **color_names = prv_get_color_names();
  const OptionMenuCallbacks callbacks = {
    .select = prv_color_menu_select,
    .selection_will_change = prv_option_menu_selection_will_change,
  };
  if (selected < 0) {
    // Invalid color stored - fall back to default instead of crashing
    // This can happen if an invalid color was synced from the phone
    PBL_LOG_WRN("Invalid menu color, using default");
    selected = 0;
  }
  OptionMenu *const option_menu =
      settings_option_menu_push(title, OptionMenuContentType_SingleLine, selected, &callbacks,
                                ACCENT_COLOR_COUNT, true /* icons_enabled */, color_names, nullptr);

  if (option_menu) {
    if (selected == 0) {
      option_menu_set_highlight_colors(option_menu, DEFAULT_THEME_HIGHLIGHT_COLOR,
                                       gcolor_legible_over(DEFAULT_THEME_HIGHLIGHT_COLOR));
    } else {
      option_menu_set_highlight_colors(option_menu, accent_color_get(selected),
                                       gcolor_legible_over(accent_color_get(selected)));
    }
  }

  return option_menu;
}

//! The last row
static uint16_t prv_separator_row(void) {
  // Accent colors need a color display
  const uint16_t num_accent_rows = PBL_IF_COLOR_ELSE(1, 0);
  return ((shell_prefs_get_dark_mode() == DarkModeScheduled) ? 2 : 1) + num_accent_rows;
}

static void prv_select_click_cb(SettingsCallbacks *context, uint16_t row) {
  SettingsThemesData *data = (SettingsThemesData *)context;
  const bool has_schedule = (shell_prefs_get_dark_mode() == DarkModeScheduled);
  if (row == 0) {
    dark_mode_menu_push(&data->dark_mode_menu);
  } else if (has_schedule && row == 1) {
    dark_mode_menu_schedule_push(&data->dark_mode_menu);
  } else if (row == prv_separator_row()) {
    shell_prefs_set_rounded_separator(!shell_prefs_get_rounded_separator());
    settings_menu_mark_dirty(SettingsMenuItemThemes);
  } else {
    prv_push_color_menu();
  }
}

static void prv_draw_row_cb(SettingsCallbacks *context, GContext *ctx, const Layer *cell_layer,
                            uint16_t row, bool selected) {
  const char *title = nullptr;
  const char *subtitle = nullptr;
  char time_buf[32];
  const bool has_schedule = (shell_prefs_get_dark_mode() == DarkModeScheduled);
  if (row == 0) {
    title = pbl_i18n_noop("Dark Mode");
    subtitle = dark_mode_menu_get_mode_label();
  } else if (has_schedule && row == 1) {
    title = pbl_i18n_noop("Schedule Time");
    dark_mode_menu_format_schedule(time_buf, sizeof(time_buf));
    subtitle = time_buf;
  } else if (row == prv_separator_row()) {
    title = pbl_i18n_noop("Menu Separator");
    subtitle =
        shell_prefs_get_rounded_separator() ? pbl_i18n_noop("Rounded") : pbl_i18n_noop("Straight");
  } else {
    int idx =
        prv_color_to_index(shell_prefs_get_theme_highlight_color(), DEFAULT_THEME_HIGHLIGHT_COLOR);
    title = pbl_i18n_noop("Accent Color");
    subtitle = accent_color_get_name(idx < 0 ? 0 : idx);
  }
  menu_cell_basic_draw(ctx, cell_layer, pbl_i18n_get(title, context),
                       pbl_i18n_get(subtitle, context), nullptr);
}

static uint16_t prv_num_rows_cb(SettingsCallbacks *context) {
  return prv_separator_row() + 1;
}

static void prv_deinit_cb(SettingsCallbacks *context) {
  SettingsThemesData *data = (SettingsThemesData *)context;
  dark_mode_menu_deinit(&data->dark_mode_menu);
  pbl_i18n_free_all(context);
  app_free(context);
}

static Window *prv_create_color_menu(void) {
  SettingsThemesData *data = app_malloc_check(sizeof(*data));
  *data = (SettingsThemesData){
    .callbacks = {
      .deinit = prv_deinit_cb,
      .draw_row = prv_draw_row_cb,
      .select_click = prv_select_click_cb,
      .num_rows = prv_num_rows_cb,
    },
  };
  dark_mode_menu_init(&data->dark_mode_menu, SettingsMenuItemThemes,
                      shell_prefs_get_theme_highlight_color);
  return settings_window_create(SettingsMenuItemThemes, &data->callbacks);
}

static Window *prv_init(void) {
  return prv_create_color_menu();
}

const SettingsModuleMetadata *settings_themes_get_info(void) {
  static const SettingsModuleMetadata s_module_info = {
    /// Title of the Themes Settings submenu in Settings
    .name = pbl_i18n_noop("Themes"),
    .init = prv_init,
  };

  return &s_module_info;
}
