/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "app_glance_folder.h"
#include "folder_icon.h"
#include "folder_store_service.h"
#include "menu_model.h"
#include "recents_layer.h"

#include <stdio.h>
#include <string.h>

#include <pbl/i18n/i18n.h>
#include <pbl/kernel/compiler.h>
#include <pbl/util/math.h>

#include <pebble/applib/app.h>
#include <pebble/applib/app_focus_service.h>
#include <pebble/applib/app_malloc.h>
#include <pebble/applib/graphics/fonts.h>
#include <pebble/applib/tick_timer_service.h>
#include <pebble/apps/system/launcher/default/app_glance.h>
#include <pebble/apps/system/launcher/default/launcher.h>
#include <pebble/apps/system/launcher/default/menu_layer.h>
#include <pebble/apps/system_app_ids.h>
#include <pebble/graphics/ui/input.h>
#include <pebble/graphics/ui/window_private.h>
#include <pebble/process_management/app_manager.h>
#include <pebble/process_management/kept_apps.h>
#include <pebble/process_management/launch_history.h>
#include <pebble/process_state/app_state/app_state.h>
#include <pebble/services/app_cache.h>
#include <pebble/services/touch/edge_swipe.h>
#include <pebble/shell/accent_colors.h>
#include <pebble/shell/normal/app_idle_timeout.h>
#include <pebble/shell/normal/watchface.h>
#include <pebble/shell/prefs.h>
#include <pebble/ui/app_window_stack.h>
#include <pebble/ui/popup_frame.h>
#include <pebble/ui/popup_menu.h>
#include <pebble/ui/text_entry.h>
#include <pebble/ui/title_box.h>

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
  LauncherRow page_rows[MENU_MAX_ROWS]; //!< in the order that slides in
  LauncherMenuRows menu_rows;
  RecentsLayer recents;
  TitleBox order_box;                             //!< the name of the order that slides in
  struct LauncherFolderWindowData *folder_window; //!< the open folder, or NULL
  bool folder_was_opened;                         //!< the rows do not show it yet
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

static void prv_set_click_config(LauncherAppWindowData *data);
static bool prv_end_move(LauncherAppWindowData *data);

static void prv_pref_change_handler([[maybe_unused]] void *key, void *context) {
  LauncherAppWindowData *data = context;
  prv_end_move(data);
  const PreferredContentSize size = data->launcher_menu_layer.content_size;
  launcher_menu_layer_update_content_size(&data->launcher_menu_layer);
  if (data->launcher_menu_layer.content_size != size) {
    recents_layer_attach_menu(&data->recents);
    if (!data->recents.open) {
      prv_set_click_config(data);
    }
  }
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

// UUID of the Notifications app, which is above the folders until the owner moves it
static const Uuid s_notifications_app_uuid = {
  0xb2, 0xca, 0xe8, 0x18, 0x10, 0xf8, 0x46, 0xdf, 0xad, 0x2b, 0x98, 0xad, 0x22, 0x54, 0xa3, 0xc1,
};

//! Items of the long press menus. The ones from 0 are folders to move an app to.
typedef enum {
  OptionMove = -8,
  OptionMoveToFolder,
  OptionRemoveFromFolder,
  OptionNewFolder,
  OptionRenameFolder,
  OptionFolderColor,
  OptionChangeWatchface,
  OptionKeepInstalled,
} Option;

typedef struct LauncherFolderWindowData {
  Window window;
  PopupFrame frame;
  LauncherMenuLayer launcher_menu_layer;
  LauncherRowsContext rows_context;
  uint16_t folder_index;
  LauncherRow rows[MENU_MAX_ROWS];
  LauncherMenuRows menu_rows;
  ClickConfigProvider list_click_config; //!< the buttons of the list
} LauncherFolderWindowData;

//! What the long press menu is for, and its items
typedef struct LauncherOptions {
  FolderStore *store;
  int8_t folder;    //!< the folder the options are for, or -1 for the app
  uint8_t uuid[16]; //!< the app
  AppInstallId app_id;
  int8_t items[MENU_MAX_FOLDERS + 4];
  uint8_t num_items;
} LauncherOptions;

//! The apps to list, in the order of the data source's list
typedef struct LauncherAppList {
  MenuApp apps[MENU_MAX_ROWS];
  uint16_t list_index[MENU_MAX_ROWS];
  bool kept[MENU_MAX_ROWS];
  size_t num_apps;
  int watchfaces_index;
} LauncherAppList;

//! @return For each app of the data source, its place among the last opened or installed ones, or
//! -1 if neither is known. NULL if the rows have another order. To free with app_free().
static int16_t *prv_load_recent_ranks(AppMenuDataSource *data_source, MenuOrder order) {
  if (order != MenuOrderRecent) {
    return nullptr;
  }
  const uint16_t count = app_menu_data_source_get_count(data_source);
  int16_t *ranks = app_malloc_check((count + 1) * sizeof(*ranks));
  AppInstallId *ids = app_malloc_check((count + 1) * sizeof(*ids));
  uint32_t *times = app_malloc_check((count + 1) * sizeof(*times));
  uint16_t i = 0;
  for (ListNode *node = (ListNode *)data_source->list; node && i < count;
       node = list_get_next(node), i++) {
    const AppMenuNode *app = (const AppMenuNode *)node;
    ranks[i] = (int16_t)launch_history_rank(&app->uuid);
    ids[i] = app->install_id;
  }

  // What the history does not have is from before it was kept, so it comes after
  app_cache_get_last_used(ids, times, count);
  for (i = 0; i < count; i++) {
    if (ranks[i] >= 0 || times[i] == 0) {
      continue;
    }
    ranks[i] = LAUNCH_HISTORY_MAX;
    for (uint16_t other = 0; other < count; other++) {
      ranks[i] += (times[other] > times[i]) ? 1 : 0;
    }
  }
  app_free(times);
  app_free(ids);
  return ranks;
}

//! Collect all apps (only_folder -1) or the apps in one folder. Watchfaces is set aside.
static void prv_collect_apps(AppMenuDataSource *data_source, const FolderStore *store,
                             const int16_t *recent_ranks, int only_folder, LauncherAppList *out) {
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
    app->leads = only_folder < 0 && uuid_equal(&node->uuid, &s_notifications_app_uuid);
    app->rank = recent_ranks
                    ? recent_ranks[i]
                    : (int16_t)folder_store_rank(store, (const FolderStoreKey *)&node->uuid);
    out->list_index[out->num_apps] = i;
    out->kept[out->num_apps] = kept_apps_contains(&node->uuid);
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
              (LauncherRow){.kind = LauncherRowApp, .index = (uint16_t)list->watchfaces_index};
        }
        break;
      case MenuRowFolder:
        out[count++] =
            (LauncherRow){.kind = LauncherRowFolder, .index = (uint16_t)menu_rows[i].index};
        break;
      case MenuRowApp:
        out[count++] = (LauncherRow){
          .kind = LauncherRowApp,
          .index = list->list_index[menu_rows[i].index],
          .kept = list->kept[menu_rows[i].index]
        };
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

//! What stands for a folder in the launch history
static Uuid prv_folder_uuid(int folder) {
  const FolderStoreKey key = folder_store_folder_key(folder);
  Uuid uuid;
  memcpy(&uuid, &key, sizeof(uuid));
  return uuid;
}

//! @return The place of a folder in the order on show, or -1
static int16_t prv_folder_rank(AppMenuDataSource *data_source, const FolderStore *store,
                               const int16_t *recent_ranks, uint16_t folder_index) {
  if (!recent_ranks) {
    const FolderStoreKey key = folder_store_folder_key(folder_index);
    return (int16_t)folder_store_rank(store, &key);
  }
  // The last of its own opening and the ones of its apps
  const Uuid uuid = prv_folder_uuid(folder_index);
  int16_t first = (int16_t)launch_history_rank(&uuid);
  const int16_t *next_rank = recent_ranks;
  for (ListNode *node = (ListNode *)data_source->list; node; node = list_get_next(node)) {
    const int16_t rank = *next_rank++;
    const AppMenuNode *app = (const AppMenuNode *)node;
    if (folder_store_app_folder(store, (const uint8_t *)&app->uuid) != (int)folder_index) {
      continue;
    }
    if (rank >= 0 && (first < 0 || rank < first)) {
      first = rank;
    }
  }
  return first;
}

//! @return The number of rows, which is the same in every order
static uint16_t prv_build_rows_in_order(LauncherAppWindowData *data, MenuOrder order,
                                        LauncherRow *out) {
  LauncherAppList *list = app_malloc_check(sizeof(*list));
  MenuRow *menu_rows = app_malloc_check(sizeof(MenuRow) * MENU_MAX_ROWS);
  int16_t *recent_ranks = prv_load_recent_ranks(&data->app_menu_data_source, order);
  MenuFolder folders[MENU_MAX_FOLDERS];
  memcpy(folders, data->store.folders, sizeof(folders));
  for (uint16_t i = 0; i < MENU_MAX_FOLDERS; i++) {
    // Its apps may be uninstalled, or not be back yet from the phone
    folders[i].used =
        folders[i].used && prv_folder_app_count(&data->app_menu_data_source, &data->store, i) > 0;
    folders[i].rank = prv_folder_rank(&data->app_menu_data_source, &data->store, recent_ranks, i);
  }

  prv_collect_apps(&data->app_menu_data_source, &data->store, recent_ranks, -1, list);
  app_free(recent_ranks);
  // The first row is for the order
  const size_t n = menu_build_rows(order, list->apps, list->num_apps, folders, MENU_MAX_FOLDERS,
                                   menu_rows, MENU_MAX_ROWS - 1);
  out[0] = (LauncherRow){.kind = LauncherRowButton, .index = order};
  const uint16_t count = 1 + prv_convert_rows(menu_rows, n, list, &out[1]);
  data->menu_rows.num_fixed = (list->watchfaces_index >= 0) ? 2 : 1;

  app_free(menu_rows);
  app_free(list);
  return count;
}

static void prv_build_root_rows(LauncherAppWindowData *data) {
  data->menu_rows.count = prv_build_rows_in_order(data, data->store.menu_order, data->rows);
}

static void prv_build_folder_rows(LauncherFolderWindowData *data) {
  LauncherAppList *list = app_malloc_check(sizeof(*list));
  MenuRow *menu_rows = app_malloc_check(sizeof(MenuRow) * MENU_MAX_ROWS);

  const LauncherRowsContext *rc = &data->rows_context;
  int16_t *recent_ranks = prv_load_recent_ranks(rc->data_source, rc->store->menu_order);
  prv_collect_apps(rc->data_source, rc->store, recent_ranks, data->folder_index, list);
  app_free(recent_ranks);
  // Only at the top of the launcher
  list->watchfaces_index = -1;
  const size_t n = menu_build_rows(rc->store->menu_order, list->apps, list->num_apps, NULL, 0,
                                   menu_rows, MENU_MAX_ROWS);
  data->menu_rows.count = prv_convert_rows(menu_rows, n, list, data->rows);

  app_free(menu_rows);
  app_free(list);
}

static void prv_draw_folder(GContext *ctx, const GRect *frame, bool is_highlighted,
                            int16_t round_inset, uint16_t folder_index, void *context) {
  const LauncherRowsContext *rc = context;
  LauncherAppGlance *glance = launcher_app_glance_folder_create(
      rc->store->folders[folder_index].name,
      prv_folder_app_count(rc->data_source, rc->store, folder_index), round_inset);
  launcher_app_glance_draw(ctx, frame, glance, is_highlighted);
  launcher_app_glance_destroy(glance);
}

//! @return The color of a row's folder, or GColorClear for the accent color
static GColor prv_row_color(const LauncherAppWindowData *data, uint16_t row) {
  if (row >= data->menu_rows.count || data->rows[row].kind != LauncherRowFolder) {
    return GColorClear;
  }
  return (GColor){.argb = data->store.folders[data->rows[row].index].color};
}

static uint16_t prv_selected_row(const LauncherAppWindowData *data) {
  return menu_layer_get_selected_index(&data->launcher_menu_layer.menu_layer).row;
}

/////////////////////
// Moving a row

static void prv_move_row(LauncherRow *rows, uint16_t from, uint16_t to) {
  const LauncherRow row = rows[from];
  if (from < to) {
    memmove(&rows[from], &rows[from + 1], (to - from) * sizeof(*rows));
  } else {
    memmove(&rows[to + 1], &rows[to], (from - to) * sizeof(*rows));
  }
  rows[to] = row;
}

//! Put the rows in the store as they are on show. The rows are only good until the apps change.
static void prv_store_order(LauncherAppWindowData *data, const LauncherMenuRows *rows) {
  FolderStoreKey *keys = app_malloc_check(sizeof(*keys) * MENU_MAX_ROWS);
  size_t count = 0;
  for (uint16_t i = rows->num_fixed; i < rows->count; i++) {
    const LauncherRow *row = &rows->rows[i];
    if (row->kind == LauncherRowFolder) {
      keys[count++] = folder_store_folder_key(row->index);
      continue;
    }
    const AppMenuNode *node =
        (const AppMenuNode *)list_get_at((ListNode *)data->app_menu_data_source.list, row->index);
    if (node) {
      memcpy(&keys[count++], &node->uuid, sizeof(*keys));
    }
  }
  folder_store_set_order(&data->store, keys, count);
  app_free(keys);
}

static void prv_root_move_row(uint16_t from, uint16_t to, [[maybe_unused]] void *context) {
  LauncherAppWindowData *data = app_state_get_user_data();
  prv_move_row(data->rows, from, to);
  prv_store_order(data, &data->menu_rows);
}

static void prv_folder_move_row(uint16_t from, uint16_t to, [[maybe_unused]] void *context) {
  LauncherAppWindowData *data = app_state_get_user_data();
  prv_move_row(data->folder_window->rows, from, to);
  prv_store_order(data, &data->folder_window->menu_rows);
}

//! The list on show
static LauncherMenuLayer *prv_top_menu(LauncherAppWindowData *data) {
  return data->folder_window ? &data->folder_window->launcher_menu_layer
                             : &data->launcher_menu_layer;
}

static void prv_start_move(LauncherAppWindowData *data) {
  data->recents.locked = true;
  // The slides from the edges would leave the launcher
  edge_swipe_set_app_allowed(false);
  launcher_menu_layer_set_moving(prv_top_menu(data), true);
}

//! Leave the row where it is now
//! @return False if no row was being moved
static bool prv_end_move(LauncherAppWindowData *data) {
  LauncherMenuLayer *menu = prv_top_menu(data);
  if (!menu->moving) {
    return false;
  }
  launcher_menu_layer_set_moving(menu, false);
  data->recents.locked = false;
  edge_swipe_set_app_allowed(app_window_stack_get_top_window() == &data->window);
  folder_store_service_save(&data->store);
  return true;
}

static void prv_move_done([[maybe_unused]] void *context) {
  prv_end_move(app_state_get_user_data());
}

//! Rebuild every list on show, after the apps or the folders changed
static void prv_refresh(LauncherAppWindowData *data) {
  prv_end_move(data);
  launcher_menu_layer_end_slide(&data->launcher_menu_layer);
  prv_build_root_rows(data);
  launcher_menu_layer_reload_data(&data->launcher_menu_layer);
  if (!data->recents.open) {
    // The selected row may be another one now
    launcher_menu_layer_set_highlight(&data->launcher_menu_layer,
                                      prv_row_color(data, prv_selected_row(data)));
  }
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
// Order of the rows

#define NUM_ORDERS (MenuOrderRecent + 1)
//! Below the order
#define FIRST_APP_ROW 1

static LauncherRow prv_get_selected(const LauncherMenuLayer *menu) {
  return menu->rows->rows[menu_layer_get_selected_index(&menu->menu_layer).row];
}

static void prv_select(LauncherMenuLayer *menu, LauncherRow row) {
  for (uint16_t i = 0; i < menu->rows->count; i++) {
    const LauncherRow *other = &menu->rows->rows[i];
    if (other->kind == row.kind && (row.kind == LauncherRowButton || other->index == row.index)) {
      launcher_menu_layer_select_row(menu, i);
      return;
    }
  }
}

//! Change the order of every list on show, which keep their selected apps
static void prv_set_order(LauncherAppWindowData *data, MenuOrder order) {
  if (data->store.menu_order == order) {
    return;
  }
  LauncherMenuLayer *top = prv_top_menu(data);
  const LauncherRow root_row = prv_get_selected(&data->launcher_menu_layer);
  const LauncherRow top_row = prv_get_selected(top);
  data->store.menu_order = order;
  folder_store_service_save(&data->store);
  prv_refresh(data);
  prv_select(&data->launcher_menu_layer, root_row);
  prv_select(top, top_row);
}

static const char *prv_order_name(MenuOrder order) {
  static const char *const s_labels[] = {
    [MenuOrderCustom] = pbl_i18n_noop("Custom order"),
    [MenuOrderAlphabetical] = pbl_i18n_noop("Alphabetical order"),
    [MenuOrderRecent] = pbl_i18n_noop("Recently opened"),
  };
  return s_labels[order];
}

static void prv_draw_order(GContext *ctx, const GRect *frame, uint16_t index,
                           [[maybe_unused]] void *context) {
  char name[32];
  char label[40];
  pbl_i18n_get_with_buffer(prv_order_name(index), name, sizeof(name));
  snprintf(label, sizeof(label), "<  %s  >", name);
  // The menu has set the color
  graphics_draw_text(ctx, label, fonts_get_system_font(FONT_KEY_GOTHIC_18),
                     GRect(0, (frame->size.h - 18) / 2 - 3, frame->size.w, 22),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);
}

static MenuOrder prv_get_order(const LauncherAppWindowData *data, bool next) {
  return (data->store.menu_order + (next ? 1 : NUM_ORDERS - 1)) % NUM_ORDERS;
}

static const LauncherRow *prv_get_page(bool next, [[maybe_unused]] void *context) {
  LauncherAppWindowData *data = app_state_get_user_data();
  prv_build_rows_in_order(data, prv_get_order(data, next), data->page_rows);
  return data->page_rows;
}

//! The list stays where it is, with the rows of the other order
static void prv_change_page(bool next, [[maybe_unused]] void *context) {
  LauncherAppWindowData *data = app_state_get_user_data();
  data->store.menu_order = prv_get_order(data, next);
  folder_store_service_save(&data->store);
  prv_refresh(data);
}

//! The box is only for when the line with the name is out of sight
static void prv_page_slid(bool next, [[maybe_unused]] void *context) {
  LauncherAppWindowData *data = app_state_get_user_data();
  if (recents_layer_covers_button_row(&data->recents)) {
    title_box_show(&data->order_box, prv_order_name(prv_get_order(data, next)), nullptr);
  }
}

static void prv_next_order([[maybe_unused]] void *context) {
  LauncherAppWindowData *data = app_state_get_user_data();
  launcher_menu_layer_next_page(&data->launcher_menu_layer);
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
  text_entry_push(pbl_i18n_noop("Folder name"), store->folders[folder].name, MENU_FOLDER_NAME_LEN,
                  prv_rename_done, &s_rename);
}

//! Pick the lowest "Folder N" name that is free and create it
static int prv_create_new_folder(FolderStore *store) {
  char format[MENU_FOLDER_NAME_LEN];
  pbl_i18n_get_with_buffer("Folder %u", format, sizeof(format));
  for (unsigned int n = 1; n <= MENU_MAX_FOLDERS; n++) {
    char name[MENU_FOLDER_NAME_LEN];
    snprintf(name, sizeof(name), format, n);
    const int folder = folder_store_create(store, name);
    if (folder >= 0) {
      // Not opened yet, unlike a deleted folder that it may take the number of
      const Uuid uuid = prv_folder_uuid(folder);
      launch_history_forget(&uuid);
      return folder;
    }
  }
  return -1;
}

/////////////////////
// Folder colors

typedef struct FolderColor {
  FolderStore *store;
  int folder;
} FolderColor;

static const char *prv_color_label(uint16_t index, [[maybe_unused]] void *context) {
  return accent_color_get_name(index);
}

static GColor prv_color_accent(uint16_t index, [[maybe_unused]] void *context) {
  return accent_color_get(index);
}

static bool prv_color_select(uint16_t index, void *context) {
  const FolderColor *color = context;
  color->store->folders[color->folder].color = accent_color_get(index).argb;
  folder_store_service_save(color->store);
  prv_refresh(app_state_get_user_data());
  return true;
}

static void prv_open_colors(FolderStore *store, int folder) {
  static const PopupMenuConfig s_config = {
    .get_label = prv_color_label,
    .select = prv_color_select,
    .get_accent = prv_color_accent,
  };
  // One folder is changed at a time
  static FolderColor s_color;
  s_color = (FolderColor){.store = store, .folder = folder};
  const int current = accent_color_find((GColor){.argb = store->folders[folder].color});
  popup_menu_push_selected(pbl_i18n_noop("Folder color"), folder_icon_create(), ACCENT_COLOR_COUNT,
                           (uint16_t)PBL_MAX(current, 0), &s_config, &s_color);
}

/////////////////////
// Long press menus

static void prv_push_picker(const LauncherOptions *app);

static const char *prv_options_label(uint16_t index, void *context) {
  const LauncherOptions *options = context;
  const int8_t item = options->items[index];
  switch (item) {
    case OptionMove:
      return (options->folder >= 0) ? pbl_i18n_noop("Move folder") : pbl_i18n_noop("Move app");
    case OptionMoveToFolder:
      return pbl_i18n_noop("Move to folder");
    case OptionRemoveFromFolder:
      return pbl_i18n_noop("Remove from folder");
    case OptionNewFolder:
      return pbl_i18n_noop("New folder");
    case OptionRenameFolder:
      return pbl_i18n_noop("Rename folder");
    case OptionFolderColor:
      return pbl_i18n_noop("Folder color");
    case OptionChangeWatchface:
      return pbl_i18n_noop("Change watchface");
    case OptionKeepInstalled:
      return pbl_i18n_noop("Keep app installed");
    default:
      return options->store->folders[item].name;
  }
}

//! The apps of the firmware never leave, so there is nothing to choose
static bool prv_option_is_disabled(uint16_t index, void *context) {
  const LauncherOptions *options = context;
  return options->items[index] == OptionKeepInstalled &&
         !app_install_id_from_app_db(options->app_id);
}

static const char *prv_options_value(uint16_t index, void *context) {
  const LauncherOptions *options = context;
  if (options->items[index] != OptionKeepInstalled) {
    return nullptr;
  }
  if (prv_option_is_disabled(index, context)) {
    return pbl_i18n_noop("Native app");
  }
  return kept_apps_contains((const Uuid *)options->uuid) ? pbl_i18n_noop("On")
                                                         : pbl_i18n_noop("Off");
}

static void prv_toggle_kept(const LauncherOptions *options) {
  const Uuid *uuid = (const Uuid *)options->uuid;
  kept_apps_set(uuid, !kept_apps_contains(uuid));
  prv_refresh(app_state_get_user_data());
}

//! Move the app to a folder, or out of its folder with -1
static bool prv_move_app(const LauncherOptions *options, int folder) {
  const bool moved = folder_store_move_app(options->store, options->uuid, folder);
  folder_store_service_save(options->store);
  prv_refresh(app_state_get_user_data());
  return moved;
}

static void prv_move_to_new_folder(const LauncherOptions *options) {
  const int folder = prv_create_new_folder(options->store);
  if (folder < 0) {
    return;
  }
  if (prv_move_app(options, folder)) {
    prv_open_rename(options->store, folder);
  } else {
    folder_store_delete(options->store, folder);
  }
}

static bool prv_options_select(uint16_t index, void *context) {
  LauncherOptions *options = context;
  const int8_t item = options->items[index];
  switch (item) {
    case OptionMove:
      // The other orders have no places to choose
      prv_set_order(app_state_get_user_data(), MenuOrderCustom);
      prv_start_move(app_state_get_user_data());
      break;
    case OptionMoveToFolder:
      prv_push_picker(options);
      break;
    case OptionRemoveFromFolder:
      prv_move_app(options, -1);
      break;
    case OptionNewFolder:
      prv_move_to_new_folder(options);
      break;
    case OptionRenameFolder:
      prv_open_rename(options->store, options->folder);
      break;
    case OptionFolderColor:
      prv_open_colors(options->store, options->folder);
      break;
    case OptionChangeWatchface:
      // The Watchfaces app is the list to choose from
      app_manager_put_launch_app_event(&(AppLaunchEventConfig){
        .id = options->app_id,
        .common.reason = APP_LAUNCH_USER,
        .common.button = BUTTON_ID_SELECT,
      });
      break;
    case OptionKeepInstalled:
      prv_toggle_kept(options);
      break;
    default:
      prv_move_app(options, item);
      break;
  }
  return true;
}

static GColor prv_options_accent([[maybe_unused]] uint16_t index, void *context) {
  const LauncherOptions *options = context;
  const int8_t item = options->items[index];
  const int folder = (item >= 0) ? item : options->folder;
  return (folder >= 0) ? (GColor){.argb = options->store->folders[folder].color} : GColorClear;
}

static void prv_options_closed(void *context) {
  app_free(context);
}

static bool prv_option_is_name(uint16_t index, void *context) {
  // Of a folder to move the app to
  return ((const LauncherOptions *)context)->items[index] >= 0;
}

//! For an app or a folder
static const PopupMenuConfig s_options_config = {
  .get_label = prv_options_label,
  .title_is_name = true,
  .get_value = prv_options_value,
  .is_disabled = prv_option_is_disabled,
  .select = prv_options_select,
  .closed = prv_options_closed,
  .get_accent = prv_options_accent,
};

static const PopupMenuConfig s_picker_config = {
  .get_label = prv_options_label,
  .is_name = prv_option_is_name,
  .select = prv_options_select,
  .closed = prv_options_closed,
  .get_accent = prv_options_accent,
};

static void prv_add_option(LauncherOptions *options, int8_t item) {
  options->items[options->num_items++] = item;
}

//! Offer to move the selected row, if there is another place for it
static void prv_add_move_option(LauncherOptions *options) {
  const LauncherMenuRows *rows = prv_top_menu(app_state_get_user_data())->rows;
  if (rows->count - rows->num_fixed > 1) {
    prv_add_option(options, OptionMove);
  }
}

//! The folders to move an app to
static void prv_push_picker(const LauncherOptions *app) {
  LauncherOptions *options = app_zalloc_check(sizeof(*options));
  options->store = app->store;
  options->folder = -1;
  memcpy(options->uuid, app->uuid, sizeof(options->uuid));
  const int current = folder_store_app_folder(options->store, options->uuid);
  size_t num_folders = 0;
  for (int8_t i = 0; i < MENU_MAX_FOLDERS; i++) {
    if (options->store->folders[i].used) {
      num_folders++;
      if (i != current) {
        prv_add_option(options, i);
      }
    }
  }
  if (num_folders < MENU_MAX_FOLDERS) {
    prv_add_option(options, OptionNewFolder);
  }
  popup_menu_push(pbl_i18n_noop("Move to folder"), folder_icon_create(), options->num_items,
                  &s_picker_config, options);
}

static KinoReel *prv_create_app_icon(const AppMenuNode *app) {
  return (app->icon_resource_id != 0)
             ? kino_reel_create_with_resource_system(app->app_num, app->icon_resource_id)
             : nullptr;
}

static void prv_push_app_options(FolderStore *store, const AppMenuNode *app) {
  LauncherOptions *options = app_zalloc_check(sizeof(*options));
  options->store = store;
  options->folder = -1;
  options->app_id = app->install_id;
  memcpy(options->uuid, &app->uuid, sizeof(options->uuid));
  if (uuid_equal(&app->uuid, &s_watchfaces_app_uuid)) {
    prv_add_option(options, OptionChangeWatchface);
  } else {
    prv_add_move_option(options);
    prv_add_option(options, OptionMoveToFolder);
    if (folder_store_app_folder(store, options->uuid) >= 0) {
      prv_add_option(options, OptionRemoveFromFolder);
    }
  }
  prv_add_option(options, OptionKeepInstalled);
  popup_menu_push(app->name, prv_create_app_icon(app), options->num_items, &s_options_config,
                  options);
}

static void prv_push_folder_options(FolderStore *store, int8_t folder) {
  LauncherOptions *options = app_zalloc_check(sizeof(*options));
  options->store = store;
  options->folder = folder;
  prv_add_move_option(options);
  prv_add_option(options, OptionRenameFolder);
  if (PBL_IF_COLOR_ELSE(true, false)) {
    prv_add_option(options, OptionFolderColor);
  }
  popup_menu_push(store->folders[folder].name, folder_icon_create(), options->num_items,
                  &s_options_config, options);
}

static void prv_open_app_options(uint16_t list_index, void *context) {
  const LauncherRowsContext *rc = context;
  AppMenuNode *node = (AppMenuNode *)list_get_at((ListNode *)rc->data_source->list, list_index);
  if (!node) {
    return;
  }
  prv_push_app_options(rc->store, node);
}

static void prv_open_folder_options(uint16_t folder_index, void *context) {
  const LauncherRowsContext *rc = context;
  prv_push_folder_options(rc->store, (int8_t)folder_index);
}

/////////////////////
// Folder windows

static void prv_folder_back([[maybe_unused]] ClickRecognizerRef recognizer,
                            [[maybe_unused]] void *context) {
  LauncherAppWindowData *data = app_state_get_user_data();
  if (!prv_end_move(data)) {
    app_window_stack_remove(&data->folder_window->window, true /* animated */);
  }
}

static void prv_folder_click_config(void *context) {
  LauncherAppWindowData *data = app_state_get_user_data();
  data->folder_window->list_click_config(context);
  window_single_click_subscribe(BUTTON_ID_BACK, prv_folder_back);
}

static void prv_folder_row_held(void *context, GPoint point, bool held) {
  launcher_menu_layer_set_held(context, point, held);
}

static void prv_folder_window_load(Window *window) {
  LauncherFolderWindowData *data = window_get_user_data(window);
  prv_build_folder_rows(data);

  const MenuFolder *folder = &data->rows_context.store->folders[data->folder_index];
  const GColor color = (GColor){.argb = folder->color};
  Layer *root = window_get_root_layer(window);
  PopupFrame *popup = &data->frame;
  popup_frame_init(popup, &root->bounds, POPUP_FRAME_HEADER_H, folder->name, folder_icon_create());
  popup_frame_set_header_in_front(popup);
  popup_frame_set_accent(popup, color);
  layer_add_child(root, &popup->back);

  const GRect content = popup_frame_get_list_frame(popup);
  const GRect box = popup_frame_get_box(popup);
  LauncherMenuLayer *menu = &data->launcher_menu_layer;
  launcher_menu_layer_init_in_popup(menu, data->rows_context.data_source, &content, &box);
  launcher_menu_layer_set_rows(menu, &data->menu_rows);
  launcher_menu_layer_set_highlight(menu, color);
  launcher_menu_layer_set_click_config_onto_window(menu, window);
  data->list_click_config = window_get_click_config_provider(window);
  window_set_click_config_provider_with_context(window, prv_folder_click_config,
                                                window_get_click_config_context(window));
  layer_add_child(root, launcher_menu_layer_get_layer(menu));

  layer_add_child(root, &popup->front);
  popup_frame_attach_list(popup, &menu->menu_layer, root, prv_folder_row_held, menu);
}

static void prv_folder_window_unload(Window *window) {
  LauncherFolderWindowData *data = window_get_user_data(window);
  prv_end_move(app_state_get_user_data());
  popup_frame_deinit(&data->frame);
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
    .app_options = prv_open_app_options,
    .move_row = prv_folder_move_row,
    .move_done = prv_move_done,
    .context = &data->rows_context,
  };
  LauncherAppWindowData *launcher = app_state_get_user_data();
  launcher->folder_window = data;

  Window *window = &data->window;
  window_init(window, WINDOW_NAME("Launcher Folder"));
  window_set_user_data(window, data);
  window_set_window_handlers(window, &(WindowHandlers){
                                       .load = prv_folder_window_load,
                                       .unload = prv_folder_window_unload,
                                     });
  app_window_stack_push(window, true /* animated */);

  const Uuid uuid = prv_folder_uuid(folder_index);
  launch_history_record(&uuid);
  launcher->folder_was_opened = true;
}

/////////////////////
// Buttons

//! Back, which first ends the move of a row
static void prv_open_control_center([[maybe_unused]] void *context) {
  if (prv_end_move(app_state_get_user_data())) {
    return;
  }
#ifdef CONFIG_SHELL_SDK
  // It has no control center
  app_window_stack_pop(true /* animated */);
#else
  app_manager_put_launch_app_event(&(AppLaunchEventConfig){
    .id = APP_ID_CONTROL_CENTER,
    .common.reason = APP_LAUNCH_USER,
    .common.args = EDGE_SWIPE_LAUNCH_ARGS,
  });
#endif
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

static void prv_recents_long_select([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  RecentsLayer *recents = context;
  graphics_input_haptic(GraphicsHaptic_TouchTick);
  recents_layer_open_options(recents, recents->selected);
}

static void prv_recents_select_down([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  RecentsLayer *recents = context;
  recents->held_card = recents->selected;
  hold_effect_start(&recents->hold, &recents->layer);
}

static void prv_recents_select_up([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  hold_effect_release(&((RecentsLayer *)context)->hold);
}

static void prv_recents_click_config([[maybe_unused]] void *context) {
  window_single_click_subscribe(BUTTON_ID_UP, prv_recents_up);
  window_single_click_subscribe(BUTTON_ID_DOWN, prv_recents_down);
  window_single_click_subscribe(BUTTON_ID_SELECT, prv_recents_select);
  window_long_click_subscribe(BUTTON_ID_SELECT, 0, prv_recents_long_select, nullptr);
  window_raw_click_subscribe(BUTTON_ID_SELECT, prv_recents_select_down, prv_recents_select_up,
                             context);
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

static const char *prv_card_options_label([[maybe_unused]] uint16_t index,
                                          [[maybe_unused]] void *context) {
  return pbl_i18n_noop("Remove from recent apps");
}

static bool prv_card_options_select([[maybe_unused]] uint16_t index, void *context) {
  LauncherAppWindowData *data = app_state_get_user_data();
  recents_layer_remove(&data->recents, (AppInstallId)(intptr_t)context);
  return true;
}

static void prv_open_card_options(uint8_t card_index, void *context) {
  static const PopupMenuConfig s_config = {
    .get_label = prv_card_options_label,
    .title_is_name = true,
    .select = prv_card_options_select,
  };
  LauncherAppWindowData *data = context;
  const RecentCard *card = &data->recents.cards[card_index];
  KinoReel *icon = nullptr;
  for (ListNode *node = (ListNode *)data->app_menu_data_source.list; node;
       node = list_get_next(node)) {
    const AppMenuNode *app = (const AppMenuNode *)node;
    if (app->install_id == card->id) {
      icon = prv_create_app_icon(app);
      break;
    }
  }
  popup_menu_push(card->name, icon, 1, &s_config, (void *)(intptr_t)card->id);
}

static void prv_selection_changed(uint16_t row, [[maybe_unused]] void *context) {
  LauncherAppWindowData *data = app_state_get_user_data();
  launcher_menu_layer_set_highlight(&data->launcher_menu_layer, prv_row_color(data, row));
  recents_layer_set_menu_at_top(&data->recents, row <= FIRST_APP_ROW);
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
    .app_options = prv_open_app_options,
    .folder_options = prv_open_folder_options,
    .draw_button = prv_draw_order,
    .press_button = prv_next_order,
    .get_page = prv_get_page,
    .change_page = prv_change_page,
    .page_slid = prv_page_slid,
    .get_launch_id = prv_get_launch_id,
    .up_at_top = prv_open_recents,
    .selection_changed = prv_selection_changed,
    .move_row = prv_root_move_row,
    .move_done = prv_move_done,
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

  // The launcher always opens on its first app, with the recent apps above it
  RecentsLayer *recents = &data->recents;
  recents_layer_init(recents, launcher_menu_layer, data_source,
                     shell_prefs_get_recent_apps_count() == 0);
  recents->open_changed = prv_recents_open_changed;
  recents->back = prv_open_control_center;
  recents->card_options = prv_open_card_options;
  recents->context = data;
  layer_add_child(window_root_layer, &recents->layer);
  title_box_init(&data->order_box, window_root_layer);
  launcher_menu_layer_select_row(launcher_menu_layer, FIRST_APP_ROW);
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

// Not over the popups and the keyboard, which would be lost
static void prv_window_appear(Window *window) {
  LauncherAppWindowData *data = window_get_user_data(window);
  if (data->folder_was_opened && data->store.menu_order == MenuOrderRecent) {
    // Out of sight, so before the folder leaves the display
    const LauncherRow selected = prv_get_selected(&data->launcher_menu_layer);
    prv_build_root_rows(data);
    launcher_menu_layer_reload_data(&data->launcher_menu_layer);
    prv_select(&data->launcher_menu_layer, selected);
  }
  data->folder_was_opened = false;
  edge_swipe_set_app_allowed(!data->launcher_menu_layer.moving);
}

static void prv_window_disappear([[maybe_unused]] Window *window) {
  edge_swipe_set_app_allowed(false);
}

static void prv_window_unload(Window *window) {
  LauncherAppWindowData *data = window_get_user_data(window);
  prv_end_move(data);
  launcher_menu_layer_end_slide(&data->launcher_menu_layer);

  // Capture the vertical range of the selection rectangle for compositor transition animations
  GRangeVertical launcher_selection_vertical_range;
  launcher_menu_layer_get_selection_vertical_range(&data->launcher_menu_layer,
                                                   &launcher_selection_vertical_range);

  const GColor row_color = prv_row_color(data, prv_selected_row(data));

  // Save the draw state for the transition to the next app
  s_launcher_app_persisted_data = (LauncherAppPersistedData){
    .draw_state.selection_vertical_range = launcher_selection_vertical_range,
    .draw_state.selection_background_color =
        gcolor_is_transparent(row_color) ? shell_prefs_get_theme_highlight_color() : row_color,
  };

  pbl_wire_unsubscribe(&data->pref_change_subscriber);
  app_focus_service_unsubscribe();
  tick_timer_service_unsubscribe();
  title_box_deinit(&data->order_box);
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
                                       .appear = prv_window_appear,
                                       .disappear = prv_window_disappear,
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
    .name = pbl_i18n_noop("App Launcher"),
  };
  return (const PebbleProcessMd *)&s_launcher_menu_app_info;
}

const LauncherDrawState *launcher_app_get_draw_state(void) {
  return &s_launcher_app_persisted_data.draw_state;
}
