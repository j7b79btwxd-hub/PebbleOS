/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/kernel/compiler.h>
#include <pbl/kernel/malloc.h>

#include <pebble/popups/morning_ui.h>

void PBL_WEAK morning_ui_show(SleepSummary *summary) {
  pbl_free(summary);
}

void PBL_WEAK morning_ui_hide(void) {
}

void PBL_WEAK morning_ui_handle_lock(void) {
}
