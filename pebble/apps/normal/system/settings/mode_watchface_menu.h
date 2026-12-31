/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <pbl/i18n/i18n.h>

#include <pebble/services/device_mode.h>

/// The watchface of a mode, when it has none of its own
#define MODE_WATCHFACE_SAME pbl_i18n_noop("Same as Normal")

//! The list that chooses the watchface of a mode
void mode_watchface_menu_push(DeviceMode mode);
