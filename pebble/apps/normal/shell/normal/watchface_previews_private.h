/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stdbool.h>

#include <pebble/process_management/app_install_types.h>

// Between the pictures and the code that starts all watchfaces for them. Main task only.

//! @return False if there is no picture to take of this app
bool watchface_previews_generate_app_started(AppInstallId id, bool crashed);

//! @return False while something covers the window that asks to wait
bool watchface_previews_can_take(void);

//! @return True if the next app to start is a watchface that starts only for its picture
bool watchface_previews_can_take_next(void);

//! A watchface changed, so the ones that had no picture may have one now. From any task.
void watchface_previews_retry_failed(void);

//! The watchface that was started for its picture is done
void watchface_previews_generated(bool success);
