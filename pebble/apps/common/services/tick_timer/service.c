/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/kernel/assert.h>
#include <pbl/kernel/mutex.h>
#include <pbl/kernel/syscall.h>
#include <pbl/kernel/time.h>
#include <pbl/kernel/work.h>
#include <pbl/logging/logging.h>
#include <pbl/wire/wire.h>

#include <pebble/core/event_loop.h>
#include <pebble/core/pebble_tasks.h>
#include <pebble/core/task_domains.h>
#include <pebble/process_management/app_manager.h>
#include <pebble/services/tick_timer.h>
#include <pebble/shell/prefs.h>
#include <pebble/syscalls.h>

PBL_LOG_MODULE_DEFINE(service_tick_timer, CONFIG_SERVICE_TICK_TIMER_LOG_LEVEL);

static PBL_MUTEX_DEFINE(s_mutex);
static uint16_t s_num_subscribers;
static PebbleTaskBitset s_second_tasks;
static struct pbl_wallclock_work *s_active_timer;

#ifdef CONFIG_SERVICE_TICK_TIMER_IDLE
//! Seconds go on for this long after the last use or raise
#define IN_VIEW_MS (2 * 60 * 1000)
//! The same once the watch is lowered, as it may still be in use
#define OUT_OF_VIEW_MS 5000

static void prv_view_timeout(struct pbl_work *work);
static PBL_DELAYED_WORK_DEFINE(s_view_work, prv_view_timeout);
static struct pbl_wallclock_work s_idle_timer_info;
//! Divides a minute, so that ticks still land on each new minute
static uint8_t s_idle_tick_s;
static bool s_in_view;
//! The app that asked for seconds is a watchface
static bool s_app_is_watchface;
#endif

static void prv_subscribers_changed(const struct pbl_wire_domain *domain, bool subscribed) {
  const PebbleTask task = pebble_task_for_wire_domain(domain);
  if (subscribed) {
    tick_timer_add_subscriber(task);
  } else {
    tick_timer_remove_subscriber(task);
  }
}

PBL_WIRE_USER_CHANNEL_DEFINE_TRACKED(tick_timer_chan, prv_subscribers_changed, &main_workq);

void tick_timer_notify(void) {
  pbl_wire_publish(&tick_timer_chan, (void *)(uintptr_t)pbl_realtime());
}

static void timer_tick_event_publisher(struct pbl_work *work) {
  tick_timer_notify();
}

static struct pbl_wallclock_work s_second_timer_info;
static struct pbl_wallclock_work s_minute_timer_info;

static struct pbl_wallclock_work *prv_get_second_timer(void) {
#ifdef CONFIG_SERVICE_TICK_TIMER_IDLE
  // Only a watchface can wait
  if (s_second_tasks == (1u << PebbleTask_App) && s_app_is_watchface && !s_in_view) {
    s_idle_tick_s = shell_prefs_get_idle_watchface_s();
    if (s_idle_tick_s > 1) {
      return &s_idle_timer_info;
    }
  }
#endif
  return &s_second_timer_info;
}

static void prv_update_timer_locked(void) {
  static bool s_initialized;
  if (!s_initialized) {
    pbl_wallclock_work_init(&s_second_timer_info, timer_tick_event_publisher);
    pbl_wallclock_work_init(&s_minute_timer_info, timer_tick_event_publisher);
#ifdef CONFIG_SERVICE_TICK_TIMER_IDLE
    pbl_wallclock_work_init(&s_idle_timer_info, timer_tick_event_publisher);
#endif
    s_initialized = true;
  }

  struct pbl_wallclock_work *timer = nullptr;
  if (s_num_subscribers > 0) {
    timer = (s_second_tasks != 0) ? prv_get_second_timer() : &s_minute_timer_info;
  }
  if (timer == s_active_timer) {
    return;
  }

  if (s_active_timer) {
    pbl_wallclock_work_stop(s_active_timer);
  }
  if (timer == &s_second_timer_info) {
    PBL_LOG_DBG("ticking every second");
    pbl_wallclock_work_start(&pbl_sys_workq_high, timer, 1, 1);
  } else if (timer == &s_minute_timer_info) {
    PBL_LOG_DBG("ticking every minute");
    pbl_wallclock_work_start(&pbl_sys_workq_high, timer, 60, 1);
#ifdef CONFIG_SERVICE_TICK_TIMER_IDLE
  } else if (timer == &s_idle_timer_info) {
    PBL_LOG_DBG("ticking every %d seconds", s_idle_tick_s);
    pbl_wallclock_work_start(&pbl_sys_workq_high, timer, s_idle_tick_s, 1);
#endif
  } else {
    PBL_LOG_DBG("stopping tick timer");
  }
  s_active_timer = timer;
}

#ifdef CONFIG_SERVICE_TICK_TIMER_IDLE
static void prv_view_timeout(struct pbl_work *work) {
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  // It may have been used since this was queued
  if (!pbl_delayed_work_is_pending(&s_view_work)) {
    s_in_view = false;
    prv_update_timer_locked();
  }
  pbl_mutex_unlock(&s_mutex);
}

void tick_timer_set_in_view(void) {
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  const bool was_idle = (s_active_timer == &s_idle_timer_info);
  s_in_view = true;
  pbl_delayed_work_reschedule(&pbl_sys_workq, &s_view_work, PBL_MSEC(IN_VIEW_MS));
  prv_update_timer_locked();
  pbl_mutex_unlock(&s_mutex);
  if (was_idle) {
    // Show the right time at once
    tick_timer_notify();
  }
}

void tick_timer_set_out_of_view(void) {
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  if (s_in_view && pbl_ticks_to_ms(pbl_delayed_work_remaining(&s_view_work)) > OUT_OF_VIEW_MS) {
    pbl_delayed_work_reschedule(&pbl_sys_workq, &s_view_work, PBL_MSEC(OUT_OF_VIEW_MS));
  }
  pbl_mutex_unlock(&s_mutex);
}
#endif

void tick_timer_set_second_ticks(PebbleTask task, bool second_ticks) {
  const PebbleTaskBitset task_bit = (PebbleTaskBitset)(1u << task);

#ifdef CONFIG_SERVICE_TICK_TIMER_IDLE
  const bool is_watchface =
      (task == PebbleTask_App) && second_ticks && app_manager_is_watchface_running();
#endif

  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
#ifdef CONFIG_SERVICE_TICK_TIMER_IDLE
  if (task == PebbleTask_App) {
    s_app_is_watchface = is_watchface;
  }
#endif
  if (second_ticks) {
    s_second_tasks |= task_bit;
  } else {
    s_second_tasks &= (PebbleTaskBitset)~task_bit;
  }
  prv_update_timer_locked();
  pbl_mutex_unlock(&s_mutex);
}

void tick_timer_add_subscriber(PebbleTask task) {
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  ++s_num_subscribers;
  prv_update_timer_locked();
  pbl_mutex_unlock(&s_mutex);
}

void tick_timer_remove_subscriber(PebbleTask task) {
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  PBL_ASSERTN(s_num_subscribers > 0);
  --s_num_subscribers;
  prv_update_timer_locked();
  pbl_mutex_unlock(&s_mutex);
}

void tick_timer_process_cleanup(PebbleTask task) {
  tick_timer_set_second_ticks(task, false);
  if (task == PebbleTask_App) {
    // Someone probably looks at the next one, e.g. a new watchface
    tick_timer_set_in_view();
  }
}

PBL_SYSCALL(void, sys_tick_timer_subscribe, (VAL, TimeUnits, units)) {
  tick_timer_set_second_ticks(pebble_task_get_current(), (units & SECOND_UNIT) != 0);
}

PBL_SYSCALL(void, sys_tick_timer_unsubscribe) {
  tick_timer_set_second_ticks(pebble_task_get_current(), false);
}
