/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <pebble/applib/app_timer.h>
#include <pebble/graphics/ui/layer.h>

//! A box with a few words, shown over a window for a moment. For a change that nothing else on
//! screen names, e.g. from a tap or a slide. It takes no touch and needs no answer.
typedef struct TitleBox {
  Layer layer;
  const char *title;
  const char *text;
  AppTimer *timer;
} TitleBox;

//! Add the box on top of the layers of a window, hidden
void title_box_init(TitleBox *box, Layer *root);

//! @param title Has to stay valid
void title_box_show(TitleBox *box, const char *title);

//! As title_box_show(), with a text below the title, and longer to leave time to read it
//! @param text Has to stay valid
void title_box_show_text(TitleBox *box, const char *title, const char *text);

void title_box_deinit(TitleBox *box);
