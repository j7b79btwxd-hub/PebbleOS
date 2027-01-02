/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <pebble/graphics/ui/window_stack.h>
#include <pebble/ui/kino/reel.h>
#include <pebble/ui/modals/modal_manager.h>
#include <pebble/ui/popup_frame.h>

//! A short menu that pops up for something on screen, e.g. from a long press.

//! Something to know about the items, with the yellow dot of the ones that are overridden
typedef struct PopupNotice {
  const char *title; //!< one line
  const char *text;  //!< up to two lines
} PopupNotice;

//! The popup translates the texts, so constants only need pbl_i18n_noop().
typedef struct PopupMenuConfig {
  //! @return The label of an item. It is used right away, so it need not stay valid.
  const char *(*get_label)(uint16_t index, void *context);
  //! Optional. @return True if the label is a name, e.g. from the user, which is not translated
  bool (*is_name)(uint16_t index, void *context);
  //! Optional. @return A bit for each character of the label to mark in yellow, from the lowest
  uint32_t (*get_marks)(uint16_t index, void *context);
  //! The title is a name too
  bool title_is_name;
  //! Optional. @return The value of an item that is a setting, shown next to its label,
  //! or under it if it does not fit there
  const char *(*get_value)(uint16_t index, void *context);
  //! Optional. @return The title of the group that starts with an item, "" for only a line, or NULL
  const char *(*get_header)(uint16_t index, void *context);
  //! Optional. @return A short text shown after the title, read when the popup opens
  const char *(*get_note)(void *context);
  //! Optional. @return True for an item that low power mode overrides for now. It is drawn lighter,
  //! with a yellow dot, and cannot be changed. The highlight is gray on it.
  bool (*is_overridden)(uint16_t index, void *context);
  //! Optional. @return True for an item that is not available. It is like an overridden one,
  //! without the dot.
  bool (*is_disabled)(uint16_t index, void *context);
  //! Optional. @return What the first item shows instead of a label and a value, or NULL if it is
  //! like the others. It is only to read. The answer must not change while the popup is open.
  const PopupNotice *(*get_notice)(void *context);
  //! An item was selected.
  //! @return True to close the popup, false to keep it open, e.g. to change the value again
  bool (*select)(uint16_t index, void *context);
  //! Optional. @return How many items there are now, when a selection can change it
  uint16_t (*get_count)(void *context);
  //! Optional. Back was pressed. @return False to keep the popup open, e.g. to ask something first
  bool (*can_close)(void *context);
  //! Optional. The popup closed, with or without a selection: free the context.
  void (*closed)(void *context);
  //! Optional. Color of the header, made from the accent color if not set.
  PopupColor header_color;
  //! Optional. @return The accent color to use while an item is selected, GColorClear for the
  //! theme's
  GColor (*get_accent)(uint16_t index, void *context);
} PopupMenuConfig;

//! Draw characters of a text again on yellow, where it was drawn from the left.
//! @param marks A bit for each character, from the lowest
//! @param background What the text is on, which the yellow has to differ from
//! @param top Of the yellow, from the top of the text
void popup_menu_draw_marks(GContext *ctx, const char *text, GFont font, GPoint origin,
                           uint32_t marks, GColor background, int16_t top, int16_t height);

//! @param title Name of what the menu is for. Copied.
//! @param icon Its icon, taken by the popup. May be NULL.
//! @param config Must stay valid while the popup is open, e.g. static
void popup_menu_push(const char *title, KinoReel *icon, uint16_t num_items,
                     const PopupMenuConfig *config, void *context);

//! As popup_menu_push(), with an item other than the first selected
void popup_menu_push_selected(const char *title, KinoReel *icon, uint16_t num_items,
                              uint16_t selected, const PopupMenuConfig *config, void *context);

//! As popup_menu_push_selected(), on the window stack of the window that opens it.
//! @return The window of the popup, valid until it closes
Window *popup_menu_push_on(WindowStack *stack, const char *title, uint16_t num_items,
                           uint16_t selected, const PopupMenuConfig *config, void *context);

//! As popup_menu_push(), over the running app. Only from the main task.
void popup_menu_push_modal(const char *title, uint16_t num_items, const PopupMenuConfig *config,
                           void *context, ModalPriority priority);
