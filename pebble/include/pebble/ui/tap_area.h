/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <pebble/graphics/ui/layer.h>
#include <pebble/graphics/ui/recognizer/swipe.h>
#include <pebble/graphics/ui/recognizer/touch_nav.h>

//! Gives a layer that draws its own controls the point of a tap, instead of a Select press.
typedef struct TapArea {
  TouchNavWidgetNode node;
  //! @param point In screen coordinates
  void (*tap)(GPoint point, void *context);
  //! Optional. A finger held still, in place of the tap. Without it, that is a tap.
  void (*long_press)(GPoint point, void *context);
  void (*swipe)(SwipeDirection direction, void *context);
  //! Optional. @return True to get the points of a touch that starts there through trace, instead
  //! of a tap or a swipe
  bool (*trace_can_start)(GPoint point, void *context);
  void (*trace)(GPoint point, bool lifted, void *context);
  void *context;
} TapArea;

//! Set the callbacks and the context, then call this. Does nothing without a touchscreen.
void tap_area_init(TapArea *area, Layer *layer);

void tap_area_deinit(TapArea *area);
