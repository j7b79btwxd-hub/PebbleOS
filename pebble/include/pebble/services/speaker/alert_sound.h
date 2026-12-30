/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

//! Short sounds of alerts. Alarms have their own, see alarm_tones.h.
//! The caller checks alerts_should_sound_for_type() first.

void alert_sound_play_notification(void);

//! One ring of a phone call
void alert_sound_play_ring(void);
