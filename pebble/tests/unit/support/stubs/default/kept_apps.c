/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/kernel/compiler.h>

#include <pebble/process_management/kept_apps.h>

bool PBL_WEAK kept_apps_set(const Uuid *uuid, bool keep) {
  return true;
}

bool PBL_WEAK kept_apps_contains(const Uuid *uuid) {
  return false;
}

bool PBL_WEAK kept_apps_any(void) {
  return false;
}
