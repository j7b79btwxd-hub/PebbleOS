/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */
#include "update_reminder.h"

#include <pbl/kernel/time.h>
#include <pbl/kernel/work.h>
#include <pbl/util/units.h>

#include <pebble/core/event_loop.h>
#include <pebble/popups/update_reminder_ui.h>
#include <pebble/process_management/app_manager.h>
#include <pebble/services/device_mode.h>
#include <pebble/services/light.h>
#include <pebble/services/lock.h>
#include <pebble/shell/prefs.h>
#include <pebble/system/version.h>
#include <pebble/ui/modals/modal_manager.h>

//! How often to see if a reminder is due
#define POLL_MIN 10

//! The first reminders after an install come faster
#define NUM_FIRST_REMINDERS 2
#define FIRST_INTERVAL_S    (7 * PBL_SEC_PER_DAY)
#define INTERVAL_S          (14 * PBL_SEC_PER_DAY)

static struct pbl_wallclock_work s_timer;

static void prv_plan(UpdateReminderPlan *plan, uint32_t now) {
  plan->next = now + ((plan->count < NUM_FIRST_REMINDERS) ? FIRST_INTERVAL_S : INTERVAL_S);
  shell_prefs_set_update_reminder_plan(plan);
}

//! Timeline Peek is a window too, but without the focus
static bool prv_has_popup(void) {
  return modal_manager_get_enabled() && !(modal_manager_get_properties() & ModalProperty_Unfocused);
}

//! @return False if the popup would be in the way, or in a mode that wants no attention
static bool prv_can_show(void) {
  const DeviceMode mode = device_mode_get();
  return app_manager_is_watchface_running() && !prv_has_popup() && !launcher_popups_are_blocked() &&
         !light_is_on() && !lock_service_is_locked() &&
         (mode == DeviceModeNormal || mode == DeviceModeQuiet);
}

static void prv_poll([[maybe_unused]] void *data) {
  const uint32_t now = (uint32_t)pbl_realtime();
  const uint32_t firmware = TINTIN_METADATA.version_timestamp;
  if (now < firmware) {
    // The clock is not set yet
    return;
  }
  UpdateReminderPlan plan = shell_prefs_get_update_reminder_plan();
  // Or the clock was ahead at the install
  if (plan.firmware != firmware || plan.installed > now) {
    plan = (UpdateReminderPlan){.firmware = firmware, .installed = now};
    prv_plan(&plan, now);
    return;
  }
  if (plan.next > now + INTERVAL_S) {
    // The clock was ahead
    prv_plan(&plan, now);
    return;
  }
  if (now < plan.next) {
    return;
  }
  const bool is_enabled = shell_prefs_get_update_reminder();
  if (is_enabled && !prv_can_show()) {
    return;
  }
  // Goes on while it is off, so that turning it on shows nothing at once
  if (plan.count < NUM_FIRST_REMINDERS) {
    plan.count++;
  }
  prv_plan(&plan, now);
  if (is_enabled) {
    update_reminder_ui_show((int)((now - plan.installed) / PBL_SEC_PER_DAY));
  }
}

static void prv_timer_callback([[maybe_unused]] struct pbl_work *work) {
  main_work_call(prv_poll, nullptr);
}

void update_reminder_init(void) {
  pbl_wallclock_work_init(&s_timer, prv_timer_callback);
  pbl_wallclock_work_start(&pbl_sys_workq_high, &s_timer, PBL_SEC_PER_MIN, POLL_MIN);
  // The plan starts at the install
  main_work_call(prv_poll, nullptr);
}
