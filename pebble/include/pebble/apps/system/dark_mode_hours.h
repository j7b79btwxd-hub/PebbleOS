/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stddef.h>

#include <pebble/services/device_mode.h>

//! Open a window to choose the dark mode hours of a mode
void dark_mode_hours_push(DeviceMode mode);

//! Write the hours of a mode as "<from> - <to>"
void dark_mode_hours_format(DeviceMode mode, char *buf, size_t buf_size);
