/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <errno.h>

#include <pbl/cron/cron.h>
#include <pbl/i18n/i18n.h>
#include <pbl/kernel/syscall.h>
#include <pbl/kernel/work.h>
#include <pbl/logging/logging.h>
#include <pbl/util/math.h>
#include <pbl/util/time.h>
#include <pbl/util/units.h>

#include <pebble/process_state/app_state/app_state.h>
#include <pebble/services/clock.h>
#include <pebble/services/device_mode.h>
#include <pebble/services/notifications/alerts_preferences.h>
#include <pebble/services/notifications/alerts_preferences_private.h>
#include <pebble/services/notifications/do_not_disturb.h>
#include <pebble/services/notifications/do_not_disturb_toggle.h>
#include <pebble/services/notifications/schedule_slot.h>
#include <pebble/services/time.h>
#include <pebble/services/timeline/calendar.h>
#include <pebble/ui/action_toggle.h>
#include <pebble/ui/app_window_stack.h>
#include <pebble/ui/dialogs/actionable_dialog.h>
#include <pebble/ui/dialogs/dialog.h>
#include <pebble/ui/dialogs/expandable_dialog.h>
#include <pebble/ui/modals/modal_manager.h>
#include <pebble/ui/window_manager.h>
#include <resource/resource_ids.auto.h>

PBL_LOG_MODULE_DECLARE(service_notifications, CONFIG_SERVICE_NOTIFICATIONS_LOG_LEVEL);

typedef struct DoNotDisturbData {
  bool is_in_schedule_period;
  bool manually_override_dnd;
  bool was_active;
} DoNotDisturbData;

static DoNotDisturbData s_data;

static ScheduleSlotJobs s_schedule_jobs[DND_NUM_SCHEDULE_SLOTS];

static bool prv_is_smart_dnd_active(void);
static bool prv_is_schedule_active(void);
static void prv_update_schedule_mode(void);

static void prv_update_active_time(bool is_active) {
  if (is_active) {
  } else {
  }
}

PBL_WIRE_CHANNEL_DEFINE(do_not_disturb_chan);

static char *prv_bool_to_string(bool active) {
  return active ? "Active" : "Inactive";
}

static void prv_do_update(void) {
  const bool is_active = do_not_disturb_is_active();
  if (is_active == s_data.was_active) {
    // No change
    return;
  }
  s_data.was_active = is_active;
  PBL_LOG_DBG("Quiet Time: %s", prv_bool_to_string(is_active));
  if (is_active) {
    device_mode_handle_quiet_time_started();
  } else {
    device_mode_handle_quiet_time_ended();
  }
  device_mode_changed();

  prv_update_active_time(is_active);
  pbl_wire_publish(&do_not_disturb_chan, (void *)(uintptr_t)is_active);
}

static void prv_toggle_smart_dnd(void *e_dialog) {
  alerts_preferences_dnd_set_smart_enabled(!alerts_preferences_dnd_is_smart_enabled());
  s_data.manually_override_dnd = false;
  prv_do_update();
}

static void prv_toggle_manual_dnd_from_action_menu(void *e_dialog) {
  do_not_disturb_toggle_push(ActionTogglePrompt_NoPrompt, false /* set_exit_reason */);
}

static void prv_toggle_manual_dnd_from_settings_menu(void *e_dialog) {
  do_not_disturb_set_manually_enabled(!do_not_disturb_is_manually_enabled());
}

static void prv_push_first_use_dialog(const char *msg, DialogCallback dialog_close_cb) {
  DialogCallbacks callbacks = {.unload = dialog_close_cb};
  ExpandableDialog *first_use_dialog = expandable_dialog_create_with_params(
      "DNDFirstUse", RESOURCE_ID_QUIET_TIME, msg, GColorBlack, GColorMediumAquamarine, &callbacks,
      RESOURCE_ID_ACTION_BAR_ICON_CHECK, expandable_dialog_close_cb);
  pbl_i18n_free(msg, &s_data);
  expandable_dialog_push(first_use_dialog,
                         window_manager_get_window_stack(ModalPriorityNotification));
}

static void prv_push_smart_dnd_first_use_dialog(void) {
  const char *msg = pbl_i18n_get(
      "Calendar Aware enables Quiet Time automatically during "
      "calendar events.",
      &s_data);
  prv_push_first_use_dialog(msg, prv_toggle_smart_dnd);
}

static void prv_push_manual_dnd_first_use_dialog(ManualDNDFirstUseSource source) {
  const char *msg = pbl_i18n_get(
      "Press and hold the Back button from a notification to turn "
      "Quiet Time on or off.",
      &s_data);
  if (source == ManualDNDFirstUseSourceActionMenu) {
    prv_push_first_use_dialog(msg, prv_toggle_manual_dnd_from_action_menu);
  } else {
    prv_push_first_use_dialog(msg, prv_toggle_manual_dnd_from_settings_menu);
  }
}

static void prv_try_update_schedule_mode(void *data) {
  const bool clear_override = (bool)(uintptr_t)data;
  if (clear_override) {
    s_data.manually_override_dnd = false;
  }
  prv_update_schedule_mode();
  prv_do_update();
}

static void prv_try_update_schedule_mode_callback(bool clear_manual_override) {
  pbl_sys_work_call(prv_try_update_schedule_mode, (void *)(uintptr_t)clear_manual_override);
}

static void prv_schedule_cron_callback(struct pbl_cron_job *job, void *data) {
  prv_try_update_schedule_mode_callback(true);
}

static void prv_update_schedule_mode(void) {
  struct pbl_tm now;
  clock_get_time_tm(&now);

  bool in_period = false;
  for (unsigned int i = 0; i < DND_NUM_SCHEDULE_SLOTS; i++) {
    schedule_slot_stop_jobs(&s_schedule_jobs[i]);

    DoNotDisturbScheduleSlot slot;
    alerts_preferences_dnd_get_schedule_slot(i, &slot);
    if (!slot.used || !slot.enabled) {
      continue;
    }
    schedule_slot_start_jobs(&s_schedule_jobs[i], &slot, prv_schedule_cron_callback);
    in_period = in_period || schedule_slot_is_in_period(&slot, &now);
  }

  // Coming out of scheduled DND with manual DND on, turning it off
  if (s_data.is_in_schedule_period && !in_period && do_not_disturb_is_manually_enabled()) {
    do_not_disturb_set_manually_enabled(false);
  }
  s_data.is_in_schedule_period = in_period;
  PBL_LOG_DBG("%s scheduled period", s_data.is_in_schedule_period ? "In" : "Out of");
}

static bool prv_is_schedule_active(void) {
  return (s_data.is_in_schedule_period && !s_data.manually_override_dnd);
}

static bool prv_is_smart_dnd_active(void) {
  return (calendar_event_is_ongoing() && do_not_disturb_is_smart_dnd_enabled() &&
          !s_data.manually_override_dnd);
}

///////////////////////////////////////////////////////////////////////////////////////////////////
//! Public Functions
///////////////////////////////////////////////////////////////////////////////////////////////////

PBL_SYSCALL(bool, sys_do_not_disturb_is_active) {
  return do_not_disturb_is_active();
}

bool do_not_disturb_is_active(void) {
  if (do_not_disturb_is_manually_enabled() || prv_is_schedule_active() ||
      prv_is_smart_dnd_active()) {
    return true;
  }
  return false;
}

bool do_not_disturb_is_manually_enabled(void) {
  return alerts_preferences_dnd_is_manually_enabled();
}

void do_not_disturb_set_manually_enabled(bool enable) {
  const bool is_auto_dnd = s_data.is_in_schedule_period || do_not_disturb_is_smart_dnd_enabled();
  const bool was_active = do_not_disturb_is_active();

  alerts_preferences_dnd_set_manually_enabled(enable);
  // Turning the manual DND OFF in an active DND mode overrides the automatic mode
  if (!enable && was_active && is_auto_dnd) {
    s_data.manually_override_dnd = true;
  }
  prv_do_update();
}

void do_not_disturb_toggle_manually_enabled(ManualDNDFirstUseSource source) {
  FirstUseSource first_use_source = (FirstUseSource)source;
  if (!alerts_preferences_check_and_set_first_use_complete(first_use_source)) {
    prv_push_manual_dnd_first_use_dialog(source);
  } else {
    if (source == ManualDNDFirstUseSourceSettingsMenu) {
      prv_toggle_manual_dnd_from_settings_menu(nullptr);
    } else {
      prv_toggle_manual_dnd_from_action_menu(nullptr);
    }
  }
}

bool do_not_disturb_is_smart_dnd_enabled(void) {
  return alerts_preferences_dnd_is_smart_enabled();
}

void do_not_disturb_toggle_smart_dnd(void) {
  if (!alerts_preferences_check_and_set_first_use_complete(FirstUseSourceSmartDND)) {
    prv_push_smart_dnd_first_use_dialog();
  } else {
    prv_toggle_smart_dnd(nullptr);
  }
}

void do_not_disturb_get_schedule_slot(unsigned int index, DoNotDisturbScheduleSlot *slot) {
  alerts_preferences_dnd_get_schedule_slot(index, slot);
}

int do_not_disturb_set_schedule_slot(unsigned int index, const DoNotDisturbScheduleSlot *slot) {
  if (index >= DND_NUM_SCHEDULE_SLOTS || !do_not_disturb_schedule_slot_is_valid(slot)) {
    return -EINVAL;
  }

  DoNotDisturbScheduleSlot current;
  alerts_preferences_dnd_get_schedule_slot(index, &current);
  DoNotDisturbScheduleSlot stored = *slot;
  stored.used = true;
  if (!current.used || do_not_disturb_schedule_slot_get_days(&current) !=
                           do_not_disturb_schedule_slot_get_days(&stored)) {
    stored.legacy = false;
  }
  alerts_preferences_dnd_set_schedule_slot(index, &stored);
  prv_try_update_schedule_mode_callback(true);
  return 0;
}

int do_not_disturb_add_schedule_slot(const DoNotDisturbScheduleSlot *slot) {
  if (!do_not_disturb_schedule_slot_is_valid(slot)) {
    return -EINVAL;
  }

  for (unsigned int i = 0; i < DND_NUM_SCHEDULE_SLOTS; i++) {
    DoNotDisturbScheduleSlot existing;
    alerts_preferences_dnd_get_schedule_slot(i, &existing);
    if (!existing.used) {
      do_not_disturb_set_schedule_slot(i, slot);
      return i;
    }
  }
  return -ENOSPC;
}

void do_not_disturb_delete_schedule_slot(unsigned int index) {
  if (index >= DND_NUM_SCHEDULE_SLOTS) {
    return;
  }

  alerts_preferences_dnd_set_schedule_slot(index, &(DoNotDisturbScheduleSlot){});
  prv_try_update_schedule_mode_callback(true);
}

void do_not_disturb_init(void) {
  s_data = (DoNotDisturbData){
    .was_active = false,
  };
  prv_try_update_schedule_mode((void *)true);
}

void do_not_disturb_handle_clock_change(void) {
  prv_try_update_schedule_mode_callback(false);
}

void do_not_disturb_handle_pref_synced(void) {
  prv_try_update_schedule_mode_callback(false);
}

void do_not_disturb_handle_calendar_change(void) {
  prv_do_update();
}

void do_not_disturb_manual_toggle_with_dialog(void) {
  do_not_disturb_toggle_push(ActionTogglePrompt_Auto, false /* set_exit_reason */);
}
