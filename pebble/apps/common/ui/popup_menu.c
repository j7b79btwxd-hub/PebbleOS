/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <string.h>

#include <pbl/i18n/i18n.h>
#include <pbl/kernel/malloc.h>
#include <pbl/util/math.h>

#include <pebble/applib/app_malloc.h>
#include <pebble/applib/graphics/fonts.h>
#include <pebble/applib/graphics/graphics.h>
#include <pebble/graphics/ui/menu_layer.h>
#include <pebble/graphics/ui/window.h>
#include <pebble/graphics/ui/window_private.h>
#include <pebble/shell/prefs.h>
#include <pebble/shell/system_theme.h>
#include <pebble/ui/app_window_stack.h>
#include <pebble/ui/menu_groups.h>
#include <pebble/ui/popup_frame.h>
#include <pebble/ui/popup_menu.h>

#define ROW_H 40
//! A row with less room than this is at the round edge, scrolling in or out
#define MIN_TEXT_W 60
#define TEXT_PAD   PBL_IF_ROUND_ELSE(12, 10)
#define DOT_R      4
#define DOT_GAP    6
// Half the height of the letters of a row, and where the second line starts
#define LINE_HALF_H      7
#define TWO_LINES_HALF_H 15
#define VALUE_UNDER_Y    19
#define VALUE_GAP        6

// A title and two lines. The box is narrower on rectangular displays.
#define NOTICE_LINE_H     PBL_IF_ROUND_ELSE(22, 18)
#define NOTICE_H          PBL_IF_ROUND_ELSE(70, 54)
#define NOTICE_TITLE_FONT PBL_IF_ROUND_ELSE(FONT_KEY_GOTHIC_18_BOLD, FONT_KEY_GOTHIC_14_BOLD)
#define NOTICE_TEXT_FONT  PBL_IF_ROUND_ELSE(FONT_KEY_GOTHIC_18, FONT_KEY_GOTHIC_14)

typedef struct PopupMenu {
  Window window;
  PopupFrame frame;
  MenuLayer menu_layer;
  bool is_modal; //!< not in the heap and the window stack of the app
  uint16_t num_items;
  uint16_t selected; //!< at first
  const PopupMenuConfig *config;
  void *context;
  ClickConfigProvider list_clicks; //!< of the list, which Back is added to
  void *list_clicks_context;
} PopupMenu;

static MenuGroups prv_get_groups(const PopupMenu *menu) {
  return (MenuGroups){
    .num_items = menu->config->get_count ? menu->config->get_count(menu->context) : menu->num_items,
    .get_header = menu->config->get_header,
    .context = menu->context,
  };
}

static uint16_t prv_get_item(const PopupMenu *menu, MenuIndex index) {
  const MenuGroups groups = prv_get_groups(menu);
  return menu_groups_get_item(&groups, index);
}

static bool prv_is_overridden(const PopupMenu *menu, uint16_t item) {
  return menu->config->is_overridden && menu->config->is_overridden(item, menu->context);
}

static bool prv_is_disabled(const PopupMenu *menu, uint16_t item) {
  return menu->config->is_disabled && menu->config->is_disabled(item, menu->context);
}

static bool prv_is_notice(const PopupMenu *menu, uint16_t item) {
  return item == 0 && menu->config->get_notice && menu->config->get_notice(menu->context);
}

//! The highlight is gray on these, and Select does nothing
static bool prv_is_read_only(const PopupMenu *menu, uint16_t item) {
  return prv_is_notice(menu, item) || prv_is_overridden(menu, item) || prv_is_disabled(menu, item);
}

static uint16_t prv_num_sections([[maybe_unused]] MenuLayer *menu_layer, void *context) {
  const MenuGroups groups = prv_get_groups(context);
  return menu_groups_get_num_sections(&groups);
}

static uint16_t prv_num_rows([[maybe_unused]] MenuLayer *menu_layer, uint16_t section_index,
                             void *context) {
  const MenuGroups groups = prv_get_groups(context);
  return menu_groups_get_num_rows(&groups, section_index);
}

static int16_t prv_header_height([[maybe_unused]] MenuLayer *menu_layer, uint16_t section_index,
                                 void *context) {
  const MenuGroups groups = prv_get_groups(context);
  return menu_groups_get_header_height(&groups, section_index);
}

static int16_t prv_row_height([[maybe_unused]] MenuLayer *menu_layer, MenuIndex *cell_index,
                              void *context) {
  return prv_is_notice(context, prv_get_item(context, *cell_index)) ? NOTICE_H : ROW_H;
}

#if PBL_ROUND
//! @param middle Of the letters, from the middle of the box
//! @param half_h Half the height of the letters
//! @return How far the edge of the circle is from the side of the box there
static int16_t prv_round_inset(const PopupMenu *menu, int16_t middle, int16_t half_h) {
  const int16_t width = popup_frame_get_box(&menu->frame).size.w;
  const int16_t radius = width / 2;
  const int16_t dy = PBL_MIN(abs(middle) + half_h, radius);
  const int16_t inset = radius - (int16_t)integer_sqrt(radius * radius - dy * dy);
  return PBL_MIN(inset, radius - TEXT_PAD);
}
#endif

//! @return Where the text of a row goes: from edge to edge of the box, which is a circle on round
static GRect prv_text_box([[maybe_unused]] const PopupMenu *menu, const Layer *cell_layer,
                          [[maybe_unused]] int16_t half_h) {
  const GSize size = cell_layer->bounds.size;
  GRect text = GRect(TEXT_PAD, (size.h - 26) / 2, size.w - 2 * TEXT_PAD, 22);
#if PBL_ROUND
  const GRect box = popup_frame_get_box(&menu->frame);
  const GRect on_screen = layer_convert_rect_to_screen(cell_layer, text);
  const int16_t middle = on_screen.origin.y + 13 - (box.origin.y + box.size.h / 2);
  text = grect_inset(text, GEdgeInsets(0, prv_round_inset(menu, middle, half_h)));
#endif
  return text;
}

//! @return The room for a line of text. On round it is that of the rows next to the selected one,
//! so that the value does not change place when the list moves.
static int16_t prv_line_width([[maybe_unused]] const PopupMenu *menu, const Layer *cell_layer) {
  const int16_t width = cell_layer->bounds.size.w - 2 * TEXT_PAD;
  return PBL_IF_ROUND_ELSE(width - 2 * prv_round_inset(menu, ROW_H, LINE_HALF_H), width);
}

static void prv_draw_dot(GContext *ctx, int16_t left, int16_t middle_y) {
  // Bright yellow would hardly show on white
  graphics_context_set_fill_color(
      ctx, PBL_IF_COLOR_ELSE(system_theme_is_dark_mode() ? GColorYellow : GColorChromeYellow,
                             GColorLightGray));
  graphics_fill_circle(ctx, GPoint(left + DOT_R, middle_y), DOT_R);
}

static void prv_draw_read_only_highlight(GContext *ctx, const Layer *cell_layer) {
  if (menu_cell_layer_is_highlighted(cell_layer)) {
    graphics_context_set_fill_color(ctx,
                                    system_theme_is_dark_mode() ? GColorDarkGray : GColorLightGray);
    graphics_fill_rect(ctx, &cell_layer->bounds);
  }
}

static void prv_draw_notice(GContext *ctx, const PopupMenu *menu, const Layer *cell_layer) {
  const PopupNotice *notice = menu->config->get_notice(menu->context);
  const char *title = pbl_i18n_get(notice->title, menu);
  const GSize size = cell_layer->bounds.size;
  const GFont title_font = fonts_get_system_font(NOTICE_TITLE_FONT);
  const GRect box = GRect(0, 0, size.w, NOTICE_LINE_H);
  const int16_t title_w = graphics_text_layout_get_max_used_size(ctx, title, title_font, box,
                                                                 GTextOverflowModeTrailingEllipsis,
                                                                 GTextAlignmentLeft, nullptr)
                              .w;
  const int16_t left = (size.w - title_w - DOT_GAP - 2 * DOT_R) / 2;
  prv_draw_read_only_highlight(ctx, cell_layer);
  graphics_context_set_text_color(ctx, system_theme_get_fg_color());
  graphics_draw_text(ctx, title, title_font, GRect(left, 0, title_w + 1, NOTICE_LINE_H),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, nullptr);
  graphics_draw_text(
      ctx, pbl_i18n_get(notice->text, menu), fonts_get_system_font(NOTICE_TEXT_FONT),
      GRect(TEXT_PAD, NOTICE_LINE_H - 2, size.w - 2 * TEXT_PAD, size.h - NOTICE_LINE_H),
      GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);
  prv_draw_dot(ctx, left + title_w + DOT_GAP, NOTICE_LINE_H / 2 + 2);
}

static int16_t prv_width_of(GContext *ctx, const char *text, size_t len, GFont font) {
  char part[64];
  len = PBL_MIN(len, sizeof(part) - 1);
  memcpy(part, text, len);
  part[len] = '\0';
  return graphics_text_layout_get_max_used_size(ctx, part, font, GRect(0, 0, 1000, 40),
                                                GTextOverflowModeTrailingEllipsis,
                                                GTextAlignmentLeft, nullptr)
      .w;
}

void popup_menu_draw_marks(GContext *ctx, const char *text, GFont font, GPoint origin,
                           uint32_t marks, GColor background, int16_t top, int16_t height) {
  // Yellow would not show on the yellow accent colors
  const bool is_yellow = background.r == 3 && background.g >= 2 && background.b <= 2;
  const GColor color = PBL_IF_COLOR_ELSE(is_yellow ? GColorWhite : GColorYellow, GColorWhite);
  size_t at = 0;
  for (; marks && text[at]; marks >>= 1) {
    size_t end = at + 1;
    while (((uint8_t)text[end] & 0xc0) == 0x80) {
      end++;
    }
    if (marks & 1) {
      const int16_t left = prv_width_of(ctx, text, at, font);
      const int16_t width = prv_width_of(ctx, text, end, font) - left;
      char c[5] = "";
      memcpy(c, &text[at], PBL_MIN(end - at, sizeof(c) - 1));
      graphics_context_set_fill_color(ctx, color);
      graphics_fill_rect(ctx, &GRect(origin.x + left - 1, origin.y + top, width + 1, height));
      graphics_context_set_text_color(ctx, GColorBlack);
      graphics_draw_text(ctx, c, font, GRect(origin.x + left, origin.y, width + 20, 40),
                         GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, nullptr);
    }
    at = end;
  }
}

static void prv_draw_row(GContext *ctx, const Layer *cell_layer, MenuIndex *cell_index,
                         void *context) {
  const PopupMenu *menu = context;
  const uint16_t item = prv_get_item(menu, *cell_index);
  if (prv_is_notice(menu, item)) {
    if (prv_text_box(menu, cell_layer, LINE_HALF_H).size.w >= MIN_TEXT_W) {
      prv_draw_notice(ctx, menu, cell_layer);
    }
    return;
  }
  const char *label = menu->config->get_label(item, menu->context);
  if (!menu->config->is_name || !menu->config->is_name(item, menu->context)) {
    label = pbl_i18n_get(label, menu);
  }
  const char *value = menu->config->get_value ? menu->config->get_value(item, menu->context) : "";
  value = value ? pbl_i18n_get(value, menu) : "";
  const bool overridden = prv_is_overridden(menu, item);
  const int16_t dot_w = overridden ? DOT_GAP + 2 * DOT_R : 0;
  const GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
  const GFont value_font = fonts_get_system_font(FONT_KEY_GOTHIC_18);
  const int16_t value_w = value[0] ? prv_width_of(ctx, value, strlen(value), value_font) : 0;
  // A value that does not fit next to the label goes under it
  const bool is_under =
      value_w > 0 && prv_width_of(ctx, label, strlen(label), font) + dot_w + VALUE_GAP + value_w >
                         prv_line_width(menu, cell_layer);
  GRect text = prv_text_box(menu, cell_layer, is_under ? TWO_LINES_HALF_H : LINE_HALF_H);
  if (text.size.w < MIN_TEXT_W) {
    return;
  }
  if (overridden || prv_is_disabled(menu, item)) {
    prv_draw_read_only_highlight(ctx, cell_layer);
    const GColor lighter = system_theme_is_dark_mode() ? GColorLightGray : GColorDarkGray;
    // The lighter text would be hard to read on the gray highlight
    graphics_context_set_text_color(
        ctx, menu_cell_layer_is_highlighted(cell_layer) ? system_theme_get_fg_color() : lighter);
  }
  if (is_under) {
    text.origin.y = 0;
    graphics_draw_text(ctx, value, fonts_get_system_font(FONT_KEY_GOTHIC_14),
                       GRect(text.origin.x, VALUE_UNDER_Y, text.size.w, 16),
                       GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, nullptr);
  } else if (value_w > 0) {
    graphics_draw_text(ctx, value, value_font, text, GTextOverflowModeTrailingEllipsis,
                       GTextAlignmentRight, nullptr);
    text.size.w -= value_w + VALUE_GAP;
  }
  if (overridden) {
    text.size.w -= dot_w;
    const GSize size = graphics_text_layout_get_max_used_size(
        ctx, label, font, text, GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, nullptr);
    prv_draw_dot(ctx, text.origin.x + size.w + DOT_GAP,
                 is_under ? text.origin.y + 13 : cell_layer->bounds.size.h / 2);
  }
  graphics_draw_text(ctx, label, font, text, GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft,
                     nullptr);
  const uint32_t marks = menu->config->get_marks ? menu->config->get_marks(item, menu->context) : 0;
  if (marks) {
    const GColor background = menu_cell_layer_is_highlighted(cell_layer)
                                  ? shell_prefs_get_theme_highlight_color()
                                  : system_theme_get_bg_color();
    popup_menu_draw_marks(ctx, label, font, text.origin, marks, background, 3, 19);
  }
}

static void prv_draw_header(GContext *ctx, const Layer *cell_layer, uint16_t section_index,
                            void *context) {
  const PopupMenu *menu = context;
  GRect rect = prv_text_box(menu, cell_layer, LINE_HALF_H);
  if (rect.size.w < MIN_TEXT_W) {
    return;
  }
  rect.origin.y = 0;
  rect.size.h = cell_layer->bounds.size.h;
  const uint16_t item = prv_get_item(menu, MenuIndex(section_index, 0));
  menu_groups_draw_header(ctx, &rect,
                          pbl_i18n_get(menu->config->get_header(item, menu->context), menu));
}

static void prv_reload(PopupMenu *menu) {
  if (menu->config->get_count) {
    menu_layer_reload_data(&menu->menu_layer);
  } else {
    layer_mark_dirty(menu_layer_get_layer(&menu->menu_layer));
  }
}

static void prv_select([[maybe_unused]] MenuLayer *menu_layer, MenuIndex *cell_index,
                       void *context) {
  PopupMenu *menu = context;
  const uint16_t item = prv_get_item(menu, *cell_index);
  if (prv_is_read_only(menu, item)) {
    return;
  }
  if (!menu->config->select(item, menu->context)) {
    prv_reload(menu);
    return;
  }
  // A window that the selection opened takes the place of the popup
  const bool animated = menu->is_modal || (app_window_stack_get_top_window() == &menu->window);
  window_stack_remove(&menu->window, animated);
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
  prv_update_accent(context, prv_get_item(context, *new_index));
}

static void prv_back([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  PopupMenu *menu = context;
  if (menu->config->can_close(menu->context)) {
    window_stack_remove(&menu->window, true /* animated */);
  }
}

static void prv_click_config(void *context) {
  PopupMenu *menu = context;
  menu->list_clicks(menu->list_clicks_context);
  window_set_click_context(BUTTON_ID_UP, menu->list_clicks_context);
  window_set_click_context(BUTTON_ID_DOWN, menu->list_clicks_context);
  window_single_click_subscribe(BUTTON_ID_BACK, prv_back);
}

static void prv_appear(Window *window) {
  PopupMenu *menu = window_get_user_data(window);
  // Another window may have changed the items
  prv_reload(menu);
}

static void prv_load(Window *window) {
  PopupMenu *menu = window_get_user_data(window);
  Layer *root = window_get_root_layer(window);
  layer_add_child(root, &menu->frame.back);

  const GRect content = popup_frame_get_list_frame(&menu->frame);
  menu_layer_init(&menu->menu_layer, &content);
  // The list moves, not the selection, even if it is short
  menu_layer_set_center_focused(&menu->menu_layer, true);
  menu_layer_set_callbacks(&menu->menu_layer, menu,
                           &(MenuLayerCallbacks){
                             .get_num_sections = prv_num_sections,
                             .get_num_rows = prv_num_rows,
                             .get_header_height = prv_header_height,
                             .draw_header = prv_draw_header,
                             .get_cell_height = prv_row_height,
                             .draw_row = prv_draw_row,
                             .select_click = prv_select,
                             .selection_will_change = prv_selection_will_change,
                           });
  if (menu->selected > 0) {
    const MenuGroups groups = prv_get_groups(menu);
    menu_layer_set_selected_index(&menu->menu_layer, menu_groups_get_index(&groups, menu->selected),
                                  MenuRowAlignCenter, false /* animated */);
  }
  prv_update_accent(menu, menu->selected);
  menu_layer_set_click_config_onto_window(&menu->menu_layer, window);
  if (menu->config->can_close) {
    menu->list_clicks = window->click_config_provider;
    menu->list_clicks_context = window->click_config_context;
    window_set_overrides_back_button(window, true);
    window_set_click_config_provider_with_context(window, prv_click_config, menu);
  }
  layer_add_child(root, menu_layer_get_layer(&menu->menu_layer));

  layer_add_child(root, &menu->frame.front);
  popup_frame_attach_list(&menu->frame, &menu->menu_layer, root, nullptr, nullptr);
}

static void prv_unload(Window *window) {
  PopupMenu *menu = window_get_user_data(window);
  popup_frame_deinit(&menu->frame);
  menu_layer_deinit(&menu->menu_layer);
  if (menu->config->closed) {
    menu->config->closed(menu->context);
  }
  pbl_i18n_free_all(menu);
  if (menu->is_modal) {
    pbl_free(menu);
  } else {
    app_free(menu);
  }
}

static void prv_init(PopupMenu *menu, const char *title, KinoReel *icon, uint16_t num_items,
                     uint16_t selected, const PopupMenuConfig *config, void *context) {
  menu->num_items = num_items;
  menu->selected = selected;
  menu->config = config;
  menu->context = context;

  Window *window = &menu->window;
  window_init(window, WINDOW_NAME("Popup Menu"));
  window_set_user_data(window, menu);
  window_set_window_handlers(
      window, &(WindowHandlers){.load = prv_load, .appear = prv_appear, .unload = prv_unload});
  popup_frame_init(&menu->frame, &window_get_root_layer(window)->bounds, POPUP_FRAME_HEADER_H,
                   config->title_is_name ? title : pbl_i18n_get(title, menu), icon);
  popup_frame_set_header_color(&menu->frame, config->header_color);
  popup_frame_set_header_in_front(&menu->frame);
  if (config->get_note) {
    popup_frame_set_note(&menu->frame, config->get_note(context));
  }
}

void popup_menu_push(const char *title, KinoReel *icon, uint16_t num_items,
                     const PopupMenuConfig *config, void *context) {
  popup_menu_push_selected(title, icon, num_items, 0, config, context);
}

void popup_menu_push_selected(const char *title, KinoReel *icon, uint16_t num_items,
                              uint16_t selected, const PopupMenuConfig *config, void *context) {
  PopupMenu *menu = app_zalloc_check(sizeof(*menu));
  prv_init(menu, title, icon, num_items, selected, config, context);
  app_window_stack_push(&menu->window, true /* animated */);
}

Window *popup_menu_push_on(WindowStack *stack, const char *title, uint16_t num_items,
                           uint16_t selected, const PopupMenuConfig *config, void *context) {
  const bool is_modal = (pebble_task_get_current() != PebbleTask_App);
  PopupMenu *menu =
      is_modal ? pbl_zalloc_check(sizeof(*menu)) : (PopupMenu *)app_zalloc_check(sizeof(*menu));
  menu->is_modal = is_modal;
  prv_init(menu, title, nullptr, num_items, selected, config, context);
  window_stack_push(stack, &menu->window, true /* animated */);
  return &menu->window;
}

void popup_menu_push_modal(const char *title, uint16_t num_items, const PopupMenuConfig *config,
                           void *context, ModalPriority priority) {
  PopupMenu *menu = pbl_zalloc_check(sizeof(*menu));
  menu->is_modal = true;
  prv_init(menu, title, nullptr, num_items, 0, config, context);
  modal_window_push(&menu->window, priority, true /* animated */);
}
