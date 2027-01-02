/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "menu_layer.h"

#include <pbl/kernel/assert.h>
#include <pbl/kernel/compiler.h>
#include <pbl/util/math.h>
#include <pbl/util/misc.h>
#include <pbl/util/size.h>
#include <pbl/util/testing.h>

#include <pebble/applib/app_timer.h>
#include <pebble/applib/graphics/gtypes.h>
#include <pebble/apps/system/launcher/default/app_glance_service.h>
#include <pebble/apps/system/launcher/default/menu_layer.h>
#include <pebble/graphics/ui/content_indicator.h>
#include <pebble/graphics/ui/input.h>
#include <pebble/graphics/ui/menu_layer_private.h>
#include <pebble/process_management/app_manager.h>
#include <pebble/process_management/process_manager.h>
#include <pebble/shell/prefs.h>
#include <pebble/shell/system_theme.h>
#include <pebble/ui/app_window_stack.h>
#include <resource/resource_ids.auto.h>

#define LAUNCHER_MENU_LAYER_CONTENT_INDICATOR_LAYER_HEIGHT (32)
//! How far the highlight of a held row grows, on both sides
#define HOLD_GROW                            10
#define LAUNCHER_MENU_LAYER_GENERIC_APP_ICON (RESOURCE_ID_MENU_LAYER_GENERIC_WATCHAPP_ICON)
#define JIGGLE_INTERVAL_MS                   70
#define PAGE_ANIMATION_MS                    220
//! Time that a slide goes on at the speed of the finger that let go
#define PAGE_FLING_MS 120

////////////////////////
// Styles

const LauncherMenuLayerStyle *launcher_menu_layer_get_style(void) {
  return &system_theme_get_style()->launcher;
}

#if PBL_ROUND
static int prv_num_unfocused_rows_per_side(const LauncherMenuLayerStyle *style) {
  return (PBL_DISPLAY_HEIGHT - style->focused_cell_height) / (2 * style->unfocused_cell_height);
}
#endif

////////////////////////////
// Misc. callbacks/helpers

static void prv_launch_app_cb(void *data) {
  const AppInstallId app_install_id_to_launch = (AppInstallId)(intptr_t)data;
  app_manager_put_launch_app_event(&(AppLaunchEventConfig){
    .id = app_install_id_to_launch,
    .common.reason = APP_LAUNCH_USER,
    .common.button = BUTTON_ID_SELECT,
  });
}

static void prv_launcher_menu_layer_mark_dirty(LauncherMenuLayer *launcher_menu_layer) {
  if (launcher_menu_layer) {
    layer_mark_dirty(menu_layer_get_layer(&launcher_menu_layer->menu_layer));
  }
}

//////////////////////////////////////
// LauncherAppGlanceService handlers

static void prv_glance_changed(void *context) {
  LauncherMenuLayer *launcher_menu_layer = context;
  prv_launcher_menu_layer_mark_dirty(launcher_menu_layer);
}

////////////////////////
// MenuLayer callbacks

static bool prv_row_is(const LauncherMenuLayer *launcher_menu_layer, uint16_t row,
                       LauncherRowKind kind) {
  const LauncherMenuRows *rows = launcher_menu_layer->rows;
  return rows && row < rows->count && rows->rows[row].kind == kind;
}

//! @return The owner of the rows can move this one
static bool prv_can_move(const LauncherMenuRows *rows, uint16_t row) {
  return row >= rows->num_fixed && row < rows->count;
}

//! @return The app node of a row, or NULL if it is not an app
static AppMenuNode *prv_get_node(AppMenuDataSource *data_source, const LauncherRow *row) {
  if (row->kind != LauncherRowApp) {
    return nullptr;
  }
  // Loads the list if needed; the rows index the list directly
  app_menu_data_source_get_count(data_source);
  return (AppMenuNode *)list_get_at((ListNode *)data_source->list, row->index);
}

//! @return The app node for a row, or NULL if it is not an app
static AppMenuNode *prv_node_for_row(LauncherMenuLayer *launcher_menu_layer, uint16_t row) {
  AppMenuDataSource *data_source = launcher_menu_layer->data_source;
  if (!data_source) {
    return nullptr;
  }
  const LauncherMenuRows *rows = launcher_menu_layer->rows;
  if (!rows) {
    return app_menu_data_source_get_node_at_index(data_source, row);
  }
  return (row < rows->count) ? prv_get_node(data_source, &rows->rows[row]) : nullptr;
}

static void prv_open_options(void *context) {
  LauncherMenuLayer *launcher_menu_layer = context;
  const uint16_t row = launcher_menu_layer->held_row;
  const LauncherMenuRows *rows = launcher_menu_layer->rows;
  if (!rows) {
    return;
  }
  if (prv_row_is(launcher_menu_layer, row, LauncherRowFolder)) {
    if (rows->folder_options) {
      rows->folder_options(rows->rows[row].index, rows->context);
    }
    return;
  }
  if (!rows->app_options) {
    return;
  }
  if (!prv_node_for_row(launcher_menu_layer, row)) {
    return;
  }
  rows->app_options(rows->rows[row].index, rows->context);
}

//! @return The row has a long press menu now
static bool prv_can_hold(const LauncherMenuLayer *launcher_menu_layer, uint16_t row) {
  return !launcher_menu_layer->moving && !prv_row_is(launcher_menu_layer, row, LauncherRowButton);
}

static void prv_menu_layer_select_long(MenuLayer *menu_layer, MenuIndex *cell_index,
                                       void *context) {
  LauncherMenuLayer *launcher_menu_layer = context;
  if (!prv_can_hold(launcher_menu_layer, cell_index->row)) {
    return;
  }
  launcher_menu_layer_end_slide(launcher_menu_layer);
  launcher_menu_layer->held_row = cell_index->row;
  if (launcher_menu_layer->held_by_button) {
    // A touch already did it
    graphics_input_haptic(GraphicsHaptic_TouchTick);
  }
  hold_effect_fire(&launcher_menu_layer->hold, menu_layer_get_layer(menu_layer), prv_open_options,
                   launcher_menu_layer);
}

static void prv_menu_layer_select([[maybe_unused]] MenuLayer *menu_layer, MenuIndex *cell_index,
                                  void *context) {
  LauncherMenuLayer *launcher_menu_layer = context;
  hold_effect_stop(&launcher_menu_layer->hold);
  launcher_menu_layer_end_slide(launcher_menu_layer);
  if (launcher_menu_layer->moving) {
    launcher_menu_layer->rows->move_done(launcher_menu_layer->rows->context);
    return;
  }
  if (prv_row_is(launcher_menu_layer, cell_index->row, LauncherRowFolder)) {
    const LauncherMenuRows *rows = launcher_menu_layer->rows;
    if (rows->open_folder) {
      rows->open_folder(rows->rows[cell_index->row].index, rows->context);
    }
    return;
  }
  if (prv_row_is(launcher_menu_layer, cell_index->row, LauncherRowButton)) {
    launcher_menu_layer->rows->press_button(launcher_menu_layer->rows->context);
    return;
  }

  AppMenuDataSource *data_source = launcher_menu_layer->data_source;
  if (!data_source) {
    return;
  }

  Window *window = layer_get_window(launcher_menu_layer_get_layer(launcher_menu_layer));
  if (!window) {
    return;
  }
  // Disable all clicking on the window so the user can't scroll anymore
  window_set_click_config_provider(window, nullptr);

  // Capture what app we should launch - we'll actually launch it as part of an app task callback
  // we register in our .draw_row callback so that we don't launch the app until after we finish
  // rendering the last frame of the menu layer; we need to do this because some clients (like the
  // normal firmware app launcher) rely on the display reflecting the final state of the launcher
  // when we launch an app (e.g. for compositor transition animations)
  AppMenuNode *node = prv_node_for_row(launcher_menu_layer, cell_index->row);
  if (!node) {
    return;
  }
  const LauncherMenuRows *rows = launcher_menu_layer->rows;
  launcher_menu_layer->app_to_launch_after_next_render =
      (rows && rows->get_launch_id) ? rows->get_launch_id(node, rows->context) : node->install_id;

  // Now kick off a render of the last frame of the menu layer; note that any menu layer scroll or
  // selection animation has already been advanced to completion by the menu layer before it called
  // this select click handler
  prv_launcher_menu_layer_mark_dirty(launcher_menu_layer);
}

static uint16_t prv_menu_layer_get_num_rows([[maybe_unused]] MenuLayer *menu_layer,
                                            [[maybe_unused]] uint16_t section_index,
                                            void *context) {
  LauncherMenuLayer *launcher_menu_layer = context;
  if (launcher_menu_layer->rows) {
    return launcher_menu_layer->rows->count;
  }
  AppMenuDataSource *data_source = launcher_menu_layer->data_source;
  return data_source ? app_menu_data_source_get_count(data_source) : (uint16_t)0;
}

//! @return How far the round edge is from the side of the list, at a height on the screen
static int16_t prv_round_inset([[maybe_unused]] const LauncherMenuLayer *launcher_menu_layer,
                               [[maybe_unused]] int16_t screen_center_y) {
#if PBL_ROUND && PBL_DISPLAY_HEIGHT >= 200
  // For a circle: x = R - sqrt(R^2 - (y - R)^2)
  const GRect *box = &launcher_menu_layer->box;
  const int32_t radius = box->size.w / 2;
  const int32_t dy = screen_center_y - (box->origin.y + radius);
  // A row can be outside of the circle during scroll animations
  return (int16_t)(radius - integer_sqrt(PBL_MAX(0, radius * radius - dy * dy)));
#else
  return 0;
#endif
}

//! Shake the content of a row. Neighbors are out of step, and a row keeps its step when it moves.
static void prv_jiggle(const LauncherMenuLayer *launcher_menu_layer, GContext *ctx, uint16_t row) {
  static const GPoint s_steps[] = {{-1, 0}, {0, -1}, {1, 0}, {0, 1}};
  const uint16_t index = launcher_menu_layer->rows->rows[row].index;
  const GPoint step =
      s_steps[(launcher_menu_layer->jiggle_step + index * 3) % PBL_ARRAY_SIZE(s_steps)];
  const int16_t size = (row == launcher_menu_layer->moving_row) ? 2 : 1;
  ctx->draw_state.drawing_box.origin.x += step.x * size;
  ctx->draw_state.drawing_box.origin.y += step.y;
}

//! Highlight of a row that is held down without being selected
static GColor prv_held_color(void) {
  return system_theme_is_dark_mode() ? GColorDarkGray : GColorLightGray;
}

int16_t launcher_menu_layer_get_hold_growth(const LauncherMenuLayer *launcher_menu_layer,
                                            GColor *color_out) {
  const MenuLayer *menu_layer = &launcher_menu_layer->menu_layer;
  const bool selected = menu_layer->selection.index.row == launcher_menu_layer->held_row;
  *color_out = selected ? menu_layer->highlight_colors[MenuLayerColorBackground] : prv_held_color();
  return HOLD_GROW * launcher_menu_layer->hold.amount / 100;
}

//! The highlight of the held row grows below the content of the rows next to it
static void prv_draw_hold_in_row(const LauncherMenuLayer *launcher_menu_layer, GContext *ctx,
                                 const GRect *cell, uint16_t row) {
  GColor color;
  const int16_t grow = launcher_menu_layer_get_hold_growth(launcher_menu_layer, &color);
  const int distance = row - launcher_menu_layer->held_row;
  if (grow == 0 || PBL_ABS(distance) != 1) {
    return;
  }
  const int16_t y = (distance < 0) ? cell->size.h - grow : 0;
  graphics_context_set_fill_color(ctx, color);
  graphics_fill_rect(ctx, &GRect(0, y, cell->size.w, grow));
}

//! Where the held row has no row next to it, at the ends of the list
static void prv_draw_hold(Layer *layer, GContext *ctx) {
  const LauncherMenuLayer *launcher_menu_layer =
      PBL_CONTAINER_OF(layer, LauncherMenuLayer, hold_layer);
  GColor color;
  const int16_t grow = launcher_menu_layer_get_hold_growth(launcher_menu_layer, &color);
  if (grow == 0) {
    return;
  }
  MenuLayer *menu_layer = (MenuLayer *)&launcher_menu_layer->menu_layer;
  const int16_t top =
      launcher_menu_layer->held_y + scroll_layer_get_content_offset(&menu_layer->scroll_layer).y;
  const int16_t w = layer->bounds.size.w;
  graphics_context_set_fill_color(ctx, color);
  if (launcher_menu_layer->held_row == 0) {
    graphics_fill_rect(ctx, &GRect(0, top - grow, w, grow));
  }
  if (launcher_menu_layer->held_row + 1 ==
      prv_menu_layer_get_num_rows(menu_layer, 0, (void *)launcher_menu_layer)) {
    graphics_fill_rect(ctx, &GRect(0, top + launcher_menu_layer->held_h, w, grow));
  }
}

static GColor prv_get_pin_color(const LauncherMenuLayer *launcher_menu_layer, bool is_highlighted) {
  const GColor highlight =
      launcher_menu_layer->menu_layer.highlight_colors[MenuLayerColorBackground];
  // White does not show on yellow, green and cyan
  if (is_highlighted) {
    return (highlight.g == 3) ? GColorDarkGray : GColorWhite;
  }
  return system_theme_is_dark_mode() ? GColorLightGray : GColorDarkGray;
}

static void prv_draw_app(LauncherMenuLayer *launcher_menu_layer, GContext *ctx, const GRect *cell,
                         bool is_highlighted, int16_t inset, bool is_kept, AppMenuNode *node) {
  if (node) {
    launcher_app_glance_service_draw_glance_for_app_node(
        &launcher_menu_layer->glance_service, ctx, cell, is_highlighted, inset,
        is_kept ? prv_get_pin_color(launcher_menu_layer, is_highlighted) : GColorClear, node);
  }
}

//! @param x How far to the side the page of the row is
static void prv_draw_content(LauncherMenuLayer *launcher_menu_layer, GContext *ctx,
                             const GRect *cell, bool is_highlighted, int16_t inset,
                             const LauncherRow *row, int16_t x) {
  if (PBL_ABS(x) >= cell->size.w) {
    return;
  }
  const LauncherMenuRows *rows = launcher_menu_layer->rows;
  ctx->draw_state.drawing_box.origin.x += x;
  switch (row->kind) {
    case LauncherRowApp:
      prv_draw_app(launcher_menu_layer, ctx, cell, is_highlighted, inset, row->kept,
                   prv_get_node(launcher_menu_layer->data_source, row));
      break;
    case LauncherRowFolder:
      if (rows->draw_folder) {
        rows->draw_folder(ctx, cell, is_highlighted, inset, row->index, rows->context);
      }
      break;
    case LauncherRowButton:
      rows->draw_button(ctx, cell, row->index, rows->context);
      break;
  }
  ctx->draw_state.drawing_box.origin.x -= x;
}

static void prv_menu_layer_draw_row(GContext *ctx, const Layer *cell_layer, MenuIndex *cell_index,
                                    void *context) {
  LauncherMenuLayer *launcher_menu_layer = context;
  AppMenuDataSource *data_source = launcher_menu_layer->data_source;
  if (!data_source) {
    return;
  }

  const GRect *cell_layer_bounds = &cell_layer->bounds;
  const bool is_highlighted =
      menu_cell_layer_is_highlighted(cell_layer) && !launcher_menu_layer->selection_hidden;

  prv_draw_hold_in_row(launcher_menu_layer, ctx, cell_layer_bounds, cell_index->row);
  if (cell_index->row == launcher_menu_layer->held_row) {
    launcher_menu_layer->held_y = cell_layer->frame.origin.y;
    launcher_menu_layer->held_h = cell_layer->frame.size.h;
  }
  if (cell_index->row == launcher_menu_layer->held_row && launcher_menu_layer->hold.amount > 0 &&
      !is_highlighted) {
    graphics_context_set_fill_color(ctx, prv_held_color());
    graphics_fill_rect(ctx, cell_layer_bounds);
  }

  // Get global frame for continuous arc effect during scroll animations
  // Include the animation offset for smooth animation during center-focused scroll
  GRect global_frame;
  layer_get_global_frame((Layer *)cell_layer, &global_frame);
  const int16_t animation_offset =
      launcher_menu_layer->menu_layer.animation.cell_content_origin_offset_y;
  // The whole list moves down for the recent apps: its rows keep the layout they have in place
  const int16_t list_offset =
      launcher_menu_layer->container_layer.frame.origin.y - launcher_menu_layer->resting_offset;
  const int16_t screen_center_y =
      global_frame.origin.y - list_offset + animation_offset + (global_frame.size.h / 2);
  const int16_t inset = prv_round_inset(launcher_menu_layer, screen_center_y);

  if (launcher_menu_layer->moving && prv_can_move(launcher_menu_layer->rows, cell_index->row)) {
    // The menu layer resets the drawing state after each row
    prv_jiggle(launcher_menu_layer, ctx, cell_index->row);
  }

  const LauncherMenuRows *rows = launcher_menu_layer->rows;
  if (rows) {
    const int16_t page_x = launcher_menu_layer->page_x;
    prv_draw_content(launcher_menu_layer, ctx, cell_layer_bounds, is_highlighted, inset,
                     &rows->rows[cell_index->row], page_x);
    if (launcher_menu_layer->page_rows) {
      const int16_t w = cell_layer_bounds->size.w;
      prv_draw_content(launcher_menu_layer, ctx, cell_layer_bounds, is_highlighted, inset,
                       &launcher_menu_layer->page_rows[cell_index->row],
                       page_x + (launcher_menu_layer->page_is_next ? w : -w));
    }
  } else {
    prv_draw_app(launcher_menu_layer, ctx, cell_layer_bounds, is_highlighted, inset, false,
                 prv_node_for_row(launcher_menu_layer, cell_index->row));
  }

  // If we should launch an app after this render, push a callback to do that on the app task
  if (launcher_menu_layer->app_to_launch_after_next_render != INSTALL_ID_INVALID) {
    const AppInstallId app_to_launch_install_id =
        launcher_menu_layer->app_to_launch_after_next_render;
    // Resetting this here in combination with disabling user input in the select click handler
    // (the only place that sets this field) ensures we only do this once
    launcher_menu_layer->app_to_launch_after_next_render = INSTALL_ID_INVALID;
    process_manager_call(PebbleTask_App, prv_launch_app_cb,
                         (void *)(uintptr_t)app_to_launch_install_id);
  }
}

static int16_t prv_menu_layer_get_cell_height([[maybe_unused]] MenuLayer *menu_layer,
                                              [[maybe_unused]] MenuIndex *cell_index,
                                              void *context) {
  LauncherMenuLayer *launcher_menu_layer = context;
  if (prv_row_is(launcher_menu_layer, cell_index->row, LauncherRowButton)) {
    return LAUNCHER_BUTTON_ROW_H;
  }
  const LauncherMenuLayerStyle *style =
      &system_theme_get_style_for_size(launcher_menu_layer->content_size)->launcher;
#if PBL_RECT
  return style->cell_height;
#elif PBL_ROUND
  return menu_layer_is_index_selected(menu_layer, cell_index) ? style->focused_cell_height
                                                              : style->unfocused_cell_height;
#else
#error "Unknown display shape type"
#endif
}

static void prv_play_glance_for_row(LauncherMenuLayer *launcher_menu_layer, uint16_t row) {
  if (!launcher_menu_layer || !launcher_menu_layer->selection_animations_enabled) {
    return;
  }

  // Get the app menu node for the glance that is about to be selected; folders have no app glance
  AppMenuNode *node = prv_node_for_row(launcher_menu_layer, row);
  if (!node) {
    return;
  }

  // Instruct the launcher app glance service to play the glance for the node
  launcher_app_glance_service_play_glance_for_app_node(&launcher_menu_layer->glance_service, node);
}

static void prv_menu_layer_selection_will_change([[maybe_unused]] MenuLayer *menu_layer,
                                                 MenuIndex *new_index,
                                                 [[maybe_unused]] MenuIndex old_index,
                                                 void *context) {
  LauncherMenuLayer *launcher_menu_layer = context;
  const LauncherMenuRows *rows = launcher_menu_layer->rows;
  if (launcher_menu_layer->moving) {
    new_index->row = PBL_CLAMP(new_index->row, rows->num_fixed, rows->count - 1);
    return;
  }
  prv_play_glance_for_row(launcher_menu_layer, new_index->row);
  if (rows && rows->selection_changed) {
    rows->selection_changed(new_index->row, rows->context);
  }
}

//! When the highlight is on the new row, as opposed to when it leaves the old one
static void prv_menu_layer_selection_changed([[maybe_unused]] MenuLayer *menu_layer,
                                             MenuIndex new_index,
                                             [[maybe_unused]] MenuIndex old_index, void *context) {
  LauncherMenuLayer *launcher_menu_layer = context;
  // A reload also ends up here, without another row
  if (launcher_menu_layer->moving && new_index.row != launcher_menu_layer->moving_row) {
    const uint16_t from = launcher_menu_layer->moving_row;
    launcher_menu_layer->moving_row = new_index.row;
    const LauncherMenuRows *rows = launcher_menu_layer->rows;
    rows->move_row(from, new_index.row, rows->context);
  }
}

PBL_T_STATIC void prv_launcher_menu_layer_set_selection_index(
    LauncherMenuLayer *launcher_menu_layer, uint16_t index, MenuRowAlign row_align, bool animated) {
  if (!launcher_menu_layer || !launcher_menu_layer->data_source) {
    return;
  }

  const MenuIndex new_selected_menu_index = MenuIndex(0, index);
  menu_layer_set_selected_index(&launcher_menu_layer->menu_layer, new_selected_menu_index,
                                row_align, animated);
  prv_play_glance_for_row(launcher_menu_layer, index);
}

////////////////////////
// Public API

static bool prv_contains_no_point([[maybe_unused]] const Layer *layer,
                                  [[maybe_unused]] const GPoint *point) {
  return false;
}

static void prv_init(LauncherMenuLayer *launcher_menu_layer, AppMenuDataSource *data_source,
                     const GRect *list_frame, const GRect *box) {
  const GRect frame = *list_frame;
  launcher_menu_layer->resting_offset = frame.origin.y;
  launcher_menu_layer->in_popup = (box != nullptr);
  launcher_menu_layer->box = box ? *box : frame;

  launcher_menu_layer->content_size = system_theme_get_content_size();

  Layer *container_layer = &launcher_menu_layer->container_layer;
  layer_init(container_layer, &frame);

  launcher_menu_layer->data_source = data_source;

  // In the container, which has the position
  GRect menu_layer_frame = (GRect){.size = frame.size};
#if PBL_ROUND
  if (!launcher_menu_layer->in_popup) {
    const LauncherMenuLayerStyle *style =
        &system_theme_get_style_for_size(launcher_menu_layer->content_size)->launcher;
    const int top_bottom_inset =
        (frame.size.h - style->focused_cell_height -
         (2 * prv_num_unfocused_rows_per_side(style) * style->unfocused_cell_height)) /
        2;
    menu_layer_frame = grect_inset(menu_layer_frame, GEdgeInsets(top_bottom_inset, 0));
  }
#endif

  MenuLayer *menu_layer = &launcher_menu_layer->menu_layer;
  menu_layer_init(menu_layer, &menu_layer_frame);
  menu_layer_pad_bottom_enable(menu_layer, false);
  if (launcher_menu_layer->in_popup) {
    // As the other popup menus, on all displays
    menu_layer_set_center_focused(menu_layer, true);
  }
  menu_layer_set_callbacks(menu_layer, launcher_menu_layer,
                           &(MenuLayerCallbacks){
                             .get_num_rows = prv_menu_layer_get_num_rows,
                             .draw_row = prv_menu_layer_draw_row,
                             .select_click = prv_menu_layer_select,
                             .select_long_click = prv_menu_layer_select_long,
                             .get_cell_height = prv_menu_layer_get_cell_height,
                             .selection_will_change = prv_menu_layer_selection_will_change,
                             .selection_changed = prv_menu_layer_selection_changed,
                           });
  menu_layer_set_scroll_wrap_around(menu_layer, shell_prefs_get_menu_scroll_wrap_around_enable());
  menu_layer_set_scroll_vibe_on_wrap(
      menu_layer, shell_prefs_get_menu_scroll_vibe_behavior() == MenuScrollVibeOnWrapAround);
  menu_layer_set_scroll_vibe_on_blocked(
      menu_layer, shell_prefs_get_menu_scroll_vibe_behavior() == MenuScrollVibeOnLocked);

  // Only setup the content indicator on round
#if PBL_ROUND
  const GSize arrow_layer_frame_size =
      GSize(frame.size.w, LAUNCHER_MENU_LAYER_CONTENT_INDICATOR_LAYER_HEIGHT);
  const GRect up_arrow_layer_frame = (GRect){
    .size = arrow_layer_frame_size,
  };
  Layer *up_arrow_layer = &launcher_menu_layer->up_arrow_layer;
  layer_init(up_arrow_layer, &up_arrow_layer_frame);
  layer_add_child(container_layer, up_arrow_layer);

  const int16_t down_arrow_layer_frame_origin_y =
      (int16_t)(frame.size.h - LAUNCHER_MENU_LAYER_CONTENT_INDICATOR_LAYER_HEIGHT);

  const GRect down_arrow_layer_frame =
      grect_inset(frame, GEdgeInsets(down_arrow_layer_frame_origin_y, 0, 0, 0));
  Layer *down_arrow_layer = &launcher_menu_layer->down_arrow_layer;
  layer_init(down_arrow_layer, &down_arrow_layer_frame);
  layer_add_child(container_layer, down_arrow_layer);

  ContentIndicator *content_indicator =
      scroll_layer_get_content_indicator(&menu_layer->scroll_layer);
  ContentIndicatorConfig content_indicator_config = (ContentIndicatorConfig){
    .layer = up_arrow_layer,
    .colors.background = GColorWhite,
    .colors.foreground = GColorDarkGray,
  };
  content_indicator_configure_direction(content_indicator, ContentIndicatorDirectionUp,
                                        &content_indicator_config);
  content_indicator_config.layer = down_arrow_layer;
  content_indicator_configure_direction(content_indicator, ContentIndicatorDirectionDown,
                                        &content_indicator_config);
  content_indicator_set_colors_follow_theme(content_indicator, ContentIndicatorDirectionUp,
                                            false /* foreground */);
  content_indicator_set_colors_follow_theme(content_indicator, ContentIndicatorDirectionDown,
                                            false /* foreground */);
#endif

  // Wait to add the menu layer until after we might have added the content indicators because
  // the indicator arrows only get positioned properly if their layers overlap with the menu layer's
  // edges
  layer_add_child(container_layer, menu_layer_get_layer(menu_layer));

  Layer *hold_layer = &launcher_menu_layer->hold_layer;
  layer_init(hold_layer, &menu_layer_get_layer(menu_layer)->frame);
  layer_set_update_proc(hold_layer, prv_draw_hold);
  layer_set_contains_point_override(hold_layer, prv_contains_no_point);
  layer_add_child(container_layer, hold_layer);

  launcher_app_glance_service_init(&launcher_menu_layer->glance_service,
                                   LAUNCHER_MENU_LAYER_GENERIC_APP_ICON);
  const LauncherAppGlanceServiceHandlers glance_handlers = (LauncherAppGlanceServiceHandlers){
    .glance_changed = prv_glance_changed,
  };
  launcher_app_glance_service_set_handlers(&launcher_menu_layer->glance_service, &glance_handlers,
                                           launcher_menu_layer);

  // Select the visually first item from the top
  const uint16_t first_index = 0;
  const bool animated = false;
  prv_launcher_menu_layer_set_selection_index(launcher_menu_layer, first_index, MenuRowAlignBottom,
                                              animated);
}

void launcher_menu_layer_init(LauncherMenuLayer *launcher_menu_layer,
                              AppMenuDataSource *data_source) {
  if (!launcher_menu_layer) {
    return;
  }
  // We force the launcher menu layer to be the size of the display so that the calculation of
  // LAUNCHER_MENU_LAYER_NUM_VISIBLE_ROWS in launcher_menu_layer_private.h is valid
  const GRect frame = DISP_FRAME;
  prv_init(launcher_menu_layer, data_source, &frame, nullptr);
#ifdef CONFIG_TOUCH
  launcher_menu_layer_take_touches(launcher_menu_layer);
#endif
}

void launcher_menu_layer_init_in_popup(LauncherMenuLayer *launcher_menu_layer,
                                       AppMenuDataSource *data_source, const GRect *frame,
                                       const GRect *box) {
  prv_init(launcher_menu_layer, data_source, frame, box);
}

Layer *launcher_menu_layer_get_layer(LauncherMenuLayer *launcher_menu_layer) {
  if (!launcher_menu_layer) {
    return nullptr;
  }

  return &launcher_menu_layer->container_layer;
}

static void prv_start_hold(LauncherMenuLayer *launcher_menu_layer, uint16_t row, bool by_button) {
  if (!prv_can_hold(launcher_menu_layer, row)) {
    return;
  }
  launcher_menu_layer->held_row = row;
  launcher_menu_layer->held_by_button = by_button;
  hold_effect_start(&launcher_menu_layer->hold,
                    menu_layer_get_layer(&launcher_menu_layer->menu_layer));
}

/////////////////////
// Pages

static void prv_set_page_x(LauncherMenuLayer *launcher_menu_layer, int16_t x) {
  const bool next = x < 0;
  if (x == 0) {
    launcher_menu_layer->page_rows = nullptr;
  } else if (!launcher_menu_layer->page_rows || launcher_menu_layer->page_is_next != next) {
    const LauncherMenuRows *rows = launcher_menu_layer->rows;
    launcher_menu_layer->page_rows = rows->get_page(next, rows->context);
    launcher_menu_layer->page_is_next = next;
  }
  launcher_menu_layer->page_x = x;
  prv_launcher_menu_layer_mark_dirty(launcher_menu_layer);
}

static void prv_page_update(Animation *animation, const AnimationProgress progress) {
  LauncherMenuLayer *launcher_menu_layer = animation_get_context(animation);
  launcher_menu_layer->page_x =
      interpolate_int16(progress, launcher_menu_layer->page_from, launcher_menu_layer->page_to);
  prv_launcher_menu_layer_mark_dirty(launcher_menu_layer);
}

static void prv_page_stopped(Animation *animation, [[maybe_unused]] bool finished, void *context) {
  LauncherMenuLayer *launcher_menu_layer = context;
  if (launcher_menu_layer->page_animation != animation) {
    return;
  }
  launcher_menu_layer->page_animation = nullptr;
  prv_set_page_x(launcher_menu_layer, 0);
  if (launcher_menu_layer->page_to != 0) {
    const LauncherMenuRows *rows = launcher_menu_layer->rows;
    rows->change_page(launcher_menu_layer->page_is_next, rows->context);
  }
}

//! Go on from where the rows are
static void prv_animate_page(LauncherMenuLayer *launcher_menu_layer, int16_t to) {
  static const AnimationImplementation s_impl = {.update = prv_page_update};
  launcher_menu_layer->page_from = launcher_menu_layer->page_x;
  launcher_menu_layer->page_to = to;
  Animation *animation = animation_create();
  launcher_menu_layer->page_animation = animation;
  animation_set_implementation(animation, &s_impl);
  animation_set_duration(animation, PAGE_ANIMATION_MS);
  animation_set_curve(animation, AnimationCurveEaseOut);
  animation_set_handlers(animation, (AnimationHandlers){.stopped = prv_page_stopped},
                         launcher_menu_layer);
  animation_schedule(animation);
}

void launcher_menu_layer_next_page(LauncherMenuLayer *launcher_menu_layer) {
  launcher_menu_layer_end_slide(launcher_menu_layer);
  prv_set_page_x(launcher_menu_layer, -1);
  prv_animate_page(launcher_menu_layer, -launcher_menu_layer->container_layer.bounds.size.w);
}

void launcher_menu_layer_end_slide(LauncherMenuLayer *launcher_menu_layer) {
  if (launcher_menu_layer->page_animation) {
    animation_unschedule(launcher_menu_layer->page_animation);
  } else if (launcher_menu_layer->page_x != 0) {
    prv_set_page_x(launcher_menu_layer, 0);
  }
}

#ifdef CONFIG_TOUCH
//! @return False if there is no row at a point of the display
static bool prv_find_row(LauncherMenuLayer *launcher_menu_layer, GPoint point, uint16_t *row_out) {
  MenuLayer *menu_layer = &launcher_menu_layer->menu_layer;
  GRect frame;
  layer_get_global_frame(menu_layer_get_layer(menu_layer), &frame);
  const int16_t offset_y = scroll_layer_get_content_offset(&menu_layer->scroll_layer).y;
  MenuIndex index;
  if (!menu_layer_touch_find_row_at_content_y(menu_layer, point.y - frame.origin.y - offset_y,
                                              &index)) {
    return false;
  }
  *row_out = index.row;
  return true;
}

bool launcher_menu_layer_slide_can_start(LauncherMenuLayer *launcher_menu_layer, GPoint point) {
  const LauncherMenuRows *rows = launcher_menu_layer->rows;
  uint16_t row;
  if (!rows || !rows->get_page || launcher_menu_layer->moving ||
      !prv_find_row(launcher_menu_layer, point, &row)) {
    return false;
  }
  launcher_menu_layer_end_slide(launcher_menu_layer);
  return true;
}

void launcher_menu_layer_slide_update(LauncherMenuLayer *launcher_menu_layer, int16_t delta_x) {
  const int16_t w = launcher_menu_layer->container_layer.bounds.size.w;
  prv_set_page_x(launcher_menu_layer, PBL_CLAMP(delta_x, -w, w));
}

void launcher_menu_layer_slide_end(LauncherMenuLayer *launcher_menu_layer, int16_t delta_x,
                                   int16_t velocity_x) {
  const int16_t w = launcher_menu_layer->container_layer.bounds.size.w;
  if (delta_x != 0) {
    launcher_menu_layer_slide_update(launcher_menu_layer, delta_x);
  }
  const int32_t to = delta_x + velocity_x * PAGE_FLING_MS / 1000;
  // A movement back at the end keeps the page
  const bool change = PBL_ABS(to) >= w / 3 && (to > 0) == (delta_x > 0);
  if (change) {
    const LauncherMenuRows *rows = launcher_menu_layer->rows;
    graphics_input_haptic(GraphicsHaptic_TouchTick);
    rows->page_slid(delta_x < 0, rows->context);
  }
  prv_animate_page(launcher_menu_layer, !change ? 0 : (delta_x > 0) ? w : -w);
}

//! A button row does not need to be selected first
static bool prv_is_on_button(LauncherMenuLayer *launcher_menu_layer, GPoint point,
                             uint16_t *row_out) {
  return !launcher_menu_layer->moving && prv_find_row(launcher_menu_layer, point, row_out) &&
         prv_row_is(launcher_menu_layer, *row_out, LauncherRowButton);
}

void launcher_menu_layer_touch_tap(LauncherMenuLayer *launcher_menu_layer, GPoint point) {
  MenuLayer *menu_layer = &launcher_menu_layer->menu_layer;
  uint16_t row;
  // A tap that stopped the list only does that
  if (!menu_layer->touch_tap_swallow && prv_is_on_button(launcher_menu_layer, point, &row)) {
    graphics_input_haptic(GraphicsHaptic_TouchTick);
    launcher_menu_layer->rows->press_button(launcher_menu_layer->rows->context);
    return;
  }
  menu_layer_touch_get_default_ops()->tap(menu_layer, point);
}

void launcher_menu_layer_touch_long_press(LauncherMenuLayer *launcher_menu_layer, GPoint point) {
  MenuLayer *menu_layer = &launcher_menu_layer->menu_layer;
  uint16_t row;
  if (prv_is_on_button(launcher_menu_layer, point, &row)) {
    return;
  }
  menu_layer_touch_get_default_ops()->long_press(menu_layer, point);
}

void launcher_menu_layer_set_held(LauncherMenuLayer *launcher_menu_layer, GPoint point, bool held) {
  if (!held) {
    hold_effect_release(&launcher_menu_layer->hold);
    return;
  }
  hold_effect_stop(&launcher_menu_layer->hold);
  uint16_t row;
  if (prv_find_row(launcher_menu_layer, point, &row)) {
    prv_start_hold(launcher_menu_layer, row, false);
  }
}

static void prv_touch_hold(void *widget, GPoint point, bool held) {
  launcher_menu_layer_set_held(PBL_CONTAINER_OF(widget, LauncherMenuLayer, menu_layer), point,
                               held);
}

static void prv_touch_tap(void *widget, GPoint point) {
  launcher_menu_layer_touch_tap(PBL_CONTAINER_OF(widget, LauncherMenuLayer, menu_layer), point);
}

static void prv_touch_long_press(void *widget, GPoint point) {
  launcher_menu_layer_touch_long_press(PBL_CONTAINER_OF(widget, LauncherMenuLayer, menu_layer),
                                       point);
}

static bool prv_touch_slide_can_start(void *widget, GPoint point) {
  return launcher_menu_layer_slide_can_start(
      PBL_CONTAINER_OF(widget, LauncherMenuLayer, menu_layer), point);
}

static void prv_touch_slide_update(void *widget, int16_t delta_x) {
  launcher_menu_layer_slide_update(PBL_CONTAINER_OF(widget, LauncherMenuLayer, menu_layer),
                                   delta_x);
}

static void prv_touch_slide_end(void *widget, int16_t delta_x, int16_t velocity_x) {
  launcher_menu_layer_slide_end(PBL_CONTAINER_OF(widget, LauncherMenuLayer, menu_layer), delta_x,
                                velocity_x);
}

void launcher_menu_layer_take_touches(LauncherMenuLayer *launcher_menu_layer) {
  static TouchNavWidgetOps s_ops;
  s_ops = *menu_layer_touch_get_default_ops();
  s_ops.hold = prv_touch_hold;
  s_ops.tap = prv_touch_tap;
  s_ops.long_press = prv_touch_long_press;
  s_ops.slide_can_start = prv_touch_slide_can_start;
  s_ops.slide_update = prv_touch_slide_update;
  s_ops.slide_end = prv_touch_slide_end;
  MenuLayer *menu_layer = &launcher_menu_layer->menu_layer;
  menu_layer->touch_nav_node.ops = &s_ops;
  menu_layer->touch_nav_node.widget = menu_layer;
}
#endif

static void prv_select_down([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  LauncherMenuLayer *launcher_menu_layer = context;
  prv_start_hold(launcher_menu_layer,
                 menu_layer_get_selected_index(&launcher_menu_layer->menu_layer).row, true);
}

static void prv_select_up([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  hold_effect_release(&((LauncherMenuLayer *)context)->hold);
}

static bool prv_up_at_top(LauncherMenuLayer *launcher_menu_layer) {
  const LauncherMenuRows *rows = launcher_menu_layer->rows;
  return rows && rows->up_at_top && rows->up_at_top(rows->context);
}

static void prv_up_click_handler(ClickRecognizerRef recognizer, void *context) {
  LauncherMenuLayer *launcher_menu_layer = context;
  MenuLayer *menu_layer = &launcher_menu_layer->menu_layer;
  // Holding Up stops at the first row
  if (menu_layer_get_selected_index(menu_layer).row == 0 &&
      !click_recognizer_is_repeating(recognizer) && prv_up_at_top(launcher_menu_layer)) {
    return;
  }
  menu_up_click_handler(recognizer, menu_layer);
}

//! The list's own buttons, except for Up
static void prv_click_config_provider(void *context) {
  LauncherMenuLayer *launcher_menu_layer = context;
  ScrollLayer *scroll_layer = &launcher_menu_layer->menu_layer.scroll_layer;
  window_set_click_context(BUTTON_ID_DOWN, scroll_layer);
  scroll_layer_click_config_provider(scroll_layer);
  window_set_click_context(BUTTON_ID_UP, launcher_menu_layer);
  window_single_repeating_click_subscribe(BUTTON_ID_UP, 100 /* ms */, prv_up_click_handler);
  window_raw_click_subscribe(BUTTON_ID_SELECT, prv_select_down, prv_select_up, launcher_menu_layer);
}

void launcher_menu_layer_set_click_config_onto_window(LauncherMenuLayer *launcher_menu_layer,
                                                      Window *window) {
  if (!launcher_menu_layer || !window) {
    return;
  }

  window_set_click_config_provider_with_context(window, prv_click_config_provider,
                                                launcher_menu_layer);
}

void launcher_menu_layer_select_row(LauncherMenuLayer *launcher_menu_layer, uint16_t row) {
  prv_launcher_menu_layer_set_selection_index(launcher_menu_layer, row, MenuRowAlignCenter,
                                              false /* animated */);
  const LauncherMenuRows *rows = launcher_menu_layer->rows;
  if (rows && rows->selection_changed) {
    rows->selection_changed(row, rows->context);
  }
}

void launcher_menu_layer_set_highlight(LauncherMenuLayer *launcher_menu_layer, GColor color) {
  MenuLayer *menu_layer = &launcher_menu_layer->menu_layer;
  if (gcolor_is_transparent(color)) {
    menu_layer->highlight_colors_follow_theme = true;
  } else {
    menu_layer_set_highlight_colors(menu_layer, color, gcolor_legible_over(color));
  }
  prv_launcher_menu_layer_mark_dirty(launcher_menu_layer);
}

void launcher_menu_layer_set_rows(LauncherMenuLayer *launcher_menu_layer,
                                  const LauncherMenuRows *rows) {
  if (!launcher_menu_layer) {
    return;
  }
  launcher_menu_layer->rows = rows;
  launcher_menu_layer_reload_data(launcher_menu_layer);
}

static void prv_jiggle_timer(void *data) {
  LauncherMenuLayer *launcher_menu_layer = data;
  launcher_menu_layer->jiggle_step++;
  prv_launcher_menu_layer_mark_dirty(launcher_menu_layer);
}

void launcher_menu_layer_set_moving(LauncherMenuLayer *launcher_menu_layer, bool moving) {
  if (!launcher_menu_layer || launcher_menu_layer->moving == moving) {
    return;
  }
  MenuLayer *menu_layer = &launcher_menu_layer->menu_layer;
  if (!moving && menu_layer->center_focused) {
    // End the scrolling, so the row gets where it was going
    const MenuIndex index = animation_is_scheduled(menu_layer->animation.animation)
                                ? menu_layer->animation.new_selection.index
                                : menu_layer_get_selected_index(menu_layer);
    menu_layer_set_selected_index(menu_layer, index, MenuRowAlignCenter, false /* animated */);
  }
  launcher_menu_layer->moving = moving;
  if (moving) {
    launcher_menu_layer->moving_row = menu_layer_get_selected_index(menu_layer).row;
    launcher_menu_layer->tap_select_only = menu_layer->tap_select_only;
    launcher_menu_layer->jiggle_timer = app_timer_register_repeatable(
        JIGGLE_INTERVAL_MS, prv_jiggle_timer, launcher_menu_layer, true /* repeating */);
  } else {
    app_timer_cancel(launcher_menu_layer->jiggle_timer);
    launcher_menu_layer->jiggle_timer = nullptr;
  }
  // A tap on another row only moves there, and the ends are not next to each other
  menu_layer_set_tap_select_only(menu_layer, moving || launcher_menu_layer->tap_select_only);
  menu_layer_set_scroll_wrap_around(menu_layer,
                                    !moving && shell_prefs_get_menu_scroll_wrap_around_enable());
  prv_launcher_menu_layer_mark_dirty(launcher_menu_layer);
}

void launcher_menu_layer_reload_data(LauncherMenuLayer *launcher_menu_layer) {
  if (!launcher_menu_layer) {
    return;
  }

  menu_layer_reload_data(&launcher_menu_layer->menu_layer);
}

void launcher_menu_layer_update_content_size(LauncherMenuLayer *launcher_menu_layer) {
  if (!launcher_menu_layer ||
      (launcher_menu_layer->content_size == system_theme_get_content_size())) {
    return;
  }

  LauncherMenuLayerSelectionState selection_state;
  launcher_menu_layer_get_selection_state(launcher_menu_layer, &selection_state);
  AppMenuDataSource *data_source = launcher_menu_layer->data_source;
  const bool selection_animations_enabled = launcher_menu_layer->selection_animations_enabled;
  Layer *container_layer = &launcher_menu_layer->container_layer;
  Layer *parent = container_layer->parent;
  Window *window = layer_get_window(container_layer);

  // Fonts are cached by the glances and cell heights by the menu layer, so start over
  launcher_menu_layer_deinit(launcher_menu_layer);
  launcher_menu_layer_init(launcher_menu_layer, data_source);
  if (window) {
    launcher_menu_layer_set_click_config_onto_window(launcher_menu_layer, window);
  }
  if (parent) {
    layer_add_child(parent, container_layer);
  }
  launcher_menu_layer_set_selection_state(launcher_menu_layer, &selection_state);
  launcher_menu_layer_set_selection_animations_enabled(launcher_menu_layer,
                                                       selection_animations_enabled);
}

void launcher_menu_layer_set_selection_state(LauncherMenuLayer *launcher_menu_layer,
                                             const LauncherMenuLayerSelectionState *new_state) {
  if (!launcher_menu_layer || !launcher_menu_layer->data_source || !new_state) {
    return;
  }

  const bool animated = false;

  // A scroll offset captured with different cell heights no longer lines up with the rows
  if (new_state->content_size != launcher_menu_layer->content_size) {
    prv_launcher_menu_layer_set_selection_index(launcher_menu_layer, new_state->row_index,
                                                MenuRowAlignCenter, animated);
    return;
  }

  prv_launcher_menu_layer_set_selection_index(launcher_menu_layer, new_state->row_index,
                                              MenuRowAlignNone, animated);

  const GPoint new_scroll_offset = GPoint(0, new_state->scroll_offset_y);
  scroll_layer_set_content_offset(&launcher_menu_layer->menu_layer.scroll_layer, new_scroll_offset,
                                  animated);
}

void launcher_menu_layer_get_selection_vertical_range(const LauncherMenuLayer *launcher_menu_layer,
                                                      GRangeVertical *vertical_range_out) {
  if (!launcher_menu_layer || !vertical_range_out) {
    return;
  }

  GRect selection_global_rect;
  layer_get_global_frame(&launcher_menu_layer->menu_layer.inverter.layer, &selection_global_rect);

  *vertical_range_out = (GRangeVertical){
    .origin_y = selection_global_rect.origin.y,
    .size_h = selection_global_rect.size.h,
  };
}

void launcher_menu_layer_get_selection_state(const LauncherMenuLayer *launcher_menu_layer,
                                             LauncherMenuLayerSelectionState *state_out) {
  if (!launcher_menu_layer || !launcher_menu_layer->data_source || !state_out) {
    return;
  }

  const MenuLayer *menu_layer = &launcher_menu_layer->menu_layer;
  const ScrollLayer *scroll_layer = &menu_layer->scroll_layer;

  *state_out = (LauncherMenuLayerSelectionState){
    .row_index = menu_layer_get_selected_index(menu_layer).row,
    // This cast is required because this ScrollLayer function's argument isn't const
    .scroll_offset_y = scroll_layer_get_content_offset((ScrollLayer *)scroll_layer).y,
    .content_size = launcher_menu_layer->content_size,
  };
}

void launcher_menu_layer_set_selection_animations_enabled(LauncherMenuLayer *launcher_menu_layer,
                                                          bool enabled) {
  if (!launcher_menu_layer) {
    return;
  }
  launcher_menu_layer->selection_animations_enabled = enabled;
  if (enabled) {
    const MenuIndex selected_index =
        menu_layer_get_selected_index(&launcher_menu_layer->menu_layer);
    prv_play_glance_for_row(launcher_menu_layer, selected_index.row);
  } else {
    launcher_app_glance_service_rewind_current_glance(&launcher_menu_layer->glance_service);
  }
}

void launcher_menu_layer_deinit(LauncherMenuLayer *launcher_menu_layer) {
  if (!launcher_menu_layer) {
    return;
  }

  launcher_menu_layer_set_moving(launcher_menu_layer, false);
  hold_effect_stop(&launcher_menu_layer->hold);
  launcher_menu_layer->page_to = 0;
  launcher_menu_layer_end_slide(launcher_menu_layer);
  launcher_app_glance_service_deinit(&launcher_menu_layer->glance_service);
  menu_layer_deinit(&launcher_menu_layer->menu_layer);

#if PBL_ROUND
  layer_deinit(&launcher_menu_layer->up_arrow_layer);
  layer_deinit(&launcher_menu_layer->down_arrow_layer);
#endif
  layer_deinit(&launcher_menu_layer->container_layer);
}
