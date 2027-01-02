/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/wire/wire.h>

#include <fake_rtc.h>
#include <fake_work.h>
#include <pbl_test.h>
#include <pebble/services/awake.h>
#include <pebble/services/device_mode.h>
#include <pebble/services/light.h>

#define USED_MS      15000
#define ATTENTION_MS 5000

struct pbl_wire_channel backlight_chan;

static bool s_light_on;
static uint32_t s_raise_ms;
//! Last state published, and how many were
static bool s_published;
static int s_num_published;

bool light_is_on(void) {
  return s_light_on;
}

uint32_t light_get_on_time_ms(bool user_initiated) {
  return user_initiated ? USED_MS : ATTENTION_MS;
}

DeviceMode device_mode_get(void) {
  return DeviceModeNormal;
}

uint32_t device_mode_get_raise_time_ms(DeviceMode mode) {
  return s_raise_ms;
}

static void prv_awake_changed(void *data, void *context) {
  s_published = (bool)(uintptr_t)data;
  s_num_published++;
}

static struct pbl_wire_subscriber s_subscriber = {.chan = &awake_chan, .fn = prv_awake_changed};

static void prv_set_light(bool on) {
  s_light_on = on;
  pbl_wire_publish(&backlight_chan, (void *)(uintptr_t)on);
}

//! Let time pass. The work may run early, which changes nothing.
static void prv_wait(uint32_t ms) {
  fake_rtc_increment_ticks(pbl_ms_to_ticks(ms));
  struct pbl_delayed_work *work = fake_work_get_next();
  if (work != nullptr) {
    fake_work_fire(work);
  }
}

PBL_TEST_SETUP(awake) {
  fake_rtc_init(100000, 1000000);
  s_light_on = false;
  s_raise_ms = 120 * 1000;
  pbl_wire_subscribe(&s_subscriber);
  awake_note_use();
  awake_end();
  s_published = false;
  s_num_published = 0;
}

PBL_TEST_TEARDOWN(awake) {
  fake_work_cleanup();
}

PBL_TEST(awake, use_wakes_without_light) {
  pbl_test_assert(!awake_is_awake());
  awake_note_use();
  pbl_test_assert(awake_is_awake());
  pbl_test_assert(awake_is_seen());
  pbl_test_assert(s_published);
  prv_wait(USED_MS - 100);
  pbl_test_assert(awake_is_awake());
  awake_note_use();
  prv_wait(USED_MS - 100);
  pbl_test_assert(awake_is_awake());
  pbl_test_assert_eq(s_num_published, 1);
  prv_wait(200);
  pbl_test_assert(!awake_is_awake());
  pbl_test_assert(!s_published);
  pbl_test_assert_eq(s_num_published, 2);
}

PBL_TEST(awake, light_keeps_awake) {
  awake_note_use();
  prv_set_light(true);
  prv_wait(USED_MS + 100);
  pbl_test_assert(awake_is_awake());
  pbl_test_assert(s_published);
  prv_set_light(false);
  pbl_test_assert(!awake_is_awake());
  pbl_test_assert(!s_published);
}

PBL_TEST(awake, turning_the_light_off_early_stays_awake) {
  // E.g. an app that toggles the light with a button
  awake_note_use();
  prv_set_light(true);
  prv_set_light(false);
  pbl_test_assert(awake_is_awake());
}

PBL_TEST(awake, attention_is_not_seen_at_once) {
  awake_note_attention();
  prv_set_light(true);
  pbl_test_assert(awake_is_awake());
  pbl_test_assert(!awake_is_seen());
  prv_wait(250);
  pbl_test_assert(awake_is_seen());
  // Another alert while it is awake changes nothing
  awake_note_attention();
  pbl_test_assert(awake_is_seen());
}

PBL_TEST(awake, attention_never_shortens_a_use) {
  awake_note_use();
  awake_note_attention();
  prv_wait(ATTENTION_MS + 1000);
  pbl_test_assert(awake_is_awake());
}

PBL_TEST(awake, raise_lasts_until_lowered) {
  awake_set_raised(true);
  awake_note_attention();
  prv_wait(60 * 1000);
  pbl_test_assert(awake_is_awake());
  awake_set_raised(false);
  pbl_test_assert(!awake_is_awake());
  pbl_test_assert(!s_published);
}

PBL_TEST(awake, raise_times_out_as_set) {
  s_raise_ms = 30 * 1000;
  awake_set_raised(true);
  prv_wait(29 * 1000);
  pbl_test_assert(awake_is_awake());
  prv_wait(1100);
  pbl_test_assert(!awake_is_awake());
}

PBL_TEST(awake, lit_raise_ends_with_the_light) {
  awake_note_attention();
  prv_set_light(true);
  awake_set_raised(true);
  pbl_test_assert(!awake_is_seen());
  prv_wait(60 * 1000);
  pbl_test_assert(awake_is_awake());
  prv_set_light(false);
  pbl_test_assert(!awake_is_awake());
}

PBL_TEST(awake, lowered_after_a_use) {
  awake_set_raised(true);
  awake_note_use();
  awake_set_raised(false);
  pbl_test_assert(awake_is_awake());
  prv_wait(ATTENTION_MS + 100);
  pbl_test_assert(!awake_is_awake());
}

PBL_TEST(awake, lowered_without_a_raise) {
  // Buttons also work with the arm down
  awake_note_use();
  awake_set_raised(false);
  prv_wait(ATTENTION_MS + 100);
  pbl_test_assert(awake_is_awake());
}

PBL_TEST(awake, end_falls_asleep) {
  awake_note_use();
  awake_end();
  pbl_test_assert(!awake_is_awake());
  pbl_test_assert(!s_published);
}
