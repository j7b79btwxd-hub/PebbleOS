/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <pebble/applib/graphics/gtypes.h>
#include <pebble/services/device_mode.h>

//! Popups with the settings of a mode, for the control center and the settings

const char *mode_settings_get_mode_name(DeviceMode mode);

//! What the display shows, and what lights it
void mode_settings_push_screen(DeviceMode mode);

//! What vibrates and what makes a sound
void mode_settings_push_noise(DeviceMode mode);

//! Icons of about 24 px around a center, in the colors that are set
void mode_settings_draw_screen_icon(GContext *ctx, GPoint center);
void mode_settings_draw_noise_icon(GContext *ctx, GPoint center);
