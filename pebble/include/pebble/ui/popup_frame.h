/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <pebble/graphics/ui/layer.h>
#include <pebble/ui/kino/reel.h>

//! The frame of a window that pops up over what the user was doing: a box in the shape of the
//! display, smaller than it, with a header. The content goes between the frame's two layers, so it
//! can fill the box and still be cut to its shape.

#define POPUP_FRAME_TITLE_LEN 32
#define POPUP_FRAME_NOTE_LEN  16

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
  PopupColorCount,
} PopupColor;

//! What the Back button does, shown next to it
typedef enum PopupBack {
  PopupBackClose,
  PopupBackDelete, //!< delete a character
} PopupBack;

typedef struct PopupFrame {
  Layer back;  //!< the box and its header; add it before the content
  Layer front; //!< the border and what is around the box; add it after the content
  char note[POPUP_FRAME_NOTE_LEN];
  int16_t header_h;
  PopupColor header_color;
  PopupBack back_action;
  bool header_in_front; //!< the content scrolls under the header
  KinoReel *icon;       //!< owned by the frame, may be NULL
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

//! Draw the header over the content instead of below it, for content that scrolls
void popup_frame_set_header_in_front(PopupFrame *frame);

//! Tell what the Back button does now. The default is to close.
void popup_frame_set_back_action(PopupFrame *frame, PopupBack action);

//! Fill a part of the screen with the default header color. Text on it uses
//! popup_frame_get_header_fg_color().
void popup_frame_fill_accent_tint(GContext *ctx, const GRect *rect);

//! @return The color for text and icons in the header, black or white
GColor popup_frame_get_header_fg_color(void);

void popup_frame_deinit(PopupFrame *frame);

//! @return The box
GRect popup_frame_get_box(const PopupFrame *frame);

//! @return The part of the box below the header. The sides of a rounded header are higher.
GRect popup_frame_get_content(const PopupFrame *frame);
