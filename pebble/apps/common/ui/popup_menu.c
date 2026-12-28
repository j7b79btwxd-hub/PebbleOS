/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pebble/applib/app_malloc.h>
#include <pebble/applib/graphics/fonts.h>
#include <pebble/applib/graphics/graphics.h>
#include <pebble/graphics/ui/menu_layer.h>
#include <pebble/graphics/ui/window.h>
#include <pebble/shell/prefs.h>
#include <pebble/ui/app_window_stack.h>
#include <pebble/ui/popup_frame.h>
#include <pebble/ui/popup_menu.h>

#define ROW_H    40
#define TEXT_PAD PBL_IF_ROUND_ELSE(12, 10)

typedef struct PopupMenu {
  Window window;
  PopupFrame frame;
  MenuLayer menu_layer;
  uint16_t num_items;
  uint16_t selected; //!< at first
  const PopupMenuConfig *config;
  void *context;
} PopupMenu;

static uint16_t prv_num_rows([[maybe_unused]] MenuLayer *menu_layer, uint16_t section_index,
                             void *context) {
  const PopupMenu *menu = context;
  return (section_index == 0) ? menu->num_items : 0;
}

#if PBL_ROUND
//! A blank section after the items of a list that scrolls, so its last item clears the round edge
#define END_H 28

static uint16_t prv_num_sections([[maybe_unused]] MenuLayer *menu_layer, void *context) {
  const PopupMenu *menu = context;
  return (menu->num_items * ROW_H > popup_frame_get_content(&menu->frame).size.h - END_H) ? 2 : 1;
}

static int16_t prv_header_height([[maybe_unused]] MenuLayer *menu_layer, uint16_t section_index,
                                 [[maybe_unused]] void *context) {
  return (section_index == 1) ? END_H : 0;
}

static void prv_draw_header([[maybe_unused]] GContext *ctx,
                            [[maybe_unused]] const Layer *cell_layer,
                            [[maybe_unused]] uint16_t section_index,
                            [[maybe_unused]] void *context) {
}
#endif

static int16_t prv_row_height([[maybe_unused]] MenuLayer *menu_layer,
                              [[maybe_unused]] MenuIndex *cell_index,
                              [[maybe_unused]] void *context) {
  return ROW_H;
}

//! @return Where the text of a row goes: from edge to edge of the box, which is a circle on round
static GRect prv_text_box(const PopupMenu *menu, const Layer *cell_layer) {
  const GSize size = cell_layer->bounds.size;
  GRect text = GRect(TEXT_PAD, (size.h - 26) / 2, size.w - 2 * TEXT_PAD, 22);
#if PBL_ROUND
  const GRect box = popup_frame_get_box(&menu->frame);
  const int16_t radius = box.size.w / 2;
  const GRect on_screen = layer_convert_rect_to_screen(cell_layer, text);
  // From the middle of the box to the end of the letters furthest from it
  const int16_t middle = on_screen.origin.y + 13 - (box.origin.y + radius);
  const int16_t dy = PBL_MIN(abs(middle) + 7, radius);
  const int16_t inset = radius - (int16_t)integer_sqrt(radius * radius - dy * dy);
  text = grect_inset(text, GEdgeInsets(0, PBL_MIN(inset, size.w / 2 - TEXT_PAD)));
#endif
  return text;
}

static void prv_draw_row(GContext *ctx, const Layer *cell_layer, MenuIndex *cell_index,
                         void *context) {
  const PopupMenu *menu = context;
  GRect text = prv_text_box(menu, cell_layer);
  if (menu->config->get_value) {
    const char *value = menu->config->get_value(cell_index->row, menu->context);
    const GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_18);
    const GSize size = graphics_text_layout_get_max_used_size(
        ctx, value, font, text, GTextOverflowModeTrailingEllipsis, GTextAlignmentRight, nullptr);
    graphics_draw_text(ctx, value, font, text, GTextOverflowModeTrailingEllipsis,
                       GTextAlignmentRight, nullptr);
    text.size.w -= size.w + 6;
  }
  graphics_draw_text(ctx, menu->config->get_label(cell_index->row, menu->context),
                     fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD), text,
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, nullptr);
}

static void prv_select([[maybe_unused]] MenuLayer *menu_layer, MenuIndex *cell_index,
                       void *context) {
  PopupMenu *menu = context;
  if (!menu->config->select(cell_index->row, menu->context)) {
    layer_mark_dirty(menu_layer_get_layer(&menu->menu_layer));
    return;
  }
  // A window that the selection opened takes the place of the popup
  const bool animated = (app_window_stack_get_top_window() == &menu->window);
  app_window_stack_remove(&menu->window, animated);
}

static void prv_update_accent(PopupMenu *menu, uint16_t index) {
  if (!menu->config->get_accent) {
    return;
  }
  const GColor accent = menu->config->get_accent(index, menu->context);
  popup_frame_set_accent(&menu->frame, accent);
#if PBL_COLOR
  const GColor color =
      gcolor_is_transparent(accent) ? shell_prefs_get_theme_highlight_color() : accent;
  menu_layer_set_highlight_colors(&menu->menu_layer, color, gcolor_legible_over(color));
#endif
}

static void prv_selection_will_change([[maybe_unused]] MenuLayer *menu_layer, MenuIndex *new_index,
                                      [[maybe_unused]] MenuIndex old_index, void *context) {
  prv_update_accent(context, new_index->row);
}

static void prv_load(Window *window) {
  PopupMenu *menu = window_get_user_data(window);
  Layer *root = window_get_root_layer(window);
  layer_add_child(root, &menu->frame.back);

  const GRect content = popup_frame_get_content(&menu->frame);
  menu_layer_init(&menu->menu_layer, &content);
  menu_layer_set_center_focused(&menu->menu_layer, false);
  menu_layer_set_callbacks(&menu->menu_layer, menu,
                           &(MenuLayerCallbacks){
#if PBL_ROUND
                             .get_num_sections = prv_num_sections,
                             .get_header_height = prv_header_height,
                             .draw_header = prv_draw_header,
#endif
                             .get_num_rows = prv_num_rows,
                             .get_cell_height = prv_row_height,
                             .draw_row = prv_draw_row,
                             .select_click = prv_select,
                             .selection_will_change = prv_selection_will_change,
                           });
  if (menu->selected > 0) {
    menu_layer_set_selected_index(&menu->menu_layer, MenuIndex(0, menu->selected),
                                  MenuRowAlignCenter, false /* animated */);
  }
  prv_update_accent(menu, menu->selected);
  menu_layer_set_click_config_onto_window(&menu->menu_layer, window);
  layer_add_child(root, menu_layer_get_layer(&menu->menu_layer));

  layer_add_child(root, &menu->frame.front);
}

static void prv_unload(Window *window) {
  PopupMenu *menu = window_get_user_data(window);
  menu_layer_deinit(&menu->menu_layer);
  popup_frame_deinit(&menu->frame);
  if (menu->config->closed) {
    menu->config->closed(menu->context);
  }
  app_free(menu);
}

void popup_menu_push(const char *title, KinoReel *icon, uint16_t num_items,
                     const PopupMenuConfig *config, void *context) {
  popup_menu_push_selected(title, icon, num_items, 0, config, context);
}

void popup_menu_push_selected(const char *title, KinoReel *icon, uint16_t num_items,
                              uint16_t selected, const PopupMenuConfig *config, void *context) {
  PopupMenu *menu = app_zalloc_check(sizeof(*menu));
  menu->num_items = num_items;
  menu->selected = selected;
  menu->config = config;
  menu->context = context;

  Window *window = &menu->window;
  window_init(window, WINDOW_NAME("Popup Menu"));
  window_set_user_data(window, menu);
  window_set_window_handlers(window, &(WindowHandlers){.load = prv_load, .unload = prv_unload});
  popup_frame_init(&menu->frame, &window_get_root_layer(window)->bounds, POPUP_FRAME_HEADER_H,
                   title, icon);
  popup_frame_set_header_color(&menu->frame, config->header_color);
  popup_frame_set_header_in_front(&menu->frame);
  app_window_stack_push(window, true /* animated */);
}
