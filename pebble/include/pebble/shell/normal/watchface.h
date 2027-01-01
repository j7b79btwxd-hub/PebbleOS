/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <pbl/util/uuid.h>

#include <pebble/process_management/app_install_manager.h>
#include <pebble/services/compositor/compositor.h>
#include <pebble/services/device_mode.h>

void watchface_init(void);

void watchface_handle_button(ButtonId id, bool down);

//! Change the watchface that the current mode shows
//! @param id INSTALL_ID_INVALID if that one does not work: no mode keeps it
void watchface_set_default_install_id(AppInstallId id);

//! @return The watchface of the current mode
AppInstallId watchface_get_default_install_id(void);

//! @return The watchface chosen for a mode, or INSTALL_ID_INVALID if it follows Normal, also
//! because the watchface is not installed anymore
AppInstallId watchface_get_for_mode(DeviceMode mode);
//! @param id INSTALL_ID_INVALID to follow Normal
void watchface_set_for_mode(DeviceMode mode, AppInstallId id);

//! The user picked a watchface, on the watch or the phone, and it is starting. It is for the
//! current mode, then a popup asks if it is for all modes when that makes a difference.
void watchface_handle_picked(AppInstallId id);

//! Show the watchface of the mode when the mode changes
void watchface_modes_init(void);

void watchface_launch_default(const CompositorTransition *animation);

void watchface_start_low_power(void);

void watchface_reset_click_manager(void);

//! Open what a button is set to in Quick Launch
//! @return False if that is nothing
bool watchface_quick_launch(AppInstallId app_id, ButtonId button);

//! Open the most recent app where it was left
//! @param except App to skip, or NULL
//! @return False if there is none
bool watchface_launch_last_app(const Uuid *except);
