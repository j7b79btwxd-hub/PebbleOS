/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pebble/applib/graphics/fonts.h>
#include <pebble/applib/graphics/graphics.h>
#include <pebble/shell/system_theme.h>
#include <pebble/ui/menu_groups.h>

#define TITLE_GAP  6
#define MIN_LINE_W 8

static const char *prv_get_header(const MenuGroups *groups, uint16_t item) {
  return groups->get_header ? groups->get_header(item, groups->context) : nullptr;
}

//! @return The first item of a section, or the number of items after the last one
static uint16_t prv_get_start(const MenuGroups *groups, uint16_t section) {
  uint16_t item = 0;
  while (section > 0 && ++item < groups->num_items) {
    if (prv_get_header(groups, item)) {
      section--;
    }
  }
  return item;
}

uint16_t menu_groups_get_num_sections(const MenuGroups *groups) {
  uint16_t sections = 1;
  for (uint16_t item = 1; item < groups->num_items; item++) {
    sections += (prv_get_header(groups, item) != nullptr);
  }
  return sections;
}

uint16_t menu_groups_get_num_rows(const MenuGroups *groups, uint16_t section) {
  const uint16_t start = prv_get_start(groups, section);
  uint16_t end = start;
  while (end < groups->num_items && (end == start || !prv_get_header(groups, end))) {
    end++;
  }
  return end - start;
}

uint16_t menu_groups_get_item(const MenuGroups *groups, MenuIndex index) {
  return prv_get_start(groups, index.section) + index.row;
}

MenuIndex menu_groups_get_index(const MenuGroups *groups, uint16_t item) {
  MenuIndex index = MenuIndex(0, 0);
  for (uint16_t i = 1; i <= item && i < groups->num_items; i++) {
    if (prv_get_header(groups, i)) {
      index = MenuIndex(index.section + 1, 0);
    } else {
      index.row++;
    }
  }
  return index;
}

int16_t menu_groups_get_header_height(const MenuGroups *groups, uint16_t section) {
  const char *title =
      (groups->num_items > 0) ? prv_get_header(groups, prv_get_start(groups, section)) : nullptr;
  if (!title) {
    return 0;
  }
  return title[0] ? MENU_GROUPS_TITLE_H : MENU_GROUPS_LINE_H;
}

void menu_groups_draw_header(GContext *ctx, const GRect *rect, const char *title) {
  const bool dark = system_theme_is_dark_mode();
  const int16_t line_y = rect->origin.y + rect->size.h / 2;
  graphics_context_set_fill_color(ctx, dark ? GColorDarkGray : GColorLightGray);
  if (!title[0]) {
    graphics_fill_rect(ctx, &GRect(rect->origin.x, line_y, rect->size.w, 1));
    return;
  }

  const GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD);
  const GRect text = GRect(rect->origin.x, line_y - 10, rect->size.w, 18);
  graphics_context_set_text_color(ctx, dark ? GColorLightGray : GColorDarkGray);
  graphics_draw_text(ctx, title, font, text, GTextOverflowModeTrailingEllipsis,
                     GTextAlignmentCenter, nullptr);
  const GSize size = graphics_text_layout_get_max_used_size(
      ctx, title, font, text, GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);
  const int16_t line_w = (rect->size.w - size.w) / 2 - TITLE_GAP;
  if (line_w >= MIN_LINE_W) {
    graphics_fill_rect(ctx, &GRect(rect->origin.x, line_y, line_w, 1));
    graphics_fill_rect(ctx, &GRect(rect->origin.x + rect->size.w - line_w, line_y, line_w, 1));
  }
}
