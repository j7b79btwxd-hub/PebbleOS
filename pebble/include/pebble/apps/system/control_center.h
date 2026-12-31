/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <pebble/process_management/pebble_process_md.h>

//! @return The process metadata for the control center menu. Back from it returns to the app
//! launcher, unless it was opened with EDGE_SWIPE_LAUNCH_ARGS.
const PebbleProcessMd *control_center_app_get_info(void);
