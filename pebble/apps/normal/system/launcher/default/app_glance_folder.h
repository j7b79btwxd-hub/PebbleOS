/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <pebble/apps/system/launcher/default/app_glance.h>

//! Glance for a launcher folder: the folder name, with the number of apps on the second line.
//! Destroy it with launcher_app_glance_destroy().
LauncherAppGlance *launcher_app_glance_folder_create(const char *name, uint16_t num_apps,
                                                     int16_t screen_center_y);
