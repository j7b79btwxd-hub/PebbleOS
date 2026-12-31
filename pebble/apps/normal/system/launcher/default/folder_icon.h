/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <pebble/ui/kino/reel.h>

//! @return A folder in the style and size of the app icons, or NULL on black and white displays.
//!         Destroy it with kino_reel_destroy().
KinoReel *folder_icon_create(void);
