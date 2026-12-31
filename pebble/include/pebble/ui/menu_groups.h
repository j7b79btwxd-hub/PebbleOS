/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stdint.h>

#include <pebble/applib/graphics/gtypes.h>
#include <pebble/graphics/ui/menu_layer.h>

//! Groups the items of a flat list under subtitles, as the sections of a MenuLayer.

#define MENU_GROUPS_TITLE_H 26
#define MENU_GROUPS_LINE_H  11

typedef struct MenuGroups {
  uint16_t num_items;
  //! Optional. @return What is above an item: the title of a new group, "" for a line without a
  //! title, or NULL when the item goes on with the group.
  const char *(*get_header)(uint16_t item, void *context);
  void *context;
} MenuGroups;

uint16_t menu_groups_get_num_sections(const MenuGroups *groups);
uint16_t menu_groups_get_num_rows(const MenuGroups *groups, uint16_t section);
uint16_t menu_groups_get_item(const MenuGroups *groups, MenuIndex index);
MenuIndex menu_groups_get_index(const MenuGroups *groups, uint16_t item);

int16_t menu_groups_get_header_height(const MenuGroups *groups, uint16_t section);

//! Draw a title in the middle with a line on each side, or only a line
//! @param rect Where it goes, as wide as the lines
void menu_groups_draw_header(GContext *ctx, const GRect *rect, const char *title);
