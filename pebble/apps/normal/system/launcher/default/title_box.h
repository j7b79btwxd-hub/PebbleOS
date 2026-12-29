/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <pebble/applib/app_timer.h>
#include <pebble/graphics/ui/layer.h>

//! A box with a few words, shown over a window for a moment
typedef struct TitleBox {
  Layer layer;
  const char *title;
  AppTimer *timer;
} TitleBox;

//! Add the box on top of the layers of a window, hidden
void title_box_init(TitleBox *box, Layer *root);

//! @param title Has to stay valid
void title_box_show(TitleBox *box, const char *title);

void title_box_deinit(TitleBox *box);
