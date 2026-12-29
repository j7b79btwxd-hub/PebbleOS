/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <pebble/process_management/pebble_process_md.h>

//! Launch arguments, with APP_LAUNCH_USER: Back goes to where the control center was opened from
#define CONTROL_CENTER_ARGS_BACK_CLOSES ((const void *)1)

//! @return The process metadata for the control center menu. Back from it returns to the app
//! launcher, unless the arguments above are given.
const PebbleProcessMd *control_center_app_get_info(void);
