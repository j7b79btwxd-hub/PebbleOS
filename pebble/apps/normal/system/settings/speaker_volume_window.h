/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <pebble/services/device_mode.h>

//! Push the window that sets the speaker volume of a mode. Each change plays a preview tone;
//! Select saves it.
void speaker_volume_window_push(DeviceMode mode);
