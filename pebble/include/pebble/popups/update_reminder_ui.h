/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

//! Tell that there may be a new firmware, with a QR code to the post about it. Without light or
//! vibration. Does nothing while the last one is still on screen. Call on KernelMain.
//! @param days Days since the install, 7 or more. Shown in weeks after two weeks.
void update_reminder_ui_show(int days);
