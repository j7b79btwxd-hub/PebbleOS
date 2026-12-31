/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <stdint.h>

#include <pbl/wire/wire.h>

#include <pebble/core/pebble_tasks.h>

//! @file app_keyboard.h
//! The system's keyboard over an installed app that asks for dictation. It is a modal of the
//! system, as apps may not read what it needs. Apps use it with the sys_app_keyboard_ syscalls.

//! Longest text for an app that sets no limit, including its end
#define APP_KEYBOARD_MAX_SIZE 1024

//! Notified with the id from sys_app_keyboard_open() once the keyboard is gone. The text, if any,
//! is read with sys_app_keyboard_get_text().
PBL_WIRE_CHANNEL_DECLARE(app_keyboard_chan);

//! Close the keyboard of an app that exits.
void app_keyboard_process_cleanup(PebbleTask task);
