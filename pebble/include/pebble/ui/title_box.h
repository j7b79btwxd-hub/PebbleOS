/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <pebble/applib/app_timer.h>
#include <pebble/graphics/ui/layer.h>

//! A box with a few words, shown over a window for a moment. For a change that nothing else on
//! screen names, e.g. from a tap or a slide. It stays for as long as its words take to read.
typedef struct TitleBox {
  Layer layer;
  const char *title;
  const char *text;
  AppTimer *timer;  //!< runs while the box is shown
  GRect frame;      //!< as last drawn
  int16_t center_y; //!< Optional. Middle of a thinner box, instead of a bit above the center.
  //! Optional. The time was up, or the box was dismissed.
  void (*hidden)(void *context);
  void *context;
} TitleBox;

//! Add the box on top of the layers of a window, hidden
void title_box_init(TitleBox *box, Layer *root);

//! The box translates the texts.
//! @param title Has to stay valid
//! @param text Below the title, may be NULL. Has to stay valid.
void title_box_show(TitleBox *box, const char *title, const char *text);

//! For the handlers of Back and Select, which do nothing else if this hid the box
//! @return True if the box was shown
bool title_box_dismiss(TitleBox *box);

//! As title_box_dismiss(), for a tap: only if it is on the box
//! @param point In the coordinates of the window
bool title_box_dismiss_at(TitleBox *box, GPoint point);

void title_box_deinit(TitleBox *box);
