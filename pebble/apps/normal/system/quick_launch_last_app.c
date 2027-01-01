/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

//! The "Last App" Quick Launch action. The shell opens the last used app in its place.

#include "quick_launch_last_app.h"

#include <pbl/i18n/i18n.h>

#include <pebble/shell/normal/quick_launch.h>

static void prv_main(void) {
  // Never runs; the shell launches another app.
}

const PebbleProcessMd *quick_launch_last_app_get_app_info(void) {
  static const PebbleProcessMdSystem s_app_info = {
    .common =
        {
          .main_func = &prv_main,
          .uuid = QUICK_LAUNCH_LAST_APP_UUID,
          .visibility = ProcessVisibilityQuickLaunch,
        },
    /// Quick Launch action that opens the last used app.
    .name = pbl_i18n_noop("Last App"),
  };
  return &s_app_info.common;
}
