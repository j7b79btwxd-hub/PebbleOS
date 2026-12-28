/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "app_glance_folder.h"

#include "app_glance_structured.h"
#include "folder_icon.h"

#include <stdio.h>
#include <string.h>

#include <pbl/kernel/assert.h>
#include <pbl/kernel/compiler.h>
#include <pbl/util/struct.h>

#include <pebble/applib/app_malloc.h>

typedef struct LauncherAppGlanceFolder {
  char title[APP_NAME_SIZE_BYTES];
  char subtitle[APP_NAME_SIZE_BYTES];
  KinoReel *icon;
} LauncherAppGlanceFolder;

static KinoReel *prv_get_icon(LauncherAppGlanceStructured *structured_glance) {
  LauncherAppGlanceFolder *folder = launcher_app_glance_structured_get_data(structured_glance);
  return PBL_NULL_SAFE_FIELD_ACCESS(folder, icon, nullptr);
}

static const char *prv_get_title(LauncherAppGlanceStructured *structured_glance) {
  LauncherAppGlanceFolder *folder = launcher_app_glance_structured_get_data(structured_glance);
  return PBL_NULL_SAFE_FIELD_ACCESS(folder, title, nullptr);
}

static void prv_subtitle_update([[maybe_unused]] GContext *ctx, [[maybe_unused]] GTextNode *node,
                                [[maybe_unused]] const GRect *box,
                                [[maybe_unused]] const GTextNodeDrawConfig *config,
                                [[maybe_unused]] bool render, char *buffer, size_t buffer_size,
                                void *user_data) {
  LauncherAppGlanceStructured *structured_glance = user_data;
  LauncherAppGlanceFolder *folder = launcher_app_glance_structured_get_data(structured_glance);
  if (folder) {
    strncpy(buffer, folder->subtitle, buffer_size);
    buffer[buffer_size - 1] = '\0';
  }
}

static GTextNode *prv_create_subtitle_node(LauncherAppGlanceStructured *structured_glance) {
  return launcher_app_glance_structured_create_subtitle_text_node(structured_glance,
                                                                  prv_subtitle_update);
}

static void prv_destructor(LauncherAppGlanceStructured *structured_glance) {
  LauncherAppGlanceFolder *folder = launcher_app_glance_structured_get_data(structured_glance);
  if (folder) {
    kino_reel_destroy(folder->icon);
  }
  app_free(folder);
}

static const LauncherAppGlanceStructuredImpl s_folder_impl = {
  .get_icon = prv_get_icon,
  .get_title = prv_get_title,
  .create_subtitle_node = prv_create_subtitle_node,
  .destructor = prv_destructor,
};

LauncherAppGlance *launcher_app_glance_folder_create(const char *name, uint16_t num_apps,
                                                     int16_t screen_center_y) {
  LauncherAppGlanceFolder *folder = app_zalloc_check(sizeof(*folder));
  strncpy(folder->title, name, sizeof(folder->title) - 1);
  snprintf(folder->subtitle, sizeof(folder->subtitle), "%u %s", (unsigned)num_apps,
           num_apps == 1 ? "app" : "apps");

  folder->icon = folder_icon_create();

  // Folders are not apps, so they have no uuid and no timeline slices
  static Uuid s_no_uuid;
  const bool should_consider_slices = false;
  LauncherAppGlanceStructured *structured_glance = launcher_app_glance_structured_create(
      &s_no_uuid, &s_folder_impl, should_consider_slices, folder);
  PBL_ASSERTN(structured_glance);
  structured_glance->glance.screen_center_y = screen_center_y;
  return &structured_glance->glance;
}
