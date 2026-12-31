/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/kernel/compiler.h>

#include <pebble/process_management/launch_history.h>

void PBL_WEAK launch_history_record(const Uuid *uuid) {
}

void PBL_WEAK launch_history_record_install(const Uuid *uuid) {
}

void PBL_WEAK launch_history_forget(const Uuid *uuid) {
}

int PBL_WEAK launch_history_rank(const Uuid *uuid) {
  return -1;
}
