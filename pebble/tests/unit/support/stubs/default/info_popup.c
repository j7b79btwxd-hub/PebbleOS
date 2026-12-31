/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/kernel/compiler.h>

#include <pebble/popups/info_popup.h>

void PBL_WEAK info_popup_show(const char *title, const char *text) {
}

bool PBL_WEAK info_popup_handle_button(ButtonId id, bool down) {
  return false;
}

bool PBL_WEAK info_popup_handle_touch(const TouchEvent *touch) {
  return false;
}
