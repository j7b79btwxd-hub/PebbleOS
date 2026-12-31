/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <stdint.h>
#include <stdlib.h>

#include <fake_pebble_tasks.h>
#include <fake_work.h>
#include <pbl_test.h>
#include <pebble/applib/tick_timer_service.h>
#include <pebble/process_management/app_manager.h>
#include <pebble/services/tick_timer.h>
#include <pebble/shell/prefs.h>
#include <pebble/syscalls.h>

static int s_ticks;
static time_t s_now;
static time_t s_tick_time;
static bool s_is_watchface;
static uint8_t s_idle_s;

bool app_manager_is_watchface_running(void) {
  return s_is_watchface;
}

uint8_t shell_prefs_get_idle_watchface_s(void) {
  return s_idle_s;
}

void pbl_wire_publish(struct pbl_wire_channel *subscribers, void *data) {
  pbl_test_assert_ptr_eq(subscribers, &tick_timer_chan);
  s_ticks++;
  s_tick_time = (time_t)(uintptr_t)data;
}

time_t pbl_realtime(void) {
  return s_now;
}

//! Lets one boundary of @p unit_s seconds pass, and whether it published one tick.
static bool prv_ticks_every(uint32_t unit_s) {
  const int ticks = s_ticks;
  s_now += unit_s;
  fake_wallclock_work_advance(unit_s, 1);
  if (s_ticks == ticks) {
    return false;
  }
  pbl_test_assert_eq(s_ticks, ticks + 1);
  pbl_test_assert_eq(s_tick_time, s_now);
  return true;
}

static bool prv_ticking_seconds(void) {
  return prv_ticks_every(1);
}

static bool prv_ticking_minutes(void) {
  return prv_ticks_every(60);
}

static bool prv_ticking_slowly(void) {
  return prv_ticks_every(15);
}

//! Lets the time that the watch counts as in view run out, and returns how long it was
static uint32_t prv_view_timeout(void) {
  struct pbl_delayed_work *work = fake_work_get_next();
  pbl_test_assert(work != nullptr);
  const uint32_t ms = fake_work_timeout_ms(work);
  fake_work_fire(work);
  return ms;
}

static void prv_start_watchface(void) {
  s_is_watchface = true;
  tick_timer_process_cleanup(PebbleTask_App);
  tick_timer_add_subscriber(PebbleTask_App);
  sys_tick_timer_subscribe(SECOND_UNIT);
}

static void prv_stop_app(void) {
  sys_tick_timer_unsubscribe();
  tick_timer_remove_subscriber(PebbleTask_App);
}

PBL_TEST_SETUP(tick_timer) {
  s_ticks = 0;
  s_now = 1000000;
  s_tick_time = 0;
  s_is_watchface = false;
  s_idle_s = 15;
  stub_pebble_tasks_set_current(PebbleTask_App);
}

PBL_TEST_TEARDOWN(tick_timer) {
  fake_wallclock_work_cleanup();
  fake_work_cleanup();
}

PBL_TEST(tick_timer, ticks_every_minute_while_subscribed) {
  tick_timer_add_subscriber(PebbleTask_App);
  sys_tick_timer_subscribe(MINUTE_UNIT);
  pbl_test_assert(prv_ticking_minutes());
  pbl_test_assert(!prv_ticking_seconds());

  sys_tick_timer_unsubscribe();
  tick_timer_remove_subscriber(PebbleTask_App);
  pbl_test_assert(!prv_ticking_minutes());
}

PBL_TEST(tick_timer, seconds_stop_with_the_process) {
  tick_timer_add_subscriber(PebbleTask_App);
  sys_tick_timer_subscribe(SECOND_UNIT);
  pbl_test_assert(prv_ticking_seconds());

  // A process that exits without unsubscribing: the next one may subscribe before Main learns
  // that this one is gone, so the subscriber stays
  tick_timer_process_cleanup(PebbleTask_App);
  pbl_test_assert(!prv_ticking_seconds());
  pbl_test_assert(prv_ticking_minutes());

  tick_timer_remove_subscriber(PebbleTask_App);
  pbl_test_assert(!prv_ticking_minutes());
}

PBL_TEST(tick_timer, resubscribe_keeps_seconds) {
  tick_timer_add_subscriber(PebbleTask_App);
  sys_tick_timer_subscribe(SECOND_UNIT);
  pbl_test_assert(prv_ticking_seconds());

  // Unsubscribe and subscribe again before Main learns of either
  sys_tick_timer_unsubscribe();
  sys_tick_timer_subscribe(SECOND_UNIT);
  tick_timer_remove_subscriber(PebbleTask_App);
  tick_timer_add_subscriber(PebbleTask_App);
  pbl_test_assert(prv_ticking_seconds());

  sys_tick_timer_unsubscribe();
  tick_timer_remove_subscriber(PebbleTask_App);
  pbl_test_assert(!prv_ticking_seconds());
}

PBL_TEST(tick_timer, any_task_asking_for_seconds_ticks_seconds) {
  tick_timer_add_subscriber(PebbleTask_App);
  sys_tick_timer_subscribe(MINUTE_UNIT);
  stub_pebble_tasks_set_current(PebbleTask_Main);
  tick_timer_add_subscriber(PebbleTask_Main);
  sys_tick_timer_subscribe(SECOND_UNIT);
  pbl_test_assert(prv_ticking_seconds());

  sys_tick_timer_unsubscribe();
  tick_timer_remove_subscriber(PebbleTask_Main);
  pbl_test_assert(!prv_ticking_seconds());
  pbl_test_assert(prv_ticking_minutes());

  stub_pebble_tasks_set_current(PebbleTask_App);
  sys_tick_timer_unsubscribe();
  tick_timer_remove_subscriber(PebbleTask_App);
}

PBL_TEST(tick_timer, ticks_on_each_boundary) {
  stub_pebble_tasks_set_current(PebbleTask_Main);
  tick_timer_add_subscriber(PebbleTask_Main);
  sys_tick_timer_subscribe(SECOND_UNIT | MINUTE_UNIT);
  for (int i = 0; i < 3; i++) {
    pbl_test_assert(prv_ticking_seconds());
  }
  pbl_test_assert(!prv_ticking_minutes());

  sys_tick_timer_subscribe(MINUTE_UNIT);
  pbl_test_assert(!prv_ticking_seconds());
  for (int i = 0; i < 3; i++) {
    pbl_test_assert(prv_ticking_minutes());
  }

  sys_tick_timer_unsubscribe();
  tick_timer_remove_subscriber(PebbleTask_Main);
  pbl_test_assert(!prv_ticking_seconds());
  pbl_test_assert(!prv_ticking_minutes());
}

PBL_TEST(tick_timer, watchface_slows_down_after_the_last_use) {
  prv_start_watchface();
  pbl_test_assert(prv_ticking_seconds());
  pbl_test_assert_eq(prv_view_timeout(), 2 * 60 * 1000);
  pbl_test_assert(!prv_ticking_seconds());
  pbl_test_assert(prv_ticking_slowly());

  // The time is right at once, then seconds go on
  const int ticks = s_ticks;
  s_now += 7;
  tick_timer_set_in_view();
  pbl_test_assert_eq(s_ticks, ticks + 1);
  pbl_test_assert_eq(s_tick_time, s_now);
  pbl_test_assert(prv_ticking_seconds());
  pbl_test_assert(!prv_ticking_slowly());

  // No extra tick while seconds go on
  tick_timer_set_in_view();
  pbl_test_assert_eq(s_ticks, ticks + 2);
  prv_stop_app();
}

PBL_TEST(tick_timer, watchface_slows_down_soon_once_lowered) {
  prv_start_watchface();
  tick_timer_set_out_of_view();
  pbl_test_assert(prv_ticking_seconds());
  // Moving on does not extend it
  tick_timer_set_out_of_view();
  pbl_test_assert_eq(prv_view_timeout(), 5000);
  pbl_test_assert(prv_ticking_slowly());
  tick_timer_set_out_of_view();
  pbl_test_assert(prv_ticking_slowly());

  // Used while lowered
  tick_timer_set_out_of_view();
  tick_timer_set_in_view();
  pbl_test_assert_eq(prv_view_timeout(), 2 * 60 * 1000);
  prv_stop_app();
}

PBL_TEST(tick_timer, only_seconds_of_a_watchface_slow_down) {
  prv_start_watchface();
  prv_view_timeout();
  pbl_test_assert(prv_ticking_slowly());

  // A worker gets its seconds
  tick_timer_set_second_ticks(PebbleTask_Worker, true);
  pbl_test_assert(prv_ticking_seconds());
  tick_timer_set_second_ticks(PebbleTask_Worker, false);
  pbl_test_assert(prv_ticking_slowly());

  sys_tick_timer_subscribe(MINUTE_UNIT);
  pbl_test_assert(prv_ticking_minutes());
  pbl_test_assert(!prv_ticking_slowly());

  s_is_watchface = false;
  sys_tick_timer_subscribe(SECOND_UNIT);
  pbl_test_assert(prv_ticking_seconds());
  prv_stop_app();
}

PBL_TEST(tick_timer, slow_watchface_can_be_turned_off) {
  s_idle_s = 1;
  prv_start_watchface();
  prv_view_timeout();
  pbl_test_assert(prv_ticking_seconds());
  pbl_test_assert(!prv_ticking_slowly());
  prv_stop_app();
}

PBL_TEST(tick_timer, slow_watchface_uses_the_chosen_interval) {
  s_idle_s = 5;
  prv_start_watchface();
  prv_view_timeout();
  pbl_test_assert(prv_ticks_every(5));
  pbl_test_assert(!prv_ticking_slowly());

  // From the next time it slows down
  s_idle_s = 30;
  tick_timer_set_in_view();
  prv_view_timeout();
  pbl_test_assert(prv_ticks_every(30));
  pbl_test_assert(!prv_ticks_every(5));
  prv_stop_app();
}
