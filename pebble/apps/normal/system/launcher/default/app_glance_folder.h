/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <pebble/apps/system/launcher/default/app_glance.h>
#include <pebble/ui/kino/reel.h>

//! Glance for a row that is not an app: a title, with a subtitle on the second line.
//! @param icon Taken by the glance. May be NULL.
//! Destroy it with launcher_app_glance_destroy().
LauncherAppGlance *launcher_app_glance_label_create(const char *title, const char *subtitle,
                                                    KinoReel *icon, int16_t round_inset);

//! Glance for a launcher folder: the folder name, with the number of apps on the second line.
//! Destroy it with launcher_app_glance_destroy().
LauncherAppGlance *launcher_app_glance_folder_create(const char *name, uint16_t num_apps,
                                                     int16_t round_inset);
