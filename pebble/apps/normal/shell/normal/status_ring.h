/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

//! Shows the state of the watch as a colored ring around the display, following the battery, low
//! power mode, whether the watch is asleep or locked, and the preference. Must be called on Main
//! after the shell prefs are initialized.
void status_ring_init(void);

//! Call when the preference changes, from any task
void status_ring_prefs_changed(void);
