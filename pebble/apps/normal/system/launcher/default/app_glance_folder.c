/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "app_glance_folder.h"

#include "app_glance_structured.h"
#include "folder_icon.h"

#include <stdio.h>
#include <string.h>

#include <pbl/i18n/i18n.h>
#include <pbl/kernel/assert.h>
#include <pbl/kernel/compiler.h>
#include <pbl/util/struct.h>

#include <pebble/applib/app_malloc.h>

typedef struct LauncherAppGlanceLabel {
  char title[APP_NAME_SIZE_BYTES];
  char subtitle[APP_NAME_SIZE_BYTES];
  KinoReel *icon;
} LauncherAppGlanceLabel;

static KinoReel *prv_get_icon(LauncherAppGlanceStructured *structured_glance) {
  LauncherAppGlanceLabel *label = launcher_app_glance_structured_get_data(structured_glance);
  return PBL_NULL_SAFE_FIELD_ACCESS(label, icon, nullptr);
}

static const char *prv_get_title(LauncherAppGlanceStructured *structured_glance) {
  LauncherAppGlanceLabel *label = launcher_app_glance_structured_get_data(structured_glance);
  return PBL_NULL_SAFE_FIELD_ACCESS(label, title, nullptr);
}

static void prv_subtitle_update([[maybe_unused]] GContext *ctx, [[maybe_unused]] GTextNode *node,
                                [[maybe_unused]] const GRect *box,
                                [[maybe_unused]] const GTextNodeDrawConfig *config,
                                [[maybe_unused]] bool render, char *buffer, size_t buffer_size,
                                void *user_data) {
  LauncherAppGlanceStructured *structured_glance = user_data;
  LauncherAppGlanceLabel *label = launcher_app_glance_structured_get_data(structured_glance);
  if (label) {
    strncpy(buffer, label->subtitle, buffer_size);
    buffer[buffer_size - 1] = '\0';
  }
}

static GTextNode *prv_create_subtitle_node(LauncherAppGlanceStructured *structured_glance) {
  return launcher_app_glance_structured_create_subtitle_text_node(structured_glance,
                                                                  prv_subtitle_update);
}

static void prv_destructor(LauncherAppGlanceStructured *structured_glance) {
  LauncherAppGlanceLabel *label = launcher_app_glance_structured_get_data(structured_glance);
  if (label) {
    kino_reel_destroy(label->icon);
  }
  app_free(label);
}

static const LauncherAppGlanceStructuredImpl s_label_impl = {
  .get_icon = prv_get_icon,
  .get_title = prv_get_title,
  .create_subtitle_node = prv_create_subtitle_node,
  .destructor = prv_destructor,
};

static LauncherAppGlance *prv_label_create(const char *title, const char *subtitle, KinoReel *icon,
                                           int16_t round_inset) {
  LauncherAppGlanceLabel *label = app_zalloc_check(sizeof(*label));
  strncpy(label->title, title, sizeof(label->title) - 1);
  strncpy(label->subtitle, subtitle, sizeof(label->subtitle) - 1);
  label->icon = icon;

  // Not an app, so it has no uuid and no timeline slices
  static Uuid s_no_uuid;
  const bool should_consider_slices = false;
  LauncherAppGlanceStructured *structured_glance = launcher_app_glance_structured_create(
      &s_no_uuid, &s_label_impl, should_consider_slices, label);
  PBL_ASSERTN(structured_glance);
  structured_glance->glance.round_inset = round_inset;
  return &structured_glance->glance;
}

LauncherAppGlance *launcher_app_glance_folder_create(const char *name, uint16_t num_apps,
                                                     int16_t round_inset) {
  char subtitle[APP_NAME_SIZE_BYTES];
  char format[24];
  pbl_i18n_get_with_buffer(num_apps == 1 ? pbl_i18n_noop("%u app") : pbl_i18n_noop("%u apps"),
                           format, sizeof(format));
  snprintf(subtitle, sizeof(subtitle), format, (unsigned)num_apps);
  return prv_label_create(name, subtitle, folder_icon_create(), round_inset);
}
