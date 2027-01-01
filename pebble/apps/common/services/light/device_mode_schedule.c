/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "device_mode_private.h"

#include <errno.h>
#include <string.h>

#include <pbl/kernel/work.h>
#include <pbl/logging/logging.h>
#include <pbl/util/size.h>

#include <pebble/services/clock.h>
#include <pebble/services/device_mode.h>
#include <pebble/services/notifications/do_not_disturb.h>
#include <pebble/services/notifications/schedule_slot.h>
#include <pebble/services/timeline/calendar.h>

PBL_LOG_MODULE_DECLARE(service_light, CONFIG_SERVICE_LIGHT_LOG_LEVEL);

// Quiet Time keeps its own schedules, which the phone can change

typedef DoNotDisturbScheduleSlot ScheduleSlots[DND_NUM_SCHEDULE_SLOTS];

static const DeviceMode s_modes[] = {DeviceModeNormal, DeviceModeTheater, DeviceModeSleep};
#define NUM_MODES PBL_ARRAY_SIZE(s_modes)

static struct {
  ScheduleSlots slots;
  ScheduleSlotJobs jobs[DND_NUM_SCHEDULE_SLOTS];
  bool in_period;
} s_schedules[NUM_MODES];

//! The mode that calendar events turn on, or DeviceModeCount. Quiet has a preference instead.
static uint8_t s_calendar_mode;

//! Each a bool, or UINT8_MAX until it is set
static struct {
  uint8_t sleep;
  uint8_t wake;
} s_auto;

static struct {
  bool asleep;
  // Changes that prv_update() has not handled yet
  bool fell_asleep;
  bool woke_up;
  bool in_period; //!< turned Sleep on, and the end of the sleep turns it off
} s_sleep;

static void prv_update(bool at_boot);

static void prv_update_work([[maybe_unused]] void *data) {
  prv_update(false);
}

static void prv_cron_callback([[maybe_unused]] struct pbl_cron_job *job,
                              [[maybe_unused]] void *data) {
  pbl_sys_work_call(prv_update_work, nullptr);
}

static void prv_update(bool at_boot) {
  struct pbl_tm now;
  clock_get_time_tm(&now);

  const bool fell_asleep = s_sleep.fell_asleep && device_mode_is_auto_sleep_enabled();
  const bool woke_up = s_sleep.woke_up;
  s_sleep.fell_asleep = false;
  s_sleep.woke_up = false;
  if (fell_asleep) {
    s_sleep.in_period = device_mode_is_auto_wake_enabled();
  } else if (woke_up) {
    s_sleep.in_period = false;
  }

  bool started[NUM_MODES];
  bool resume = false;
  for (size_t m = 0; m < NUM_MODES; m++) {
    bool in_period = device_mode_is_calendar_aware(s_modes[m]) && calendar_event_is_ongoing();
    for (unsigned int i = 0; i < DND_NUM_SCHEDULE_SLOTS; i++) {
      const DoNotDisturbScheduleSlot *slot = &s_schedules[m].slots[i];
      schedule_slot_stop_jobs(&s_schedules[m].jobs[i]);
      if (slot->used && slot->enabled) {
        schedule_slot_start_jobs(&s_schedules[m].jobs[i], slot, prv_cron_callback);
        in_period |= schedule_slot_is_in_period(slot, &now);
      }
    }
    in_period |= s_modes[m] == DeviceModeSleep && s_sleep.in_period;
    started[m] = in_period && !s_schedules[m].in_period;
    bool ended = !in_period && s_schedules[m].in_period;
    if (s_modes[m] == DeviceModeSleep) {
      started[m] |= fell_asleep;
      if (woke_up && !in_period) {
        // Also ends a Sleep mode that the user turned on
        ended = device_mode_is_auto_wake_enabled();
      }
    }
    s_schedules[m].in_period = in_period;
    if (ended) {
      PBL_LOG_DBG("Mode %d ends", s_modes[m]);
      resume |= device_mode_end_scheduled(s_modes[m]);
    }
  }

  bool any_started = false;
  for (size_t m = 0; m < NUM_MODES; m++) {
    // A mode whose period goes on takes over from one that ended
    if (started[m] || (resume && s_schedules[m].in_period)) {
      PBL_LOG_DBG("Mode %d starts", s_modes[m]);
      device_mode_start_scheduled(s_modes[m], at_boot);
      any_started = true;
    }
  }
  if (resume && !any_started) {
    device_mode_resume_quiet();
  }
}

//! @return The index in the schedules, or -1 for a mode without its own
static int prv_find(DeviceMode mode) {
  for (size_t m = 0; m < NUM_MODES; m++) {
    if (s_modes[m] == mode) {
      return (int)m;
    }
  }
  return -1;
}

static void prv_save(int m) {
  device_mode_store_set(SCHEDULE_KEY + s_modes[m], s_schedules[m].slots, sizeof(ScheduleSlots));
  pbl_sys_work_call(prv_update_work, nullptr);
}

void device_mode_schedule_init(void) {
  if (!device_mode_store_get(CALENDAR_MODE_KEY, &s_calendar_mode, sizeof(s_calendar_mode))) {
    s_calendar_mode = DeviceModeCount;
  }
  if (!device_mode_store_get(AUTO_SLEEP_KEY, &s_auto, sizeof(s_auto))) {
    memset(&s_auto, UINT8_MAX, sizeof(s_auto));
  }
  memset(&s_sleep, 0, sizeof(s_sleep));
  for (size_t m = 0; m < NUM_MODES; m++) {
    if (!device_mode_store_get(SCHEDULE_KEY + s_modes[m], s_schedules[m].slots,
                               sizeof(ScheduleSlots))) {
      memset(s_schedules[m].slots, 0, sizeof(ScheduleSlots));
    }
    s_schedules[m].in_period = false;
  }
  prv_update(true /* at_boot */);
}

void device_mode_handle_clock_change(void) {
  pbl_sys_work_call(prv_update_work, nullptr);
}

void device_mode_handle_calendar_change(void) {
  pbl_sys_work_call(prv_update_work, nullptr);
}

void device_mode_handle_sleep(bool asleep) {
  if (asleep == s_sleep.asleep) {
    return;
  }
  s_sleep.asleep = asleep;
  s_sleep.fell_asleep = asleep;
  s_sleep.woke_up = !asleep;
  pbl_sys_work_call(prv_update_work, nullptr);
}

bool device_mode_is_auto_sleep_enabled(void) {
  return s_auto.sleep != 0;
}

void device_mode_set_auto_sleep_enabled(bool enabled) {
  s_auto.sleep = enabled;
  device_mode_store_set(AUTO_SLEEP_KEY, &s_auto, sizeof(s_auto));
}

bool device_mode_is_auto_wake_enabled(void) {
  return s_auto.wake != 0;
}

void device_mode_set_auto_wake_enabled(bool enabled) {
  s_auto.wake = enabled;
  device_mode_store_set(AUTO_SLEEP_KEY, &s_auto, sizeof(s_auto));
}

bool device_mode_is_calendar_aware(DeviceMode mode) {
  // The phone can also turn it on for Quiet
  const bool quiet = do_not_disturb_is_smart_dnd_enabled();
  return (mode == DeviceModeQuiet) ? quiet : (!quiet && s_calendar_mode == mode);
}

void device_mode_set_calendar_aware(DeviceMode mode, bool aware) {
  if (aware == device_mode_is_calendar_aware(mode)) {
    return;
  }
  // First, so that an event going on ends for the mode that had it
  s_calendar_mode = DeviceModeCount;
  if (do_not_disturb_is_smart_dnd_enabled()) {
    do_not_disturb_set_smart_dnd_enabled(false);
  }
  pbl_sys_work_call(prv_update_work, nullptr);
  if (aware && mode == DeviceModeQuiet) {
    do_not_disturb_set_smart_dnd_enabled(true);
  } else if (aware) {
    s_calendar_mode = mode;
    pbl_sys_work_call(prv_update_work, nullptr);
  }
  device_mode_store_set(CALENDAR_MODE_KEY, &s_calendar_mode, sizeof(s_calendar_mode));
}

void device_mode_get_schedule_slot(DeviceMode mode, unsigned int index,
                                   DoNotDisturbScheduleSlot *slot) {
  const int m = prv_find(mode);
  if (m < 0) {
    do_not_disturb_get_schedule_slot(index, slot);
  } else {
    *slot = s_schedules[m].slots[index];
  }
}

int device_mode_set_schedule_slot(DeviceMode mode, unsigned int index,
                                  const DoNotDisturbScheduleSlot *slot) {
  const int m = prv_find(mode);
  if (m < 0) {
    return do_not_disturb_set_schedule_slot(index, slot);
  }
  if (index >= DND_NUM_SCHEDULE_SLOTS || !do_not_disturb_schedule_slot_is_valid(slot)) {
    return -EINVAL;
  }
  s_schedules[m].slots[index] = *slot;
  s_schedules[m].slots[index].used = true;
  prv_save(m);
  return 0;
}

int device_mode_add_schedule_slot(DeviceMode mode, const DoNotDisturbScheduleSlot *slot) {
  for (unsigned int i = 0; i < DND_NUM_SCHEDULE_SLOTS; i++) {
    DoNotDisturbScheduleSlot existing;
    device_mode_get_schedule_slot(mode, i, &existing);
    if (!existing.used) {
      const int ret = device_mode_set_schedule_slot(mode, i, slot);
      return (ret < 0) ? ret : (int)i;
    }
  }
  return -ENOSPC;
}

void device_mode_delete_schedule_slot(DeviceMode mode, unsigned int index) {
  const int m = prv_find(mode);
  if (m < 0) {
    do_not_disturb_delete_schedule_slot(index);
  } else if (index < DND_NUM_SCHEDULE_SLOTS) {
    s_schedules[m].slots[index] = (DoNotDisturbScheduleSlot){};
    prv_save(m);
  }
}
