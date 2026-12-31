/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <pebble/process_management/pebble_process_md.h>

const PebbleProcessMd *lock_app_get_app_info(void);

//! Passcode setup: enter a new PIN twice. Used by the Passcode settings.
const PebbleProcessMd *lock_app_get_setup_info(void);
