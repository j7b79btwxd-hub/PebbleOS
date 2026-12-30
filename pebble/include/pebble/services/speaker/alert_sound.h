/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

//! Short sounds of alerts. Alarms have their own, see alarm_tones.h.
//! The caller checks that the mode allows them.

void alert_sound_play_notification(void);

//! The charger was plugged, or the battery is low
void alert_sound_play_battery(void);

//! One ring of a phone call
void alert_sound_play_ring(void);
