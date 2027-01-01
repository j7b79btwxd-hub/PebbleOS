/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stdint.h>

#include <pebble/applib/graphics/gtypes.h>
#include <pebble/graphics/ui/layer.h>
#include <pebble/graphics/ui/window.h>
#include <pebble/shell/prefs.h>

typedef enum {
  SettingsMenuItemBluetooth = 0,
  SettingsMenuItemNotifications,
#ifdef CONFIG_HAPTICS
  SettingsMenuItemVibrations,
#endif
  SettingsMenuItemModes,
  SettingsMenuItemTimeline,
  SettingsMenuItemQuickLaunch,
  SettingsMenuItemDateTime,
  SettingsMenuItemDisplay,
  SettingsMenuItemHealth,
  SettingsMenuItemThemes,
  SettingsMenuItemActivity,
#ifdef CONFIG_SERVICE_LOCK
  SettingsMenuItemPasscode,
#endif
#ifdef CONFIG_SETTINGS_EXPERIMENTAL
  SettingsMenuItemExperimental,
#endif
  SettingsMenuItemSystem,
  SettingsMenuItem_Count,
  SettingsMenuItem_Invalid
} SettingsMenuItem;

struct SettingsCallbacks;
typedef struct SettingsCallbacks SettingsCallbacks;

typedef void (*SettingsDeinit)(SettingsCallbacks *context);
typedef uint16_t (*SettingsGetInitialSelection)(SettingsCallbacks *context);
typedef void (*SettingsSelectionChangedCallback)(SettingsCallbacks *context, uint16_t new_row,
                                                 uint16_t old_row);
typedef void (*SettingsSelectionWillChangeCallback)(SettingsCallbacks *context, uint16_t *new_row,
                                                    uint16_t old_row);
typedef void (*SettingsSelectClickCallback)(SettingsCallbacks *context, uint16_t row);
typedef void (*SettingsDrawRowCallback)(SettingsCallbacks *context, GContext *ctx,
                                        const Layer *cell_layer, uint16_t row, bool selected);
typedef uint16_t (*SettingsNumRowsCallback)(SettingsCallbacks *context);
typedef int16_t (*SettingsRowHeightCallback)(SettingsCallbacks *context, uint16_t row,
                                             bool is_selected);
//! @return The title of the group that starts with a row, "" for only a line, or NULL
typedef const char *(*SettingsGetHeaderCallback)(SettingsCallbacks *context, uint16_t row);
typedef void (*SettingsExpandCallback)(SettingsCallbacks *context);
typedef void (*SettingsAppearCallback)(SettingsCallbacks *context);
typedef void (*SettingsHideCallback)(SettingsCallbacks *context);

struct SettingsCallbacks {
  SettingsDeinit deinit;
  SettingsDrawRowCallback draw_row;
  SettingsGetInitialSelection get_initial_selection;
  SettingsSelectionChangedCallback selection_changed;
  SettingsSelectionWillChangeCallback selection_will_change;
  SettingsSelectClickCallback select_click;
  SettingsNumRowsCallback num_rows;
  SettingsRowHeightCallback row_height;
  SettingsGetHeaderCallback get_header;
  SettingsExpandCallback expand;
  SettingsAppearCallback appear;
  SettingsHideCallback hide;
};

typedef Window *(*SettingsInitFunction)(void);

typedef struct {
  const char *name;
  SettingsInitFunction init;
} SettingsModuleMetadata;

typedef const SettingsModuleMetadata *(*SettingsModuleGetMetadata)(void);

void settings_menu_mark_dirty(SettingsMenuItem category);
void settings_menu_reload_data(SettingsMenuItem category);
int16_t settings_menu_get_selected_row(SettingsMenuItem category);

const SettingsModuleMetadata *settings_menu_get_submodule_info(SettingsMenuItem category);
void settings_menu_push(SettingsMenuItem category);

//! Launch arguments, with APP_LAUNCH_SYSTEM, that open Settings at the page of a mode
#define SETTINGS_LAUNCH_ARGS_MODE(mode) ((const void *)(uintptr_t)((mode) + 1))

//! Open the page with the given row selected, if it has that row
void settings_menu_push_at_row(SettingsMenuItem category, uint16_t row);
