/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/util/size.h>

#include <pebble/services/speaker/alert_sound.h>
#include <pebble/services/speaker/speaker_service.h>

#define ALERT_VOLUME 100
#define NOTE(midi, ms) \
  {.midi_note = (midi), .waveform = SpeakerWaveformSquare, .duration_ms = (ms), .velocity = 0}

static const SpeakerNote s_notification[] = {NOTE(76, 90), NOTE(0, 40), NOTE(83, 160)};

static const SpeakerNote s_battery[] = {NOTE(72, 90), NOTE(76, 120)};

static const SpeakerNote s_ring[] = {
  NOTE(79, 120), NOTE(83, 120), NOTE(79, 120), NOTE(83, 120), NOTE(0, 160),
  NOTE(79, 120), NOTE(83, 120), NOTE(79, 120), NOTE(83, 120),
};

void alert_sound_play_notification(void) {
  speaker_service_play_note_seq(s_notification, PBL_ARRAY_SIZE(s_notification),
                                SpeakerPriorityNotification, ALERT_VOLUME);
}

void alert_sound_play_battery(void) {
  speaker_service_play_note_seq(s_battery, PBL_ARRAY_SIZE(s_battery), SpeakerPriorityNotification,
                                ALERT_VOLUME);
}

void alert_sound_play_ring(void) {
  speaker_service_play_note_seq(s_ring, PBL_ARRAY_SIZE(s_ring), SpeakerPriorityNotification,
                                ALERT_VOLUME);
}
