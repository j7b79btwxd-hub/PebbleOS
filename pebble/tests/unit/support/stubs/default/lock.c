/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/kernel/compiler.h>

#include <pebble/apps/system/lock_app.h>

const PebbleProcessMd *PBL_WEAK lock_app_get_app_info(void) {
  static const PebbleProcessMdSystem s_md = {.common.uuid = {0x9b}};
  return &s_md.common;
}
