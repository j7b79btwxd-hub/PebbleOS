/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stdbool.h>

#include <pbl/cron/cron.h>

#include <pebble/services/notifications/do_not_disturb.h>

//! When a schedule slot starts and stops, for Quiet Time and the other modes

typedef struct ScheduleSlotJobs {
  struct pbl_cron_job from;
  struct pbl_cron_job to;
  //! Where the period of a legacy slot starts or stops at midnight
  struct pbl_cron_job midnight;
} ScheduleSlotJobs;

bool schedule_slot_is_in_period(const DoNotDisturbScheduleSlot *slot, const struct pbl_tm *now);

//! Call a function each time the period starts or stops
void schedule_slot_start_jobs(ScheduleSlotJobs *jobs, const DoNotDisturbScheduleSlot *slot,
                              pbl_cron_job_cb_t cb);

void schedule_slot_stop_jobs(ScheduleSlotJobs *jobs);
