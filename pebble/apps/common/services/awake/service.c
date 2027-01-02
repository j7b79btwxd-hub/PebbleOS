/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/kernel/mutex.h>
#include <pbl/kernel/time.h>
#include <pbl/kernel/work.h>
#include <pbl/util/math.h>

#include <pebble/services/awake.h>
#include <pebble/services/device_mode.h>
#include <pebble/services/light.h>

PBL_WIRE_CHANNEL_DEFINE(awake_chan);

//! The user can't have reacted to the display this soon after it woke
#define UNSEEN_MS 200

static void prv_timeout(struct pbl_work *work);
static PBL_DELAYED_WORK_DEFINE(s_work, prv_timeout);

//! Guards the state below. The light service must not hold its own lock when it calls this one.
static PBL_MUTEX_DEFINE(s_mutex);
//! Awake until then, in ticks, whether the light is on or not
static uint64_t s_until;
static uint64_t s_unseen_until;
static bool s_raised;
//! Used since it last fell asleep
static bool s_used;
//! Last state published
static bool s_awake = true;

static bool prv_is_awake(void) {
  return pbl_uptime_ticks() < s_until || light_is_on();
}

static void prv_update(void) {
  const uint64_t now = pbl_uptime_ticks();
  if (now < s_until) {
    pbl_delayed_work_reschedule(&pbl_sys_workq, &s_work, PBL_MSEC(pbl_ticks_to_ms(s_until - now)));
  } else {
    pbl_delayed_work_cancel(&s_work);
  }
  const bool awake = prv_is_awake();
  if (awake != s_awake) {
    s_awake = awake;
    pbl_wire_publish(&awake_chan, (void *)(uintptr_t)awake);
  }
}

static void prv_timeout(struct pbl_work *work) {
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  prv_update();
  pbl_mutex_unlock(&s_mutex);
}

static void prv_light_changed(void *data, void *context) {
  prv_timeout(nullptr);
}

PBL_WIRE_SUBSCRIBER_DEFINE(awake_light, backlight_chan, prv_light_changed, nullptr,
                           pbl_wire_sys_workq);

//! @param used False if the watch woke by itself
static void prv_extend(uint32_t time_ms, bool used) {
  const uint64_t now = pbl_uptime_ticks();
  if (used) {
    s_unseen_until = 0;
  } else if (!prv_is_awake()) {
    s_unseen_until = now + pbl_ms_to_ticks(UNSEEN_MS);
    s_used = false;
  }
  s_used |= used;
  s_until = PBL_MAX(s_until, now + pbl_ms_to_ticks(time_ms));
  prv_update();
}

bool awake_is_awake(void) {
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  const bool awake = prv_is_awake();
  pbl_mutex_unlock(&s_mutex);
  return awake;
}

bool awake_is_seen(void) {
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  const bool seen = prv_is_awake() && pbl_uptime_ticks() >= s_unseen_until;
  pbl_mutex_unlock(&s_mutex);
  return seen;
}

void awake_note_use(void) {
  const uint32_t time_ms = light_get_on_time_ms(true /* user_initiated */);
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  prv_extend(time_ms, true);
  pbl_mutex_unlock(&s_mutex);
}

void awake_note_attention(void) {
  const uint32_t time_ms = light_get_on_time_ms(false /* user_initiated */);
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  prv_extend(time_ms, false);
  pbl_mutex_unlock(&s_mutex);
}

void awake_set_raised(bool raised) {
  const uint32_t auto_ms = light_get_on_time_ms(false /* user_initiated */);
  const uint32_t raise_ms = device_mode_get_raise_time_ms(device_mode_get());
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  if (raised) {
    // While the light is on, it decides when the raise ends
    prv_extend(light_is_on() ? auto_ms : raise_ms, false);
  } else if (s_raised) {
    // As for the light: a use only gets the automatic time from here on
    const uint64_t end = pbl_uptime_ticks() + pbl_ms_to_ticks(auto_ms);
    s_until = s_used ? PBL_MIN(s_until, end) : 0;
    prv_update();
  }
  s_raised = raised;
  pbl_mutex_unlock(&s_mutex);
}

void awake_end(void) {
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  s_until = 0;
  s_raised = false;
  prv_update();
  pbl_mutex_unlock(&s_mutex);
}
