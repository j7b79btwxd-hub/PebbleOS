/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <pebble/applib/graphics/gtypes.h>
#include <pebble/graphics/ui/layer.h>
#include <pebble/graphics/ui/menu_layer.h>
#include <pebble/graphics/ui/recognizer/touch_nav.h>
#include <pebble/ui/kino/reel.h>
#include <pebble/ui/tap_area.h>

//! The frame of a window that pops up over what the user was doing: a box in the shape of the
//! display, smaller than it, with a header. The content goes between the frame's two layers, so it
//! can fill the box and still be cut to its shape.

#define POPUP_FRAME_TITLE_LEN 32
#define POPUP_FRAME_NOTE_LEN  16

//! Header with an icon and a title
#define POPUP_FRAME_HEADER_H PBL_IF_ROUND_ELSE(64, 38)

//! Header colors. Each has a light version, with black text, and a dark one, with white text, for
//! dark mode.
typedef enum PopupColor {
  //! The default: a paler or deeper relative of the accent color, that is not taken for a selection
  PopupColorAccent,
  PopupColorGray,
  PopupColorRed,
  PopupColorOrange,
  PopupColorYellow,
  PopupColorGreen,
  PopupColorBlue,
  PopupColorPurple,
  PopupColorAlert, //!< strong red for both themes, with white text
  PopupColorCount,
} PopupColor;

//! What the Back button does, shown next to it
typedef enum PopupBack {
  PopupBackClose,
  PopupBackDelete, //!< delete a character
} PopupBack;

//! A row of the list is held down, or not anymore
typedef void (*PopupListHold)(void *context, GPoint point, bool held);

typedef struct PopupFrame {
  Layer back;  //!< the box and its header; add it before the content
  Layer front; //!< the border and what is around the box; add it after the content
  char note[POPUP_FRAME_NOTE_LEN];
  int16_t header_h;
  PopupColor header_color;
  GColor accent; //!< what PopupColorAccent is made from, GColorClear for the theme's
  PopupBack back_action;
  TapArea back_area;    //!< touching what Back does, does it
  bool header_in_front; //!< the content scrolls under the header
  bool thin_border;     //!< see popup_frame_set_thin_border()
  //! The list of the popup, see popup_frame_attach_list()
  MenuLayer *list;
  TouchNavWidgetNode list_node;
  PopupListHold list_hold;
  void *list_context;
  const ScrollLayer *scroll; //!< see popup_frame_attach_scroll()
  KinoReel *icon;            //!< owned by the frame, may be NULL
  char title[POPUP_FRAME_TITLE_LEN];
} PopupFrame;

//! @param header_h Height of the header. The icon and title are centered in it.
//! @param title Copied. May be NULL for a header that the content draws.
//! @param icon Taken by the frame. May be NULL.
void popup_frame_init(PopupFrame *frame, const GRect *bounds, int16_t header_h, const char *title,
                      KinoReel *icon);

//! Show a short text after the title, in regular letters. Copied.
void popup_frame_set_note(PopupFrame *frame, const char *note);

//! Use another color than the default for the header
void popup_frame_set_header_color(PopupFrame *frame, PopupColor color);

//! Use one of the accent colors instead of the theme's, or GColorClear for the theme's
void popup_frame_set_accent(PopupFrame *frame, GColor accent);

//! Leave less space around the box, for content that needs the room. Call it before the box is
//! used.
void popup_frame_set_thin_border(PopupFrame *frame);

//! Draw the header over the content instead of below it, for content that scrolls
void popup_frame_set_header_in_front(PopupFrame *frame);

//! Tell what the Back button does now. The default is to close.
void popup_frame_set_back_action(PopupFrame *frame, PopupBack action);

//! Fill a part of the screen with the default header color. Text on it uses
//! popup_frame_get_header_fg_color().
void popup_frame_fill_accent_tint(GContext *ctx, const GRect *rect);

//! @return The color for text and icons in the header, black or white
GColor popup_frame_get_header_fg_color(void);

//! Make a list the content of the popup: a touch anywhere scrolls it, and a scroll bar shows where
//! it is. The list has the frame popup_frame_get_list_frame() and is center focused.
//! @param root The root layer of the window, which has the layers of the popup and the list
//! @param hold May be NULL
void popup_frame_attach_list(PopupFrame *frame, MenuLayer *list, Layer *root, PopupListHold hold,
                             void *context);

//! Show a scroll bar for content that scrolls and is not a list. It has the frame
//! popup_frame_get_content().
void popup_frame_attach_scroll(PopupFrame *frame, const ScrollLayer *scroll);

//! Call it before the list is deinitialized
void popup_frame_deinit(PopupFrame *frame);

//! @return The box
GRect popup_frame_get_box(const PopupFrame *frame);

//! @return Where a list goes, partly under the header: its selection is in the middle of the box
GRect popup_frame_get_list_frame(const PopupFrame *frame);

//! @return The part of the box below the header. The sides of a rounded header are higher.
GRect popup_frame_get_content(const PopupFrame *frame);
