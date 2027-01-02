/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "status_ring.h"

#include <pbl/wire/wire.h>

#include <pebble/core/event_loop.h>
#include <pebble/services/awake.h>
#include <pebble/services/battery/battery_state.h>
#include <pebble/services/compositor/compositor.h>
#include <pebble/services/device_mode.h>
#include <pebble/services/lock.h>
#include <pebble/shell/prefs.h>

//! The battery is low below this
#define LOW_BATTERY_PERCENT 10

//! Under the dashes when nothing else gives a color
#define LOCKED_COLOR      GColorWhiteARGB8
#define LOCKED_DASH_COLOR GColorDarkGrayARGB8

static bool s_ready;
static bool s_asleep;

//! The first state that applies gives the color
static CompositorRing prv_get_ring(void) {
  const BatteryChargeState battery = battery_get_charge_state();
  if (battery.is_plugged) {
    // The glow tells that it is full
    return (CompositorRing){
      .argb = GColorGreenARGB8,
      .glows = battery.charge_percent >= 100 && shell_prefs_get_ring_glow_full(),
    };
  }
  // Above the others, which show once the watch wakes
  if (s_asleep) {
    return (CompositorRing){
      .argb = GColorVividCeruleanARGB8,
      .glows = shell_prefs_get_ring_glow_asleep(),
    };
  }
  if (battery.charge_percent < LOW_BATTERY_PERCENT) {
    return (CompositorRing){.argb = GColorRedARGB8};
  }
  if (device_mode_is_low_power()) {
    return (CompositorRing){.argb = GColorYellowARGB8};
  }
  return (CompositorRing){};
}

static void prv_update([[maybe_unused]] void *data) {
  CompositorRing ring = {};
  if (shell_prefs_get_status_ring()) {
    ring = prv_get_ring();
    if (lock_service_is_locked()) {
      ring.argb = (ring.argb != 0) ? ring.argb : LOCKED_COLOR;
      ring.dash_argb = LOCKED_DASH_COLOR;
    }
  }
  compositor_set_ring(ring);
}

static void prv_state_changed([[maybe_unused]] void *data, [[maybe_unused]] void *context) {
  prv_update(nullptr);
}

#ifdef CONFIG_SERVICE_AWAKE
static void prv_awake_changed(void *data, [[maybe_unused]] void *context) {
  s_asleep = !(bool)(uintptr_t)data;
  prv_update(nullptr);
}

static struct pbl_wire_subscriber s_awake_subscriber = {
  .chan = &awake_chan,
  .fn = prv_awake_changed,
};
#endif

static struct pbl_wire_subscriber s_battery_subscriber = {
  .chan = &battery_state_chan,
  .fn = prv_state_changed,
};

static struct pbl_wire_subscriber s_device_mode_subscriber = {
  .chan = &device_mode_chan,
  .fn = prv_state_changed,
};

#ifdef CONFIG_SERVICE_LOCK
static struct pbl_wire_subscriber s_lock_subscriber = {
  .chan = &lock_chan,
  .fn = prv_state_changed,
};
#endif

void status_ring_prefs_changed(void) {
  if (s_ready) {
    main_work_call(prv_update, nullptr);
  }
}

void status_ring_init(void) {
  pbl_wire_subscribe(&s_battery_subscriber);
  pbl_wire_subscribe(&s_device_mode_subscriber);
#ifdef CONFIG_SERVICE_AWAKE
  pbl_wire_subscribe(&s_awake_subscriber);
#endif
#ifdef CONFIG_SERVICE_LOCK
  pbl_wire_subscribe(&s_lock_subscriber);
#endif
  s_ready = true;
  prv_update(nullptr);
}
