/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "flick_core.h"

#include <pbl/kernel/work.h>
#include <pbl/logging/logging.h>
#include <pbl/util/size.h>
#include <pbl/wire/wire.h>

#include <pebble/core/event_loop.h>
#include <pebble/services/accel_manager.h>
#include <pebble/services/device_mode.h>
#include <pebble/services/wrist_flick.h>
#include <pebble/shell/prefs.h>

PBL_LOG_MODULE_DEFINE(service_wrist_flick, CONFIG_SERVICE_WRIST_FLICK_LOG_LEVEL);

// The accelerometer finds a movement by itself. Only then are samples read, until they are a flick
// or not. All of it runs on the system work queue, apart from the handler.

//! Rate to find a movement at, which misses no flick and uses little power
#define IDLE_RATE ACCEL_SAMPLING_25HZ
#define READ_RATE ACCEL_SAMPLING_100HZ
static_assert(READ_RATE == FLICK_SAMPLE_RATE_HZ, "");
#define SAMPLES_PER_UPDATE 10

//! For the first sample to be ready
#define START_DELAY_MS 100
//! Until the position is read again: a slow turn is no movement
#define REST_INTERVAL_MS 2000
//! The same after a movement that was no flick, for it to end
#define SETTLE_DELAY_MS 400

static void prv_rest(struct pbl_work *work);
static void prv_update(struct pbl_work *work);
static PBL_DELAYED_WORK_DEFINE(s_rest_work, prv_rest);
static PBL_WORK_DEFINE(s_update_work, prv_update);

// Main only
static WristFlickHandler s_handler;

//! Counts the handlers, 0 while there is none. Set by Main.
static volatile uint32_t s_session;
static uint32_t s_last_session;

// System work queue only
static AccelManagerState *s_accel;
static AccelRawData s_samples[SAMPLES_PER_UPDATE];
static FlickState s_state;
static FlickSample s_base;
static bool s_can_start;
static bool s_reading;

static void prv_rest_in(uint32_t delay_ms) {
  pbl_delayed_work_reschedule(&pbl_sys_workq, &s_rest_work, PBL_MSEC(delay_ms));
}

static void prv_wait(const FlickSample *base) {
  s_base = *base;
  s_can_start = flick_can_start(base);
  accel_manager_watch_movement(AccelMovementWatcher_Flick, true);
  prv_rest_in(REST_INTERVAL_MS);
}

static void prv_rest(struct pbl_work *work) {
  AccelData data;
  if (s_accel == nullptr || s_reading) {
    return;
  }
  if (accel_manager_peek(&data) != 0) {
    prv_rest_in(REST_INTERVAL_MS);
    return;
  }
  prv_wait(&(FlickSample){.x = data.x, .y = data.y, .z = data.z});
}

static void prv_flicked(void *session) {
  if (s_handler != nullptr && (uint32_t)(uintptr_t)session == s_session) {
    s_handler();
  }
}

static void prv_stop_reading(void) {
  s_reading = false;
  accel_manager_set_sample_buffer(s_accel, nullptr, 0);
  accel_manager_set_sampling_rate(s_accel, IDLE_RATE);
}

static void prv_read_samples(uint32_t num) {
  for (uint32_t i = 0; i < num; i++) {
    const FlickSample sample = {.x = s_samples[i].x, .y = s_samples[i].y, .z = s_samples[i].z};
    const FlickResult result = flick_add(&s_state, &sample);
    if (result == FlickWaiting) {
      continue;
    }
    PBL_LOG_DBG("%s after %u samples", (result == FlickSeen) ? "Flick" : "No flick",
                s_state.samples);
    prv_stop_reading();
    if (result == FlickSeen) {
      main_work_call(prv_flicked, (void *)(uintptr_t)s_session);
    }
    const FlickSample base = flick_get_position(&s_state);
    prv_wait(&base);
    prv_rest_in(SETTLE_DELAY_MS);
    return;
  }
}

static void prv_data_ready(void *context) {
  bool more = true;
  // A callback may be left from before the handler was removed
  while (more && s_accel != nullptr) {
    uint64_t timestamp_ms;
    uint32_t generation;
    const uint32_t num = accel_manager_get_num_samples(s_accel, &timestamp_ms, &generation);
    if (s_reading) {
      prv_read_samples(num);
    }
    accel_manager_consume_samples(s_accel, num, generation, &more);
  }
}

static void prv_movement(void *data, void *context) {
  // It may have been for the light or the lock
  if (s_accel == nullptr || s_reading) {
    return;
  }
  if (!s_can_start) {
    prv_rest_in(SETTLE_DELAY_MS);
    return;
  }
  pbl_delayed_work_cancel(&s_rest_work);
  s_reading = true;
  flick_start(&s_state, &s_base);
  accel_manager_set_sampling_rate(s_accel, READ_RATE);
  accel_manager_set_sample_buffer(s_accel, s_samples, PBL_ARRAY_SIZE(s_samples));
}

PBL_WIRE_SUBSCRIBER_DEFINE(wrist_flick_movement, accel_movement_chan, prv_movement, nullptr,
                           pbl_wire_sys_workq);

static void prv_update(struct pbl_work *work) {
  const bool on = (s_session != 0U);
  if (on == (s_accel != nullptr)) {
    return;
  }
  if (on) {
    // Without a buffer, the samples stay in the accelerometer
    s_accel = accel_manager_data_subscribe(IDLE_RATE, prv_data_ready, nullptr, PebbleTask_SysWorkq);
    s_can_start = false;
    prv_rest_in(START_DELAY_MS);
  } else {
    pbl_delayed_work_cancel(&s_rest_work);
    accel_manager_watch_movement(AccelMovementWatcher_Flick, false);
    accel_manager_data_unsubscribe(s_accel);
    s_accel = nullptr;
    s_reading = false;
  }
}

void wrist_flick_start(WristFlickHandler handler) {
  if (!shell_prefs_get_wrist_flick() || device_mode_is_low_power() || handler == s_handler) {
    return;
  }
  s_handler = handler;
  if (++s_last_session == 0U) {
    s_last_session++;
  }
  s_session = s_last_session;
  pbl_work_submit(&pbl_sys_workq, &s_update_work);
}

void wrist_flick_stop(WristFlickHandler handler) {
  if (s_handler == nullptr || handler != s_handler) {
    return;
  }
  s_handler = nullptr;
  s_session = 0U;
  pbl_work_submit(&pbl_sys_workq, &s_update_work);
}
