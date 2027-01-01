/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <pebble/apps/system/settings/menu.h>

const SettingsModuleMetadata *settings_system_get_info(void);

//! Show a dialog that shuts the watch down if the user confirms
void settings_system_ask_shut_down(void);
