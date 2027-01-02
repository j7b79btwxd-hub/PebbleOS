/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <pebble/applib/app_timer.h>
#include <pebble/applib/preferred_content_size.h>
#include <pebble/apps/system/launcher/default/app_glance_service.h>
#include <pebble/graphics/animation/animation.h>
#include <pebble/graphics/ui/window.h>
#include <pebble/process_management/app_menu_data_source.h>
#include <pebble/shell/system_theme_style.h>
#include <pebble/ui/hold_effect.h>

typedef SystemThemeLauncherStyle LauncherMenuLayerStyle;

typedef enum LauncherRowKind {
  LauncherRowApp,
  LauncherRowFolder,
  LauncherRowButton, //!< something else, that the owner of the rows draws
} LauncherRowKind;

//! One row of the launcher list
typedef struct LauncherRow {
  LauncherRowKind kind;
  //! The index of a folder, or of an app in the data source's list. The owner's for a button.
  uint16_t index;
  //! An app that is never removed to make room, which gets a pin
  bool kept;
} LauncherRow;

//! Height of a button row, selected or not
#define LAUNCHER_BUTTON_ROW_H 30

//! Rows that replace the plain app list, so the launcher can show folders
typedef struct LauncherMenuRows {
  const LauncherRow *rows;
  uint16_t count;
  //! Draw a folder row
  void (*draw_folder)(GContext *ctx, const GRect *frame, bool is_highlighted, int16_t round_inset,
                      uint16_t folder_index, void *context);
  //! Open a folder when its row is selected
  void (*open_folder)(uint16_t folder_index, void *context);
  //! Draw a button row
  void (*draw_button)(GContext *ctx, const GRect *frame, uint16_t index, void *context);
  //! A button row was selected, or tapped
  void (*press_button)(void *context);
  //! Optional. The rows on the next page, or the previous one. There are as many as on this one,
  //! and they stay valid until the page changes.
  const LauncherRow *(*get_page)(bool next, void *context);
  //! The rows of that page are on show now
  void (*change_page)(bool next, void *context);
  //! The finger let go of a slide to that page, which goes on by itself
  void (*page_slid)(bool next, void *context);
  //! Optional. What to launch for an app row, if not the app itself
  AppInstallId (*get_launch_id)(const AppMenuNode *node, void *context);
  //! Long press Select on an app row; list_index is the app's index in the data source's list
  void (*app_options)(uint16_t list_index, void *context);
  //! Long press Select on a folder row
  void (*folder_options)(uint16_t folder_index, void *context);
  //! Up on the first row, or the list pulled down from there
  //! @return False to leave the press to the list
  bool (*up_at_top)(void *context);
  //! Optional. Another row gets selected
  void (*selection_changed)(uint16_t row, void *context);
  //! The row being moved goes to another place, and the ones in between shift
  void (*move_row)(uint16_t from, uint16_t to, void *context);
  //! Select, or a tap on the row, while it is being moved
  void (*move_done)(void *context);
  //! How many rows at the top cannot be moved
  uint16_t num_fixed;
  void *context;
} LauncherMenuRows;

typedef struct LauncherMenuLayer {
  Layer container_layer;
  MenuLayer menu_layer;
#if PBL_ROUND
  Layer up_arrow_layer;
  Layer down_arrow_layer;
#endif
  PreferredContentSize content_size;
  AppMenuDataSource *data_source;
  LauncherAppGlanceService glance_service;
  bool selection_animations_enabled;
  AppInstallId app_to_launch_after_next_render;
  //! Optional folder rows; when NULL the list is the data source's apps
  const LauncherMenuRows *rows;
  //! Draw the selected row like the others, as something else has the focus
  bool selection_hidden;
  //! How far down the list rests, as opposed to being moved away
  int16_t resting_offset;
  //! What the rows are cut to: the display, or the box of a popup
  GRect box;
  bool in_popup;
  //! The selected row follows the selection, and all the rows jiggle
  bool moving;
  uint16_t moving_row;
  uint8_t jiggle_step;
  AppTimer *jiggle_timer;
  //! Of the menu layer, for after the move
  bool tap_select_only;
  HoldEffect hold;
  //! The highlight of the held row, where it grows past the ends of the list
  Layer hold_layer;
  uint16_t held_row;
  bool held_by_button;
  int16_t held_y;
  int16_t held_h;
  //! How far the rows are slid to the side, with the ones of another page next to them
  int16_t page_x;
  int16_t page_from;
  int16_t page_to; //!< not 0 once the page is about to change
  const LauncherRow *page_rows;
  bool page_is_next;
  Animation *page_animation;
} LauncherMenuLayer;

typedef struct LauncherMenuLayerSelectionState {
  int16_t scroll_offset_y;
  uint16_t row_index;
  //! Content size the scroll offset was captured with
  PreferredContentSize content_size;
} LauncherMenuLayerSelectionState;

//! @return The style for the user's preferred content size
const LauncherMenuLayerStyle *launcher_menu_layer_get_style(void);

void launcher_menu_layer_init(LauncherMenuLayer *launcher_menu_layer,
                              AppMenuDataSource *data_source);

//! Initialize the list for a popup.
//! @param frame Where the rows are
//! @param box The box of the popup, which is a circle on a round display
void launcher_menu_layer_init_in_popup(LauncherMenuLayer *launcher_menu_layer,
                                       AppMenuDataSource *data_source, const GRect *frame,
                                       const GRect *box);

//! Slide to the next page
void launcher_menu_layer_next_page(LauncherMenuLayer *launcher_menu_layer);

//! Get to the end of a slide at once
void launcher_menu_layer_end_slide(LauncherMenuLayer *launcher_menu_layer);

// What the menu does with touches, for what takes them in its place
void launcher_menu_layer_touch_tap(LauncherMenuLayer *launcher_menu_layer, GPoint point);
void launcher_menu_layer_touch_long_press(LauncherMenuLayer *launcher_menu_layer, GPoint point);
bool launcher_menu_layer_slide_can_start(LauncherMenuLayer *launcher_menu_layer, GPoint point);
void launcher_menu_layer_slide_update(LauncherMenuLayer *launcher_menu_layer, int16_t delta_x);
void launcher_menu_layer_slide_end(LauncherMenuLayer *launcher_menu_layer, int16_t delta_x,
                                   int16_t velocity_x);

//! Have the menu handle the touches on it, instead of what took them
void launcher_menu_layer_take_touches(LauncherMenuLayer *launcher_menu_layer);

//! @return How far the highlight of the held row goes over the ones next to it
int16_t launcher_menu_layer_get_hold_growth(const LauncherMenuLayer *launcher_menu_layer,
                                            GColor *color_out);

//! Show that a row is held down, or not anymore
void launcher_menu_layer_set_held(LauncherMenuLayer *launcher_menu_layer, GPoint point, bool held);

Layer *launcher_menu_layer_get_layer(LauncherMenuLayer *launcher_menu_layer);

void launcher_menu_layer_set_click_config_onto_window(LauncherMenuLayer *launcher_menu_layer,
                                                      Window *window);

//! Move the selected row with the selection, or stop doing so
void launcher_menu_layer_set_moving(LauncherMenuLayer *launcher_menu_layer, bool moving);

void launcher_menu_layer_reload_data(LauncherMenuLayer *launcher_menu_layer);

//! Select a row right away
void launcher_menu_layer_select_row(LauncherMenuLayer *launcher_menu_layer, uint16_t row);

//! Color of the selected row, or GColorClear for the accent color
void launcher_menu_layer_set_highlight(LauncherMenuLayer *launcher_menu_layer, GColor color);

//! Show folder rows instead of the plain app list. Pass NULL to go back to the app list.
void launcher_menu_layer_set_rows(LauncherMenuLayer *launcher_menu_layer,
                                  const LauncherMenuRows *rows);

//! Re-initialize the launcher menu layer if the user's preferred content size changed since it was
//! initialized, keeping the current selection.
void launcher_menu_layer_update_content_size(LauncherMenuLayer *launcher_menu_layer);

void launcher_menu_layer_set_selection_state(LauncherMenuLayer *launcher_menu_layer,
                                             const LauncherMenuLayerSelectionState *new_state);

void launcher_menu_layer_get_selection_state(const LauncherMenuLayer *launcher_menu_layer,
                                             LauncherMenuLayerSelectionState *state_out);

void launcher_menu_layer_get_selection_vertical_range(const LauncherMenuLayer *launcher_menu_layer,
                                                      GRangeVertical *vertical_range_out);

void launcher_menu_layer_set_selection_animations_enabled(LauncherMenuLayer *launcher_menu_layer,
                                                          bool enabled);

void launcher_menu_layer_deinit(LauncherMenuLayer *launcher_menu_layer);
