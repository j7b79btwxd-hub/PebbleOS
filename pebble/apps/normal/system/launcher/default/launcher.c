/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "app_glance_folder.h"
#include "folder_icon.h"
#include "folder_store_service.h"
#include "menu_model.h"
#include "recents_layer.h"

#include <stdio.h>
#include <string.h>

#include <pbl/kernel/compiler.h>

#include <pebble/applib/app.h>
#include <pebble/applib/app_focus_service.h>
#include <pebble/applib/app_malloc.h>
#include <pebble/applib/tick_timer_service.h>
#include <pebble/apps/system/control_center.h>
#include <pebble/apps/system/launcher/default/app_glance.h>
#include <pebble/apps/system/launcher/default/launcher.h>
#include <pebble/apps/system/launcher/default/menu_layer.h>
#include <pebble/graphics/ui/window_private.h>
#include <pebble/process_management/app_manager.h>
#include <pebble/process_state/app_state/app_state.h>
#include <pebble/shell/normal/app_idle_timeout.h>
#include <pebble/shell/normal/watchface.h>
#include <pebble/shell/prefs.h>
#include <pebble/ui/app_window_stack.h>
#include <pebble/ui/popup_menu.h>
#include <pebble/ui/text_entry.h>

//! What a list of rows reads from: the folders and the app data source
typedef struct LauncherRowsContext {
  FolderStore *store;
  AppMenuDataSource *data_source;
} LauncherRowsContext;

typedef struct LauncherAppWindowData {
  Window window;
  LauncherMenuLayer launcher_menu_layer;
  AppMenuDataSource app_menu_data_source;
  struct pbl_wire_subscriber pref_change_subscriber;
  FolderStore store;
  LauncherRowsContext rows_context;
  LauncherRow rows[MENU_MAX_ROWS];
  LauncherMenuRows menu_rows;
  RecentsLayer recents;
  struct LauncherFolderWindowData *folder_window; //!< the open folder, or NULL
  ClickConfigProvider list_click_config;          //!< the buttons of the list
} LauncherAppWindowData;

typedef struct LauncherAppPersistedData {
  LauncherDrawState draw_state;
} LauncherAppPersistedData;

static LauncherAppPersistedData s_launcher_app_persisted_data;

/////////////////////////////
// AppFocusService handlers

static void prv_did_focus(bool in_focus) {
  LauncherAppWindowData *data = app_state_get_user_data();
  if (in_focus) {
    launcher_menu_layer_set_selection_animations_enabled(&data->launcher_menu_layer, true);
  }
}

static void prv_will_focus(bool in_focus) {
  LauncherAppWindowData *data = app_state_get_user_data();
  if (!in_focus) {
    launcher_menu_layer_set_selection_animations_enabled(&data->launcher_menu_layer, false);
  }
}

static void prv_pref_change_handler([[maybe_unused]] void *key, void *context) {
  LauncherAppWindowData *data = context;
  launcher_menu_layer_update_content_size(&data->launcher_menu_layer);
}

////////////////////////////////
// AppMenuDataSource callbacks

static bool prv_app_filter_callback([[maybe_unused]] AppMenuDataSource *source,
                                    AppInstallEntry *entry) {
  // Skip watchfaces and hidden apps
  return (!app_install_entry_is_watchface(entry) && !app_install_entry_is_hidden((entry)));
}

static void prv_refresh(LauncherAppWindowData *data);

static void prv_data_changed(void *context) {
  prv_refresh(context);
}

//! We're not 100% sure of the order of the launcher list yet, so use this function to transform
//! the row index to achieve the desired list ordering
static uint16_t prv_transform_index(AppMenuDataSource *data_source, uint16_t original_index,
                                    void *context) {
#ifdef CONFIG_SHELL_SDK
  // We want the newest installed developer app to appear at the top
  // This works at the moment because there is only one system app, Watchfaces
  return app_menu_data_source_get_count(data_source) - 1 - original_index;
#else
  return original_index;
#endif
}

/////////////////////
// Folders

// UUID of the Watchfaces app, which is always the first row of the launcher
static const Uuid s_watchfaces_app_uuid = {
  0x18, 0xe4, 0x43, 0xce, 0x38, 0xfd, 0x47, 0xc8, 0x84, 0xd5, 0x6d, 0x0c, 0x77, 0x5f, 0xbe, 0x55,
};

//! Picker entries that are not folders
#define PICKER_REMOVE_FROM_FOLDER (-2)
#define PICKER_NEW_FOLDER         (-1)
#define PICKER_RENAME_FOLDER      (-3)
#define PICKER_CHANGE_WATCHFACE   (-4)

typedef struct LauncherFolderWindowData {
  Window window;
  LauncherMenuLayer launcher_menu_layer;
  LauncherRowsContext rows_context;
  uint16_t folder_index;
  LauncherRow rows[MENU_MAX_ROWS];
  LauncherMenuRows menu_rows;
} LauncherFolderWindowData;

//! What the long press menu is for, and its items
typedef struct LauncherOptions {
  FolderStore *store;
  int8_t folder;    //!< the folder the options are for, or -1 to pick one for the app
  uint8_t uuid[16]; //!< the app to move
  AppInstallId app_id;
  int8_t items[MENU_MAX_FOLDERS + 2];
  uint8_t num_items;
} LauncherOptions;

//! The apps to list, in the order of the data source's list
typedef struct LauncherAppList {
  MenuApp apps[MENU_MAX_ROWS];
  uint16_t list_index[MENU_MAX_ROWS];
  size_t num_apps;
  int watchfaces_index;
} LauncherAppList;

//! Collect all apps (only_folder -1) or the apps in one folder. Watchfaces is set aside.
static void prv_collect_apps(AppMenuDataSource *data_source, const FolderStore *store,
                             int only_folder, LauncherAppList *out) {
  out->num_apps = 0;
  out->watchfaces_index = -1;
  const uint16_t count = app_menu_data_source_get_count(data_source);
  for (uint16_t i = 0; i < count && out->num_apps < MENU_MAX_ROWS; i++) {
    AppMenuNode *node = (AppMenuNode *)list_get_at((ListNode *)data_source->list, i);
    if (!node) {
      continue;
    }
    if (memcmp(&node->uuid, &s_watchfaces_app_uuid, sizeof(Uuid)) == 0) {
      out->watchfaces_index = i;
      continue;
    }
    const int folder = folder_store_app_folder(store, (const uint8_t *)&node->uuid);
    if (only_folder >= 0 && folder != only_folder) {
      continue;
    }
    MenuApp *app = &out->apps[out->num_apps];
    app->name = node->name;
    // Inside a folder the apps have no folder of their own
    app->folder = (only_folder >= 0) ? -1 : (int8_t)folder;
    out->list_index[out->num_apps] = i;
    out->num_apps++;
  }
}

//! Convert the menu model rows into launcher rows. Watchfaces is only used when it exists.
static uint16_t prv_convert_rows(const MenuRow *menu_rows, size_t n, const LauncherAppList *list,
                                 LauncherRow *out) {
  uint16_t count = 0;
  for (size_t i = 0; i < n && count < MENU_MAX_ROWS; i++) {
    switch (menu_rows[i].kind) {
      case MenuRowWatchface:
        if (list->watchfaces_index >= 0) {
          out[count++] =
              (LauncherRow){.is_folder = false, .index = (uint16_t)list->watchfaces_index};
        }
        break;
      case MenuRowFolder:
        out[count++] = (LauncherRow){.is_folder = true, .index = (uint16_t)menu_rows[i].index};
        break;
      case MenuRowApp:
        out[count++] =
            (LauncherRow){.is_folder = false, .index = list->list_index[menu_rows[i].index]};
        break;
    }
  }
  return count;
}

//! @return How many installed apps are in the folder
static uint16_t prv_folder_app_count(AppMenuDataSource *data_source, const FolderStore *store,
                                     uint16_t folder_index) {
  uint16_t count = 0;
  for (ListNode *node = (ListNode *)data_source->list; node; node = list_get_next(node)) {
    const AppMenuNode *app = (const AppMenuNode *)node;
    if (folder_store_app_folder(store, (const uint8_t *)&app->uuid) == (int)folder_index) {
      count++;
    }
  }
  return count;
}

static void prv_build_root_rows(LauncherAppWindowData *data) {
  LauncherAppList *list = app_malloc_check(sizeof(*list));
  MenuRow *menu_rows = app_malloc_check(sizeof(MenuRow) * MENU_MAX_ROWS);
  MenuFolder folders[MENU_MAX_FOLDERS];
  memcpy(folders, data->store.folders, sizeof(folders));
  for (uint16_t i = 0; i < MENU_MAX_FOLDERS; i++) {
    // Its apps may be uninstalled, or not be back yet from the phone
    folders[i].used =
        folders[i].used && prv_folder_app_count(&data->app_menu_data_source, &data->store, i) > 0;
  }

  prv_collect_apps(&data->app_menu_data_source, &data->store, -1, list);
  const size_t n = menu_build_rows(list->apps, list->num_apps, folders, MENU_MAX_FOLDERS, menu_rows,
                                   MENU_MAX_ROWS);
  data->menu_rows.count = prv_convert_rows(menu_rows, n, list, data->rows);

  app_free(menu_rows);
  app_free(list);
}

static void prv_build_folder_rows(LauncherFolderWindowData *data) {
  LauncherAppList *list = app_malloc_check(sizeof(*list));
  MenuRow *menu_rows = app_malloc_check(sizeof(MenuRow) * MENU_MAX_ROWS);

  const LauncherRowsContext *rc = &data->rows_context;
  prv_collect_apps(rc->data_source, rc->store, data->folder_index, list);
  // Only at the top of the launcher
  list->watchfaces_index = -1;
  const size_t n = menu_build_rows(list->apps, list->num_apps, NULL, 0, menu_rows, MENU_MAX_ROWS);
  data->menu_rows.count = prv_convert_rows(menu_rows, n, list, data->rows);

  app_free(menu_rows);
  app_free(list);
}

static void prv_draw_folder(GContext *ctx, const GRect *frame, bool is_highlighted,
                            int16_t screen_center_y, uint16_t folder_index, void *context) {
  const LauncherRowsContext *rc = context;
  LauncherAppGlance *glance = launcher_app_glance_folder_create(
      rc->store->folders[folder_index].name,
      prv_folder_app_count(rc->data_source, rc->store, folder_index), screen_center_y);
  launcher_app_glance_draw(ctx, frame, glance, is_highlighted);
  launcher_app_glance_destroy(glance);
}

//! Rebuild every list on show, after the apps or the folders changed
static void prv_refresh(LauncherAppWindowData *data) {
  prv_build_root_rows(data);
  launcher_menu_layer_reload_data(&data->launcher_menu_layer);
  if (data->folder_window && !data->store.folders[data->folder_window->folder_index].used) {
    // The last app left the open folder, which deleted it
    app_window_stack_remove(&data->folder_window->window, false /* animated */);
  }
  if (data->folder_window) {
    prv_build_folder_rows(data->folder_window);
    launcher_menu_layer_reload_data(&data->folder_window->launcher_menu_layer);
  }
}

/////////////////////
// Folder names

typedef struct FolderRename {
  FolderStore *store;
  int folder;
} FolderRename;

static bool prv_rename_done(const char *text, void *context) {
  const FolderRename *rename = context;
  if (!folder_store_rename(rename->store, rename->folder, text)) {
    return false;
  }
  folder_store_service_save(rename->store);
  prv_refresh(app_state_get_user_data());
  return true;
}

static void prv_open_rename(FolderStore *store, int folder) {
  // One folder is renamed at a time
  static FolderRename s_rename;
  s_rename = (FolderRename){.store = store, .folder = folder};
  text_entry_push("Folder name", store->folders[folder].name, MENU_FOLDER_NAME_LEN, prv_rename_done,
                  &s_rename);
}

//! Pick the lowest "Folder N" name that is free and create it
static int prv_create_new_folder(FolderStore *store) {
  for (unsigned int n = 1; n <= MENU_MAX_FOLDERS; n++) {
    char name[MENU_FOLDER_NAME_LEN];
    snprintf(name, sizeof(name), "Folder %u", n);
    const int folder = folder_store_create(store, name);
    if (folder >= 0) {
      return folder;
    }
  }
  return -1;
}

/////////////////////
// Long press menu

static const char *prv_options_label(uint16_t index, void *context) {
  const LauncherOptions *options = context;
  const int8_t item = options->items[index];
  switch (item) {
    case PICKER_REMOVE_FROM_FOLDER:
      return "Remove from folder";
    case PICKER_NEW_FOLDER:
      return "New folder";
    case PICKER_RENAME_FOLDER:
      return "Rename folder";
    case PICKER_CHANGE_WATCHFACE:
      return "Change watchface";
    default:
      return options->store->folders[item].name;
  }
}

static bool prv_options_select(uint16_t index, void *context) {
  LauncherOptions *options = context;
  FolderStore *store = options->store;
  const int8_t item = options->items[index];
  if (item == PICKER_CHANGE_WATCHFACE) {
    // The Watchfaces app is the list to choose from
    app_manager_put_launch_app_event(&(AppLaunchEventConfig){
      .id = options->app_id,
      .common.reason = APP_LAUNCH_USER,
      .common.button = BUTTON_ID_SELECT,
    });
    return true;
  }
  int rename = -1;
  if (item == PICKER_RENAME_FOLDER) {
    rename = options->folder;
  } else if (item == PICKER_REMOVE_FROM_FOLDER) {
    folder_store_move_app(store, options->uuid, -1);
  } else if (item == PICKER_NEW_FOLDER) {
    const int folder = prv_create_new_folder(store);
    if (folder >= 0 && folder_store_move_app(store, options->uuid, folder)) {
      rename = folder;
    } else {
      folder_store_delete(store, folder);
    }
  } else {
    folder_store_move_app(store, options->uuid, item);
  }
  folder_store_service_save(store);
  prv_refresh(app_state_get_user_data());
  if (rename >= 0) {
    prv_open_rename(store, rename);
  }
  return true;
}

static void prv_options_closed(void *context) {
  app_free(context);
}

static const PopupMenuConfig s_options_config = {
  .get_label = prv_options_label,
  .select = prv_options_select,
  .closed = prv_options_closed,
};

static void prv_load_options(LauncherOptions *options) {
  if (options->folder >= 0) {
    options->items[options->num_items++] = PICKER_RENAME_FOLDER;
    return;
  }
  if (memcmp(options->uuid, &s_watchfaces_app_uuid, sizeof(Uuid)) == 0) {
    options->items[options->num_items++] = PICKER_CHANGE_WATCHFACE;
    return;
  }
  const int current = folder_store_app_folder(options->store, options->uuid);
  if (current >= 0) {
    options->items[options->num_items++] = PICKER_REMOVE_FROM_FOLDER;
  }
  size_t num_folders = 0;
  for (int8_t i = 0; i < MENU_MAX_FOLDERS; i++) {
    if (options->store->folders[i].used) {
      num_folders++;
      if (i != current) {
        options->items[options->num_items++] = i;
      }
    }
  }
  if (num_folders < MENU_MAX_FOLDERS) {
    options->items[options->num_items++] = PICKER_NEW_FOLDER;
  }
}

//! @param app The app to move, or NULL for the options of the folder
static void prv_push_options(FolderStore *store, int8_t folder, const AppMenuNode *app) {
  LauncherOptions *options = app_zalloc_check(sizeof(*options));
  options->store = store;
  options->folder = folder;
  const char *title;
  KinoReel *icon = nullptr;
  if (app) {
    memcpy(options->uuid, &app->uuid, sizeof(options->uuid));
    options->app_id = app->install_id;
    title = app->name;
    if (app->icon_resource_id != 0) {
      icon = kino_reel_create_with_resource_system(app->app_num, app->icon_resource_id);
    }
  } else {
    title = store->folders[folder].name;
    icon = folder_icon_create();
  }
  prv_load_options(options);
  popup_menu_push(title, icon, options->num_items, &s_options_config, options);
}

static void prv_open_picker(uint16_t list_index, void *context) {
  const LauncherRowsContext *rc = context;
  AppMenuNode *node = (AppMenuNode *)list_get_at((ListNode *)rc->data_source->list, list_index);
  if (!node) {
    return;
  }
  prv_push_options(rc->store, -1, node);
}

static void prv_open_folder_options(uint16_t folder_index, void *context) {
  const LauncherRowsContext *rc = context;
  prv_push_options(rc->store, (int8_t)folder_index, nullptr);
}

/////////////////////
// Folder windows

static void prv_folder_window_load(Window *window) {
  LauncherFolderWindowData *data = window_get_user_data(window);
  prv_build_folder_rows(data);

  launcher_menu_layer_init(&data->launcher_menu_layer, data->rows_context.data_source);
  launcher_menu_layer_set_rows(&data->launcher_menu_layer, &data->menu_rows);
  launcher_menu_layer_set_click_config_onto_window(&data->launcher_menu_layer, window);
  layer_add_child(window_get_root_layer(window),
                  launcher_menu_layer_get_layer(&data->launcher_menu_layer));
}

static void prv_folder_window_unload(Window *window) {
  LauncherFolderWindowData *data = window_get_user_data(window);
  launcher_menu_layer_deinit(&data->launcher_menu_layer);
  ((LauncherAppWindowData *)app_state_get_user_data())->folder_window = nullptr;
  app_free(data);
}

static void prv_open_folder(uint16_t folder_index, void *context) {
  const LauncherRowsContext *rc = context;
  LauncherFolderWindowData *data = app_zalloc_check(sizeof(*data));
  data->rows_context = *rc;
  data->folder_index = folder_index;
  data->menu_rows = (LauncherMenuRows){
    .rows = data->rows,
    .count = 0,
    .draw_folder = prv_draw_folder,
    .move_app = prv_open_picker,
    .context = &data->rows_context,
  };
  ((LauncherAppWindowData *)app_state_get_user_data())->folder_window = data;

  Window *window = &data->window;
  window_init(window, WINDOW_NAME("Launcher Folder"));
  window_set_user_data(window, data);
  window_set_window_handlers(window, &(WindowHandlers){
                                       .load = prv_folder_window_load,
                                       .unload = prv_folder_window_unload,
                                     });
  app_window_stack_push(window, true /* animated */);
}

/////////////////////
// Buttons

static void prv_open_control_center([[maybe_unused]] void *context) {
  app_manager_put_launch_system_app(control_center_app_get_info());
}

static void prv_back([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  prv_open_control_center(context);
}

static void prv_click_config(void *context) {
  LauncherAppWindowData *data = app_state_get_user_data();
  data->list_click_config(context);
  window_single_click_subscribe(BUTTON_ID_BACK, prv_back);
}

//! The buttons of the list, and Back for the control center
static void prv_set_click_config(LauncherAppWindowData *data) {
  Window *window = &data->window;
  launcher_menu_layer_set_click_config_onto_window(&data->launcher_menu_layer, window);
  data->list_click_config = window_get_click_config_provider(window);
  window_set_click_config_provider_with_context(window, prv_click_config,
                                                window_get_click_config_context(window));
}

/////////////////////
// Window callbacks

/////////////////////
// Recent apps

static void prv_recents_up([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  recents_layer_step(context, true /* older */);
}

static void prv_recents_down([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  recents_layer_step(context, false /* older */);
}

static void prv_recents_select([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  recents_layer_launch_selected(context);
}

static void prv_recents_back([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  recents_layer_set_open(context, false);
}

static void prv_recents_click_config([[maybe_unused]] void *context) {
  window_single_click_subscribe(BUTTON_ID_UP, prv_recents_up);
  window_single_click_subscribe(BUTTON_ID_DOWN, prv_recents_down);
  window_single_click_subscribe(BUTTON_ID_SELECT, prv_recents_select);
  window_single_click_subscribe(BUTTON_ID_BACK, prv_recents_back);
}

static void prv_recents_open_changed(bool open, void *context) {
  LauncherAppWindowData *data = context;
  if (open) {
    window_set_click_config_provider_with_context(&data->window, prv_recents_click_config,
                                                  &data->recents);
  } else {
    prv_set_click_config(data);
  }
}

static void prv_selection_changed(uint16_t row, [[maybe_unused]] void *context) {
  LauncherAppWindowData *data = app_state_get_user_data();
  recents_layer_set_menu_at_top(&data->recents, row == 0);
}

static bool prv_open_recents([[maybe_unused]] void *context) {
  LauncherAppWindowData *data = app_state_get_user_data();
  return recents_layer_set_open(&data->recents, true);
}

//! The Watchfaces row goes to the watchface. Its long press menu has the list to change it.
static AppInstallId prv_get_launch_id(const AppMenuNode *node, [[maybe_unused]] void *context) {
  if (uuid_equal(&node->uuid, &s_watchfaces_app_uuid)) {
    return watchface_get_default_install_id();
  }
  return node->install_id;
}

static void prv_init_menu_rows(LauncherAppWindowData *data) {
  data->rows_context = (LauncherRowsContext){
    .store = &data->store,
    .data_source = &data->app_menu_data_source,
  };
  data->menu_rows = (LauncherMenuRows){
    .rows = data->rows,
    .count = 0,
    .draw_folder = prv_draw_folder,
    .open_folder = prv_open_folder,
    .move_app = prv_open_picker,
    .folder_options = prv_open_folder_options,
    .get_launch_id = prv_get_launch_id,
    .up_at_top = prv_open_recents,
    .selection_changed = prv_selection_changed,
    .context = &data->rows_context,
  };
}

//! The time is at the top of the launcher
static void prv_minute_tick([[maybe_unused]] struct pbl_tm *tick_time,
                            [[maybe_unused]] TimeUnits units_changed) {
  LauncherAppWindowData *data = app_state_get_user_data();
  layer_mark_dirty(&data->recents.layer);
}

static void prv_window_load(Window *window) {
  LauncherAppWindowData *data = window_get_user_data(window);

  Layer *window_root_layer = window_get_root_layer(window);

  folder_store_service_load(&data->store);

  AppMenuDataSource *data_source = &data->app_menu_data_source;
  app_menu_data_source_init(data_source,
                            &(AppMenuDataSourceCallbacks){
                              .changed = prv_data_changed,
                              .filter = prv_app_filter_callback,
                              .transform_index = prv_transform_index,
                            },
                            data);

  LauncherMenuLayer *launcher_menu_layer = &data->launcher_menu_layer;
  launcher_menu_layer_init(launcher_menu_layer, data_source);
  prv_init_menu_rows(data);
  prv_build_root_rows(data);
  launcher_menu_layer_set_rows(launcher_menu_layer, &data->menu_rows);
  prv_set_click_config(data);
  layer_add_child(window_root_layer, launcher_menu_layer_get_layer(launcher_menu_layer));

  // The launcher always opens on its first row, with the recent apps above it
  RecentsLayer *recents = &data->recents;
  recents_layer_init(recents, launcher_menu_layer, data_source);
  recents->open_changed = prv_recents_open_changed;
  recents->back = prv_open_control_center;
  recents->context = data;
  layer_add_child(window_root_layer, &recents->layer);
  tick_timer_service_subscribe(MINUTE_UNIT, prv_minute_tick);

  app_focus_service_subscribe_handlers((AppFocusHandlers){
    .did_focus = prv_did_focus,
    .will_focus = prv_will_focus,
  });

  data->pref_change_subscriber = (struct pbl_wire_subscriber){
    .chan = &prefs_chan,
    .fn = prv_pref_change_handler,
    .context = data,
  };
  pbl_wire_subscribe(&data->pref_change_subscriber);
}

static void prv_window_unload(Window *window) {
  LauncherAppWindowData *data = window_get_user_data(window);

  // Capture the vertical range of the selection rectangle for compositor transition animations
  GRangeVertical launcher_selection_vertical_range;
  launcher_menu_layer_get_selection_vertical_range(&data->launcher_menu_layer,
                                                   &launcher_selection_vertical_range);

  // Save the draw state for the transition to the next app
  s_launcher_app_persisted_data = (LauncherAppPersistedData){
    .draw_state.selection_vertical_range = launcher_selection_vertical_range,
    .draw_state.selection_background_color = shell_prefs_get_theme_highlight_color(),
  };

  pbl_wire_unsubscribe(&data->pref_change_subscriber);
  app_focus_service_unsubscribe();
  tick_timer_service_unsubscribe();
  recents_layer_deinit(&data->recents);
  launcher_menu_layer_deinit(&data->launcher_menu_layer);
  app_menu_data_source_deinit(&data->app_menu_data_source);
}

////////////////////
// App boilerplate

static void prv_launcher_menu_window_push(void) {
  LauncherAppWindowData *data = app_zalloc_check(sizeof(*data));
  app_state_set_user_data(data);

  Window *window = &data->window;
  window_init(window, WINDOW_NAME("Launcher Menu"));
  window_set_user_data(window, data);
  window_set_window_handlers(window, &(WindowHandlers){
                                       .load = prv_window_load,
                                       .unload = prv_window_unload,
                                     });

  const bool animated = false;
  app_window_stack_push(window, animated);
}

static void prv_main(void) {
  prv_launcher_menu_window_push();

  app_idle_timeout_start(APP_IDLE_TIMEOUT_LAUNCHER_MS);

  app_event_loop();
}

const PebbleProcessMd *launcher_menu_app_get_app_info(void) {
  static const PebbleProcessMdSystem s_launcher_menu_app_info = {
    .common =
        {.main_func = prv_main,
         // UUID: dec0424c-0625-4878-b1f2-147e57e83688
         .uuid =
             {0xde, 0xc0, 0x42, 0x4c, 0x06, 0x25, 0x48, 0x78, 0xb1, 0xf2, 0x14, 0x7e, 0x57, 0xe8,
              0x36, 0x88},
         // Listed with the actions of the Quick Launch settings
         .visibility = ProcessVisibilityQuickLaunch},
    .name = "App Launcher",
  };
  return (const PebbleProcessMd *)&s_launcher_menu_app_info;
}

const LauncherDrawState *launcher_app_get_draw_state(void) {
  return &s_launcher_app_persisted_data.draw_state;
}
