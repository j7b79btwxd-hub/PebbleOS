/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <pbl/util/uuid.h>

#include <pebble/graphics/ui/click.h>
#include <pebble/process_management/app_install_types.h>

//! The action that opens the last used app
#define QUICK_LAUNCH_LAST_APP_UUID \
  {0x5b, 0x1d, 0x3c, 0x52, 0x8e, 0x0f, 0x4a, 0x6b, 0x93, 0x27, 0x4d, 0xc8, 0x71, 0x0a, 0xe6, 0x95}

bool quick_launch_is_enabled(ButtonId button);
AppInstallId quick_launch_get_app(ButtonId button);
void quick_launch_set_app(ButtonId button, AppInstallId app_id);
void quick_launch_set_enabled(ButtonId button, bool enabled);
void quick_launch_set_quick_launch_setup_opened(uint8_t version);
uint8_t quick_launch_get_quick_launch_setup_opened(void);

bool quick_launch_single_click_is_enabled(ButtonId button);
AppInstallId quick_launch_single_click_get_app(ButtonId button);
void quick_launch_single_click_set_app(ButtonId button, AppInstallId app_id);
void quick_launch_single_click_set_enabled(ButtonId button, bool enabled);

//! Two quick presses. The first one keeps its own action.
bool quick_launch_double_click_is_enabled(ButtonId button);
AppInstallId quick_launch_double_click_get_app(ButtonId button);
void quick_launch_double_click_set_app(ButtonId button, AppInstallId app_id);
void quick_launch_double_click_set_enabled(ButtonId button, bool enabled);

//! Two quick presses of Back also work in every app, whatever the app does with Back
bool quick_launch_double_back_in_apps_is_enabled(void);
void quick_launch_double_back_in_apps_set_enabled(bool enabled);

bool quick_launch_combo_back_up_is_enabled(void);
AppInstallId quick_launch_combo_back_up_get_app(void);

bool quick_launch_combo_up_down_is_enabled(void);
AppInstallId quick_launch_combo_up_down_get_app(void);
