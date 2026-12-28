/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/kernel/compiler.h>

#include <pebble/process_management/recent_apps.h>
#include <pebble/services/compositor/compositor.h>

void PBL_WEAK recent_apps_record_launch(const Uuid *uuid) {
}

void PBL_WEAK recent_apps_capture_thumbnail(const Uuid *uuid, const GBitmap *framebuffer) {
}

GBitmap PBL_WEAK compositor_get_app_framebuffer_as_bitmap(void) {
  return (GBitmap){0};
}
