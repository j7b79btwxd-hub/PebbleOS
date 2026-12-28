/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "lock_core.h"
#include "lock_state.h"

#include <errno.h>
#include <string.h>

#include <pbl/crypto/sha256.h>
#include <pbl/drivers/rng.h>
#include <pbl/kernel/work.h>
#include <pbl/logging/logging.h>

#include <pebble/core/event_loop.h>
#include <pebble/process_management/app_manager.h>
#include <pebble/services/accel_manager.h>
#include <pebble/services/battery/battery_charger.h>
#include <pebble/services/lock.h>
#include <pebble/services/persist.h>
#include <pebble/shell/normal/watchface.h>
#include <pebble/syscalls.h>

PBL_LOG_MODULE_DEFINE(service_lock, CONFIG_SERVICE_LOCK_LOG_LEVEL);

//! Persist store holding the PIN record. Fixed UUID, not synced with the phone.
static const Uuid s_lock_store_uuid = {
  0x6f, 0x3a, 0x0c, 0x52, 0x9d, 0x1e, 0x4b, 0x7a, 0x8c, 0x2e, 0x1a, 0x5d, 0x7e, 0x9f, 0x3b, 0x41,
};
#define LOCK_RECORD_KEY 1

static LockModel s_model;

//! Auto-lock after this many minutes without the watch moving
#define AUTO_LOCK_IDLE_MINS 5
//! Same orientation-delta threshold the stationary service uses
#define AUTO_LOCK_ACCEL_DELTA 50

static struct pbl_wallclock_work s_idle_timer;
static AccelData s_idle_ref;
static bool s_idle_ref_valid;
static uint8_t s_idle_mins;

static void prv_hash(const uint8_t *data, size_t len, uint8_t *out) {
  pbl_sha256(data, len, out);
}

//! Wall-clock seconds. Stored lockouts survive reboots since they live in persist.
static uint32_t prv_now_s(void) {
  return (uint32_t)pbl_realtime();
}

static int prv_save(void) {
  int rv =
      persist_service_set(&s_lock_store_uuid, LOCK_RECORD_KEY, &s_model.pin, sizeof(s_model.pin));
  if (rv < 0) {
    PBL_LOG_ERR("Lock record not saved: %d", rv);
    return -EIO;
  }
  return 0;
}

static uint32_t prv_accel_delta(const AccelData *a, const AccelData *b) {
  return (uint32_t)(abs(a->x - b->x) + abs(a->y - b->y) + abs(a->z - b->z));
}

//! Lock, and leave any running app
static void prv_auto_lock(void) {
  if (!lock_service_is_pin_set() || lock_service_is_locked()) {
    return;
  }
  lock_service_lock();
  // Launching the watchface when it is already running is ignored.
  app_manager_put_launch_app_event(&(AppLaunchEventConfig){
    .id = watchface_get_default_install_id(),
    .common.reason = APP_LAUNCH_SYSTEM,
  });
}

//! The charger only connects once the watch is off the wrist
static void prv_battery_connection_changed([[maybe_unused]] void *data,
                                           [[maybe_unused]] void *context) {
  if (battery_is_usb_connected()) {
    prv_auto_lock();
  }
}

static struct pbl_wire_subscriber s_battery_connection_subscriber = {
  .chan = &battery_connection_chan,
  .fn = prv_battery_connection_changed,
};

static void prv_idle_check(void *unused) {
  AccelData cur;
  if (accel_manager_peek(&cur) != 0) {
    return;
  }
  if (!s_idle_ref_valid || prv_accel_delta(&cur, &s_idle_ref) >= AUTO_LOCK_ACCEL_DELTA) {
    s_idle_ref = cur;
    s_idle_ref_valid = true;
    s_idle_mins = 0;
    return;
  }
  if (s_idle_mins < UINT8_MAX) {
    s_idle_mins++;
  }
  if (s_idle_mins >= AUTO_LOCK_IDLE_MINS) {
    prv_auto_lock();
  }
}

//! Runs on the system work queue every minute; hands the check to Main.
static void prv_idle_tick(struct pbl_work *work) {
  if (!lock_service_is_pin_set() || lock_service_is_locked()) {
    s_idle_mins = 0;
    return;
  }
  main_work_call(prv_idle_check, nullptr);
}

void lock_service_init(void) {
  // Kept open for the life of the firmware
  persist_service_client_open(&s_lock_store_uuid);

  pbl_wire_subscribe(&s_battery_connection_subscriber);
  pbl_wallclock_work_init(&s_idle_timer, prv_idle_tick);
  pbl_wallclock_work_start(&pbl_sys_workq_high, &s_idle_timer, 60, 1);

  LockRecord rec;
  int rv = persist_service_get(&s_lock_store_uuid, LOCK_RECORD_KEY, &rec, sizeof(rec));
  if (rv == 0 && rec.set) {
    s_model.pin = rec;
    s_model.state = LockStateLocked;
  } else {
    memset(&s_model, 0, sizeof(s_model));
  }
}

bool lock_service_is_pin_set(void) {
  return s_model.pin.set;
}

bool lock_service_is_locked(void) {
  return s_model.state == LockStateLocked;
}

void lock_service_lock(void) {
  lock_model_lock(&s_model);
}

int lock_service_set_pin(const char pin[4]) {
  for (int i = 0; i < LOCK_PIN_LEN; i++) {
    if (pin[i] < '0' || pin[i] > '9') {
      return -EINVAL;
    }
  }

  uint8_t salt[LOCK_SALT_LEN];
  if (pbl_rng_read(RNG, salt, sizeof(salt)) != 0) {
    return -EIO;
  }
  lock_core_set_pin(&s_model.pin, pin, salt, prv_hash);
  return prv_save();
}

LockAttemptResult lock_service_try_unlock(const char pin[4]) {
  LockResult before = lock_core_check_pin(&s_model.pin, pin, prv_now_s(), prv_hash);
  // lock_core_check_pin already updated failures and lockout, so persist them.
  if (prv_save() != 0) {
    PBL_LOG_WRN("Lock attempt not persisted");
  }

  switch (before) {
    case LockResultOk:
      s_model.state = LockStateUnlocked;
      return LockAttemptOk;
    case LockResultWrong:
      return LockAttemptWrong;
    case LockResultLockedOut:
      return LockAttemptLockedOut;
    case LockResultNoPin:
      return LockAttemptNoPin;
  }
  return LockAttemptWrong;
}

uint32_t lock_service_retry_after_s(void) {
  return lock_core_retry_after_s(&s_model.pin, prv_now_s());
}
