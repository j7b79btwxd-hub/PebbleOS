/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <pebble/services/device_mode.h>

//! The popups that choose how the automatic brightness of a mode follows the ambient light

//! A menu with the curves. Choosing one also sets the brightness of the mode to Auto.
void auto_curve_menu_push(DeviceMode mode);

//! The list of levels that make the custom curve of a mode. Saving it also selects the curve.
void auto_curve_editor_push(DeviceMode mode);

//! @return The name of a curve, to show to the user
const char *auto_curve_get_name(ModeCurve curve);

//! @return The name of what the maximum does to the curves, to show to the user
const char *auto_curve_get_max_name(void);
