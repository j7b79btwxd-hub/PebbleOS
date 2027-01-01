/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "mode_watchface_menu.h"

#include "../watchface_carousel.h"

#include <pebble/applib/app_malloc.h>
#include <pebble/process_management/app_install_manager.h>
#include <pebble/process_management/app_menu_data_source.h>
#include <pebble/shell/normal/watchface.h>
#include <pebble/shell/prefs.h>
#include <pebble/ui/app_window_stack.h>
#include <pebble/ui/option_menu_window.h>

typedef struct {
  AppMenuDataSource data_source;
  OptionMenu *option_menu;
  DeviceMode mode;
} WatchfaceMenuData;

//! Rows before the watchfaces. Normal has no other mode to follow.
static uint16_t prv_first_row(const WatchfaceMenuData *data) {
  return (data->mode == DeviceModeNormal) ? 0 : 1;
}

static bool prv_filter([[maybe_unused]] struct AppMenuDataSource *source, AppInstallEntry *entry) {
  return app_install_entry_is_watchface(entry) && !app_install_entry_is_hidden(entry);
}

static int prv_get_choice(WatchfaceMenuData *data) {
  const AppInstallId id = watchface_get_for_mode(data->mode);
  if (id == INSTALL_ID_INVALID) {
    return 0;
  }
  const uint16_t index =
      app_menu_data_source_get_index_of_app_with_install_id(&data->data_source, id);
  return (index == MENU_INDEX_NOT_FOUND) ? OPTION_MENU_CHOICE_NONE : index + prv_first_row(data);
}

static uint16_t prv_num_rows([[maybe_unused]] OptionMenu *option_menu, void *context) {
  WatchfaceMenuData *data = context;
  return app_menu_data_source_get_count(&data->data_source) + prv_first_row(data);
}

static void prv_draw_row(OptionMenu *option_menu, GContext *ctx, const Layer *cell_layer,
                         const GRect *text_frame, uint32_t row, bool selected, void *context) {
  WatchfaceMenuData *data = context;
  const uint16_t first = prv_first_row(data);
  const char *text =
      (row < first) ? pbl_i18n_get(MODE_WATCHFACE_SAME, data)
                    : app_menu_data_source_get_node_at_index(&data->data_source, row - first)->name;
  option_menu_system_draw_row(option_menu, ctx, cell_layer, text_frame, text, selected, context);
}

static void prv_select(OptionMenu *option_menu, int selection, void *context) {
  WatchfaceMenuData *data = context;
  const uint16_t first = prv_first_row(data);
  // No second selection while the window closes
  window_set_click_config_provider(&option_menu->window, nullptr);
  AppInstallId id = INSTALL_ID_INVALID;
  if (selection >= first) {
    id = app_menu_data_source_get_node_at_index(&data->data_source, selection - first)->install_id;
  }
  watchface_set_for_mode(data->mode, id);
  app_window_stack_pop(true /* animated */);
}

static void prv_reload(void *context) {
  option_menu_reload_data(((WatchfaceMenuData *)context)->option_menu);
}

static void prv_unload(OptionMenu *option_menu, void *context) {
  WatchfaceMenuData *data = context;
  option_menu_destroy(option_menu);
  app_menu_data_source_deinit(&data->data_source);
  pbl_i18n_free_all(data);
  app_free(data);
}

#ifdef CONFIG_WATCHFACE_PREVIEWS
static void prv_carousel_select(AppInstallId id, void *context) {
  watchface_set_for_mode((DeviceMode)(uintptr_t)context, id);
  app_window_stack_pop(true /* animated */);
}

static bool prv_push_carousel(DeviceMode mode) {
  // Normal has no other mode to follow
  return watchface_carousel_push(&(WatchfaceCarouselConfig){
    .active = watchface_get_for_mode(mode),
    .first_label = (mode == DeviceModeNormal) ? nullptr : MODE_WATCHFACE_SAME,
    .first_watchface = watchface_get_for_mode(DeviceModeNormal),
    .select = prv_carousel_select,
    .context = (void *)(uintptr_t)mode,
  });
}
#endif

void mode_watchface_menu_push(DeviceMode mode) {
#ifdef CONFIG_WATCHFACE_PREVIEWS
  if (prv_push_carousel(mode)) {
    return;
  }
#endif
  WatchfaceMenuData *data = app_zalloc_check(sizeof(*data));
  data->mode = mode;
  data->option_menu = option_menu_create();
  app_menu_data_source_init(&data->data_source,
                            &(AppMenuDataSourceCallbacks){
                              .changed = prv_reload,
                              .filter = prv_filter,
                            },
                            data);

  const GColor highlight = shell_prefs_get_theme_highlight_color();
  const OptionMenuConfig config = {
    .title = pbl_i18n_get("Watchface", data),
    .choice = prv_get_choice(data),
    .status_colors = {GColorWhite, GColorBlack},
    .highlight_colors = {highlight, gcolor_legible_over(highlight)},
    .icons_enabled = true,
  };
  option_menu_configure(data->option_menu, &config);
  option_menu_set_colors_follow_theme(data->option_menu);
  option_menu_set_callbacks(data->option_menu,
                            &(OptionMenuCallbacks){
                              .select = prv_select,
                              .get_num_rows = prv_num_rows,
                              .draw_row = prv_draw_row,
                              .unload = prv_unload,
                            },
                            data);
  app_window_stack_push(&data->option_menu->window, true /* animated */);
}
