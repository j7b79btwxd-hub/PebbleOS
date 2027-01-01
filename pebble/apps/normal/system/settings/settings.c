/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "settings.h"

#include "modes.h"
#include "place.h"

#include <pbl/i18n/i18n.h>
#include <pbl/kernel/assert.h>
#include <pbl/util/size.h>

#include <pebble/applib/app.h>
#include <pebble/applib/app_launch_reason.h>
#include <pebble/applib/app_malloc.h>
#include <pebble/apps/system/settings/menu.h>
#include <pebble/process_management/process_manager.h>
#include <pebble/shell/normal/app_idle_timeout.h>
#include <pebble/shell/prefs.h>
#include <pebble/ui/app_window_stack.h>
#include <pebble/ui/ui.h>
#include <resource/resource_ids.auto.h>

#define SETTINGS_CATEGORY_MENU_CELL_UNFOCUSED_ROUND_VERTICAL_PADDING 14

// Larger round displays fit two unfocused rows on each side of the focused row
#if PBL_DISPLAY_HEIGHT >= 200
#define SETTINGS_CATEGORY_MENU_NUM_UNFOCUSED_ROWS_PER_SIDE 2
#else
#define SETTINGS_CATEGORY_MENU_NUM_UNFOCUSED_ROWS_PER_SIDE 1
#endif

#ifdef CONFIG_SETTINGS_ICONS
// Icon resource IDs for each settings menu item (RESOURCE_ID_INVALID means no icon)
static const uint32_t SETTINGS_MENU_ICON_RESOURCES[SettingsMenuItem_Count] = {
  [SettingsMenuItemBluetooth] = RESOURCE_ID_SETTINGS_MENU_ICON_BLUETOOTH,
  [SettingsMenuItemNotifications] = RESOURCE_ID_SETTINGS_MENU_ICON_NOTIFICATIONS,
#ifdef CONFIG_HAPTICS
  [SettingsMenuItemVibrations] = RESOURCE_ID_SETTINGS_MENU_ICON_VIBRATIONS,
#endif
  [SettingsMenuItemModes] = RESOURCE_ID_SETTINGS_MENU_ICON_QUIET_TIME,
  [SettingsMenuItemTimeline] = RESOURCE_ID_SETTINGS_MENU_ICON_TIMELINE,
  [SettingsMenuItemQuickLaunch] = RESOURCE_ID_SETTINGS_MENU_ICON_QUICK_LAUNCH,
  [SettingsMenuItemDateTime] = RESOURCE_ID_SETTINGS_MENU_ICON_DATE_TIME,
  [SettingsMenuItemDisplay] = RESOURCE_ID_SETTINGS_MENU_ICON_DISPLAY,
  [SettingsMenuItemHealth] = RESOURCE_ID_SETTINGS_MENU_ICON_HEALTH,
  [SettingsMenuItemThemes] = RESOURCE_ID_SETTINGS_MENU_ICON_THEMES,
  [SettingsMenuItemActivity] = RESOURCE_ID_SETTINGS_MENU_ICON_BACKGROUND_APP,
#ifdef CONFIG_SERVICE_LOCK
  [SettingsMenuItemPasscode] = RESOURCE_ID_SETTINGS_MENU_ICON_SYSTEM,
#endif
#ifdef CONFIG_SETTINGS_EXPERIMENTAL
  [SettingsMenuItemExperimental] = RESOURCE_ID_SETTINGS_MENU_ICON_SYSTEM,
#endif
  [SettingsMenuItemSystem] = RESOURCE_ID_SETTINGS_MENU_ICON_SYSTEM,
};
#endif

typedef struct {
  Window window;
  MenuLayer menu_layer;
#ifdef CONFIG_SETTINGS_ICONS
  GBitmap *icons[SettingsMenuItem_Count];
#endif
  struct pbl_wire_subscriber pref_change_subscriber; //!< Follows pref changes
} SettingsAppData;

static void prv_pref_change_handler(void *key, void *context) {
  SettingsAppData *data = context;
  // Reload the menu when any pref changes: cell heights are cached by the menu
  // layer and can change with the preferred content size. Re-anchor the
  // selection afterwards so the scroll offset stays within the new geometry.
  menu_layer_reload_data(&data->menu_layer);
  menu_layer_set_selected_index(&data->menu_layer, menu_layer_get_selected_index(&data->menu_layer),
                                MenuRowAlignCenter, false /* animated */);
}

static uint16_t prv_get_num_rows_callback(MenuLayer *menu_layer, uint16_t section_index,
                                          void *context) {
  return SettingsMenuItem_Count;
}

static void prv_draw_row_callback(GContext *ctx, const Layer *cell_layer, MenuIndex *cell_index,
                                  void *context) {
  SettingsAppData *data = context;

  PBL_ASSERTN(cell_index->row < SettingsMenuItem_Count);

  const char *category_title = settings_menu_get_submodule_info(cell_index->row)->name;
  const char *title = pbl_i18n_get(category_title, data);
  GColor highlight_bg = shell_prefs_get_theme_highlight_color();
  menu_layer_set_highlight_colors(&(data->menu_layer), highlight_bg,
                                  gcolor_legible_over(highlight_bg));
  menu_layer_set_scroll_wrap_around(&(data->menu_layer),
                                    shell_prefs_get_menu_scroll_wrap_around_enable());
  menu_layer_set_scroll_vibe_on_wrap(
      &(data->menu_layer),
      shell_prefs_get_menu_scroll_vibe_behavior() == MenuScrollVibeOnWrapAround);
  menu_layer_set_scroll_vibe_on_blocked(
      &(data->menu_layer), shell_prefs_get_menu_scroll_vibe_behavior() == MenuScrollVibeOnLocked);

#ifdef CONFIG_SETTINGS_ICONS
  GBitmap *icon = data->icons[cell_index->row];
#else
  GBitmap *icon = nullptr;
#endif
  menu_cell_basic_draw(ctx, cell_layer, title, nullptr, icon);
}

static void prv_select_callback(MenuLayer *menu_layer, MenuIndex *cell_index, void *context) {
  settings_place_set_page(cell_index->row);
  settings_menu_push(cell_index->row);
}

static void prv_selection_changed_callback(MenuLayer *menu_layer, MenuIndex new_index,
                                           MenuIndex old_index, void *context) {
  const SettingsAppData *data = context;
  // The selection can still be moving when a page opens
  if (app_window_stack_get_top_window() == &data->window) {
    settings_place_set_menu(new_index.row);
  }
}

static int16_t prv_get_cell_height_callback(MenuLayer *menu_layer, MenuIndex *cell_index,
                                            void *context) {
#if PBL_ROUND
  PBL_ASSERTN(cell_index->row < SettingsMenuItem_Count);

  const int16_t focused_cell_height = MENU_CELL_ROUND_FOCUSED_SHORT_CELL_HEIGHT;
  const int16_t unfocused_cell_height =
      (((PBL_DISPLAY_HEIGHT - focused_cell_height) / 2) -
       SETTINGS_CATEGORY_MENU_CELL_UNFOCUSED_ROUND_VERTICAL_PADDING) /
      SETTINGS_CATEGORY_MENU_NUM_UNFOCUSED_ROWS_PER_SIDE;
  return menu_layer_is_index_selected(menu_layer, cell_index) ? focused_cell_height
                                                              : unfocused_cell_height;
#else
  return menu_cell_basic_cell_height();
#endif
}

static int16_t prv_get_separator_height_callback(MenuLayer *menu_layer, MenuIndex *cell_index,
                                                 void *context) {
  return 0;
}

static void prv_window_load(Window *window) {
  SettingsAppData *data = window_get_user_data(window);

#ifdef CONFIG_SETTINGS_ICONS
  // Load icons
  for (size_t i = 0; i < PBL_ARRAY_SIZE(data->icons); i++) {
    if (SETTINGS_MENU_ICON_RESOURCES[i] != RESOURCE_ID_INVALID) {
      data->icons[i] = gbitmap_create_with_resource(SETTINGS_MENU_ICON_RESOURCES[i]);
    } else {
      data->icons[i] = nullptr;
    }
  }
#endif

  // Create the menu
  GRect bounds = data->window.layer.bounds;
#if PBL_ROUND
  bounds =
      grect_inset_internal(bounds, 0, SETTINGS_CATEGORY_MENU_CELL_UNFOCUSED_ROUND_VERTICAL_PADDING);
#endif
  MenuLayer *menu_layer = &data->menu_layer;
  menu_layer_init(menu_layer, &bounds);
  menu_layer_set_callbacks(menu_layer, data,
                           &(MenuLayerCallbacks){
                             .get_num_rows = prv_get_num_rows_callback,
                             .get_cell_height = prv_get_cell_height_callback,
                             .draw_row = prv_draw_row_callback,
                             .select_click = prv_select_callback,
                             .selection_changed = prv_selection_changed_callback,
                             .get_separator_height = prv_get_separator_height_callback
                           });
  menu_layer_set_click_config_onto_window(menu_layer, &data->window);
  menu_layer_set_scroll_wrap_around(menu_layer, shell_prefs_get_menu_scroll_wrap_around_enable());
  menu_layer_set_scroll_vibe_on_wrap(
      menu_layer, shell_prefs_get_menu_scroll_vibe_behavior() == MenuScrollVibeOnWrapAround);
  menu_layer_set_scroll_vibe_on_blocked(
      menu_layer, shell_prefs_get_menu_scroll_vibe_behavior() == MenuScrollVibeOnLocked);
  menu_layer_set_selected_index(menu_layer, MenuIndex(0, settings_place_get_launch().menu_row),
                                MenuRowAlignCenter, false /* animated */);

  layer_add_child(&data->window.layer, menu_layer_get_layer(menu_layer));

  data->pref_change_subscriber = (struct pbl_wire_subscriber){
    .chan = &prefs_chan,
    .fn = prv_pref_change_handler,
    .context = data,
  };
  pbl_wire_subscribe(&data->pref_change_subscriber);
}

static void prv_window_unload(Window *window) {
  SettingsAppData *data = window_get_user_data(window);

  pbl_wire_unsubscribe(&data->pref_change_subscriber);

#ifdef CONFIG_SETTINGS_ICONS
  // Free icons
  for (size_t i = 0; i < PBL_ARRAY_SIZE(data->icons); i++) {
    if (data->icons[i]) {
      gbitmap_destroy(data->icons[i]);
    }
  }
#endif

  menu_layer_deinit(&data->menu_layer);
  app_free(data);
}

static void prv_window_appear(Window *window) {
  SettingsAppData *data = window_get_user_data(window);
  settings_place_set_menu(menu_layer_get_selected_index(&data->menu_layer).row);
}

static void handle_init(void) {
  SettingsAppData *data = app_zalloc_check(sizeof(SettingsAppData));

  Window *window = &data->window;
  window_init(window, WINDOW_NAME("Settings"));
  window_set_user_data(window, data);
  window_set_window_handlers(window, &(WindowHandlers){
                                       .load = prv_window_load,
                                       .appear = prv_window_appear,
                                       .unload = prv_window_unload,
                                     });
  if (app_launch_reason() == APP_LAUNCH_SYSTEM) {
    const uintptr_t args = (uintptr_t)process_manager_get_current_process_args();
    if (args >= 1 && args <= DeviceModeCount) {
      const bool animated = false;
      app_window_stack_push(window, animated);
      menu_layer_set_selected_index(&data->menu_layer, MenuIndex(0, SettingsMenuItemModes),
                                    MenuRowAlignCenter, animated);
      settings_place_set_page(SettingsMenuItemModes);
      settings_menu_push_at_row(SettingsMenuItemModes, (uint16_t)(args - 1));
      settings_modes_push_page((DeviceMode)(args - 1));
      return;
    }
  }
  const SettingsPlace place = settings_place_get_launch();
  app_window_stack_push(window, !place.in_page);
  if (place.in_page) {
    settings_place_set_page(place.menu_row);
    settings_menu_push_at_row(place.menu_row, place.page_row);
  }
}

static void handle_deinit(void) {
  // Window unload deinits everything
}

static void s_main(void) {
  handle_init();
  app_idle_timeout_start(APP_IDLE_TIMEOUT_MENU_MS);
  app_event_loop();
  handle_deinit();
}

const PebbleProcessMd *settings_get_app_info() {
  static const PebbleProcessMdSystem s_settings_app = {
    .common =
        {
          .main_func = s_main,
          // UUID: 07e0d9cb-8957-4bf7-9d42-35bf47caadfe
          .uuid =
              {0x07, 0xe0, 0xd9, 0xcb, 0x89, 0x57, 0x4b, 0xf7, 0x9d, 0x42, 0x35, 0xbf, 0x47, 0xca,
               0xad, 0xfe},
        },
    .name = pbl_i18n_noop("Settings"),
    .icon_resource_id = RESOURCE_ID_SETTINGS_TINY,
  };
  return (const PebbleProcessMd *)&s_settings_app;
}
