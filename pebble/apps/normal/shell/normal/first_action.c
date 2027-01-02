/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/util/bits.h>

#include <pebble/process_management/app_manager.h>
#include <pebble/services/awake.h>
#include <pebble/services/vibe_pattern.h>
#include <pebble/shell/normal/first_action.h>
#include <pebble/shell/prefs.h>
#include <pebble/ui/modals/modal_manager.h>
#include <shell/system_app_ids.auto.h>

//! Two light ticks, unlike any other vibration
#define TICK_SCALE  100
#define TICK_GAP_MS 80

//! Buttons whose press was blocked, and that are still held
static uint8_t s_blocked_buttons;

//! Calls and alarms can be stopped without looking
static bool prv_is_urgent(void) {
  const ModalPriority priority = modal_manager_get_focused_priority();
  return priority == ModalPriorityPhone || priority == ModalPriorityAlarm;
}

bool first_action_is_blocked(void) {
  return shell_prefs_get_first_action() != FirstActionInteract && !awake_is_seen() &&
         !prv_is_urgent();
}

//! The controls of the Music app are often used without looking. Back is not one of them.
static bool prv_is_music_control(ButtonId button) {
  return button != BUTTON_ID_BACK && modal_manager_get_focused_priority() == ModalPriorityInvalid &&
         app_manager_get_current_app_id() == APP_ID_MUSIC;
}

static bool prv_block(void) {
  if (!first_action_is_blocked()) {
    return false;
  }
  if (shell_prefs_get_first_action() == FirstActionVibrate) {
    vibe_pattern_enqueue_effect(VibeEffect_Tick, TICK_SCALE);
    vibe_pattern_enqueue_step(TICK_GAP_MS, false);
    vibe_pattern_enqueue_effect(VibeEffect_Tick, TICK_SCALE);
    vibe_pattern_trigger_start();
  }
  return true;
}

bool first_action_handle_button(ButtonId button, bool down) {
  const uint8_t bit = PBL_BIT(button);
  if (down) {
    if (!prv_is_music_control(button) && prv_block()) {
      s_blocked_buttons |= bit;
      return true;
    }
    s_blocked_buttons &= ~bit;
    return false;
  }
  const bool blocked = (s_blocked_buttons & bit) != 0;
  s_blocked_buttons &= ~bit;
  return blocked;
}

bool first_action_handle_touch(void) {
  return prv_block();
}
