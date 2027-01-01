/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <pebble/apps/system/settings/menu.h>
#include <pebble/services/device_mode.h>

const SettingsModuleMetadata *settings_modes_get_info(void);

//! Open the page of a mode
void settings_modes_push_page(DeviceMode mode);
