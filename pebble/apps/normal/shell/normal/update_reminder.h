/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

//! Shows a popup from time to time, to look for a new firmware. Must be called on Main after the
//! shell prefs are initialized.
void update_reminder_init(void);
