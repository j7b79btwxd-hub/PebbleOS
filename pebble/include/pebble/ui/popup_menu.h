/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <pebble/ui/kino/reel.h>
#include <pebble/ui/popup_frame.h>

//! A short menu that pops up for something on screen, e.g. from a long press.

typedef struct PopupMenuConfig {
  //! @return The label of an item. It is used right away, so it need not stay valid.
  const char *(*get_label)(uint16_t index, void *context);
  //! Optional. @return The value of an item that is a setting, shown next to its label
  const char *(*get_value)(uint16_t index, void *context);
  //! Optional. @return A short text shown after the title, read when the popup opens
  const char *(*get_note)(void *context);
  //! An item was selected.
  //! @return True to close the popup, false to keep it open, e.g. to change the value again
  bool (*select)(uint16_t index, void *context);
  //! Optional. The popup closed, with or without a selection: free the context.
  void (*closed)(void *context);
  //! Optional. Color of the header, gray if not set.
  PopupColor header_color;
} PopupMenuConfig;

//! @param title Name of what the menu is for. Copied.
//! @param icon Its icon, taken by the popup. May be NULL.
//! @param config Must stay valid while the popup is open, e.g. static
void popup_menu_push(const char *title, KinoReel *icon, uint16_t num_items,
                     const PopupMenuConfig *config, void *context);
