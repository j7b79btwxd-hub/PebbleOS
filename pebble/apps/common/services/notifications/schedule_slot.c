/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/util/time.h>

#include <pebble/services/notifications/schedule_slot.h>

//! Move each day in a PBL_CRON_WDAY_ mask to the day after.
static uint8_t prv_next_days(uint8_t days) {
  return ((days << 1) | (days >> (PBL_DAY_PER_WEEK - 1))) & PBL_CRON_WDAY_ANY;
}

static int prv_minutes(uint8_t hour, uint8_t minute) {
  return hour * PBL_MIN_PER_HOUR + minute;
}

bool schedule_slot_is_in_period(const DoNotDisturbScheduleSlot *slot, const struct pbl_tm *now) {
  const DoNotDisturbSchedule *schedule = &slot->schedule;
  const int from = prv_minutes(schedule->from_hour, schedule->from_minute);
  const int to = prv_minutes(schedule->to_hour, schedule->to_minute);
  const int minute = prv_minutes(now->tm_hour, now->tm_min);
  const uint8_t days = do_not_disturb_schedule_slot_get_days(slot);
  const uint8_t today = 1 << now->tm_wday;

  if (from < to) {
    return (days & today) && minute >= from && minute < to;
  }
  if (from == to) {
    return false;
  }
  if (slot->legacy) {
    return (days & today) && (minute >= from || minute < to);
  }
  // After midnight, the period started the day before
  return ((days & today) && minute >= from) || ((prv_next_days(days) & today) && minute < to);
}

static void prv_schedule_job(struct pbl_cron_job *job, pbl_cron_job_cb_t cb, int hour, int minute,
                             uint8_t wday) {
  *job = (struct pbl_cron_job){
    .cb = cb,
    .minute = minute,
    .hour = hour,
    .mday = PBL_CRON_MDAY_ANY,
    .month = PBL_CRON_MONTH_ANY,
    .wday = wday,
  };
  pbl_cron_job_schedule(job);
}

void schedule_slot_start_jobs(ScheduleSlotJobs *jobs, const DoNotDisturbScheduleSlot *slot,
                              pbl_cron_job_cb_t cb) {
  const DoNotDisturbSchedule *schedule = &slot->schedule;
  const int from = prv_minutes(schedule->from_hour, schedule->from_minute);
  const int to = prv_minutes(schedule->to_hour, schedule->to_minute);
  const uint8_t days = do_not_disturb_schedule_slot_get_days(slot);
  // A zero mask would fire every day
  if (days == 0 || from == to) {
    return;
  }

  prv_schedule_job(&jobs->from, cb, schedule->from_hour, schedule->from_minute, days);
  if (from < to || !slot->legacy) {
    prv_schedule_job(&jobs->to, cb, schedule->to_hour, schedule->to_minute,
                     (from < to) ? days : prv_next_days(days));
    return;
  }

  prv_schedule_job(&jobs->to, cb, schedule->to_hour, schedule->to_minute, days);
  // The period starts or stops at midnight on days next to an unscheduled one
  const uint8_t midnight_days = days ^ prv_next_days(days);
  if (midnight_days != 0) {
    prv_schedule_job(&jobs->midnight, cb, 0, 0, midnight_days);
  }
}

void schedule_slot_stop_jobs(ScheduleSlotJobs *jobs) {
  pbl_cron_job_unschedule(&jobs->from);
  pbl_cron_job_unschedule(&jobs->to);
  pbl_cron_job_unschedule(&jobs->midnight);
}
