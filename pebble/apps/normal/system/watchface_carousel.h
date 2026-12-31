/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stdbool.h>

#include <pebble/process_management/app_install_types.h>

//! A window to choose a watchface by its picture. They are side by side, at half the size with the
//! name below, or on the full screen with the name over them.

typedef struct WatchfaceCarouselConfig {
  bool full_screen;
  AppInstallId active; //!< selected at first, INSTALL_ID_INVALID for the first card
  //! A card before the watchfaces, NULL for none. Its choice is INSTALL_ID_INVALID.
  const char *first_label;
  AppInstallId first_watchface; //!< the one it has the picture of
  void (*select)(AppInstallId id, void *context);
  void *context;
} WatchfaceCarouselConfig;

//! @return False if the user wants a list instead, so nothing was opened
bool watchface_carousel_push(const WatchfaceCarouselConfig *config);
