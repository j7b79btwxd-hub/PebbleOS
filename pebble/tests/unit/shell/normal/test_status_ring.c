/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/util/size.h>
#include <pbl/wire/wire.h>

#include <apps/normal/shell/normal/status_ring.h>
#include <pbl_test.h>
#include <pebble/core/event_loop.h>
#include <pebble/services/awake.h>
#include <pebble/services/battery/battery_state.h>
#include <pebble/services/compositor/compositor.h>
#include <pebble/services/device_mode.h>
#include <pebble/services/lock.h>
#include <pebble/shell/prefs.h>

// Fakes
////////////////////////////////////////////////////////////////

static BatteryChargeState s_battery;
static bool s_low_power;
static bool s_enabled;
static bool s_locked;
static bool s_glow_asleep = true;
static bool s_glow_full = true;
static CompositorRing s_ring;

struct pbl_wire_channel awake_chan;
struct pbl_wire_channel battery_state_chan;
struct pbl_wire_channel device_mode_chan;
struct pbl_wire_channel lock_chan;

static struct pbl_wire_subscriber *s_subscribers[4];
static size_t s_num_subscribers;

void pbl_wire_subscribe(struct pbl_wire_subscriber *subscriber) {
  pbl_test_assert(s_num_subscribers < PBL_ARRAY_SIZE(s_subscribers));
  s_subscribers[s_num_subscribers++] = subscriber;
}

static void prv_publish(struct pbl_wire_channel *chan, bool data) {
  for (size_t i = 0; i < s_num_subscribers; i++) {
    if (s_subscribers[i]->chan == chan) {
      s_subscribers[i]->fn((void *)(uintptr_t)data, s_subscribers[i]->context);
    }
  }
}

void main_work_call(pbl_work_call_fn_t fn, void *data) {
  fn(data);
}

BatteryChargeState battery_get_charge_state(void) {
  return s_battery;
}

bool device_mode_is_low_power(void) {
  return s_low_power;
}

bool shell_prefs_get_status_ring(void) {
  return s_enabled;
}

bool lock_service_is_locked(void) {
  return s_locked;
}

bool shell_prefs_get_ring_glow_asleep(void) {
  return s_glow_asleep;
}

bool shell_prefs_get_ring_glow_full(void) {
  return s_glow_full;
}

void compositor_set_ring(CompositorRing ring) {
  // Only asleep and full glow, and only locked is dashed
  const bool full = ring.argb == GColorGreenARGB8 && s_battery.charge_percent == 100;
  const bool asleep = ring.argb == GColorVividCeruleanARGB8;
  pbl_test_assert_eq(ring.glows, (full && s_glow_full) || (asleep && s_glow_asleep));
  pbl_test_assert_eq(ring.dash_argb, (s_locked && s_enabled) ? GColorDarkGrayARGB8 : 0);
  s_ring = ring;
}

// Helpers
////////////////////////////////////////////////////////////////

static void prv_set_enabled(bool enabled) {
  s_enabled = enabled;
  status_ring_prefs_changed();
}

static void prv_set_awake(bool awake) {
  prv_publish(&awake_chan, awake);
}

static void prv_set_battery(uint8_t percent, bool plugged) {
  s_battery = (BatteryChargeState){.charge_percent = percent, .is_plugged = plugged};
  prv_publish(&battery_state_chan, false);
}

static void prv_set_low_power(bool on) {
  s_low_power = on;
  prv_publish(&device_mode_chan, false);
}

static void prv_set_locked(bool locked) {
  s_locked = locked;
  prv_publish(&lock_chan, false);
}

#define ASSERT_RING(color) pbl_test_assert_eq(s_ring.argb, color##ARGB8)

// Tests
////////////////////////////////////////////////////////////////

PBL_TEST_SETUP(status_ring) {
  if (s_num_subscribers == 0) {
    status_ring_init();
  }
  prv_set_battery(50, false);
  prv_set_low_power(false);
  prv_set_locked(false);
  prv_set_awake(true);
  prv_set_enabled(true);
}

PBL_TEST(status_ring, none_in_normal_use) {
  ASSERT_RING(GColorClear);
  prv_set_battery(10, false);
  ASSERT_RING(GColorClear);
}

PBL_TEST(status_ring, color_of_each_state) {
  prv_set_low_power(true);
  ASSERT_RING(GColorYellow);
  prv_set_low_power(false);

  prv_set_battery(9, false);
  ASSERT_RING(GColorRed);
  prv_set_battery(50, true);
  ASSERT_RING(GColorGreen);
  prv_set_battery(100, true);
  ASSERT_RING(GColorGreen);
  prv_set_battery(50, false);

  prv_set_awake(false);
  ASSERT_RING(GColorVividCerulean);
  prv_set_awake(true);
  ASSERT_RING(GColorClear);
}

PBL_TEST(status_ring, first_state_wins) {
  prv_set_low_power(true);
  prv_set_battery(5, false);
  ASSERT_RING(GColorRed);
  prv_set_awake(false);
  ASSERT_RING(GColorVividCerulean);
  prv_set_battery(5, true);
  ASSERT_RING(GColorGreen);
}

PBL_TEST(status_ring, locked_keeps_the_color) {
  prv_set_locked(true);
  ASSERT_RING(GColorWhite);
  prv_set_awake(false);
  ASSERT_RING(GColorVividCerulean);
  prv_set_battery(50, true);
  ASSERT_RING(GColorGreen);
  prv_set_battery(50, false);
  prv_set_awake(true);
  prv_set_locked(false);
  ASSERT_RING(GColorClear);
}

PBL_TEST(status_ring, each_glow_can_be_off) {
  prv_set_awake(false);
  pbl_test_assert(s_ring.glows);
  s_glow_asleep = false;
  status_ring_prefs_changed();
  pbl_test_assert(!s_ring.glows);
  ASSERT_RING(GColorVividCerulean);

  prv_set_battery(100, true);
  pbl_test_assert(s_ring.glows);
  s_glow_full = false;
  status_ring_prefs_changed();
  pbl_test_assert(!s_ring.glows);
  ASSERT_RING(GColorGreen);
  s_glow_asleep = true;
  s_glow_full = true;
}

PBL_TEST(status_ring, off) {
  prv_set_locked(true);
  prv_set_awake(false);
  prv_set_enabled(false);
  ASSERT_RING(GColorClear);
  prv_set_battery(5, true);
  ASSERT_RING(GColorClear);
  prv_set_enabled(true);
  ASSERT_RING(GColorGreen);
}
