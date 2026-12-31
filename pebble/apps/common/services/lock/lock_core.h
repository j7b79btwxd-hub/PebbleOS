/* PIN storage and lockout logic. No firmware dependencies. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <pebble/services/lock_entry.h>

#define LOCK_SALT_LEN 16
#define LOCK_HASH_LEN 32

#define LOCK_BACKOFF_FREE_TRIES 3
#define LOCK_BACKOFF_BASE_S     30
#define LOCK_BACKOFF_MAX_S      (15 * 60)

//! Hashes `len` bytes into `out` (LOCK_HASH_LEN bytes). Firmware passes SHA-256.
typedef void (*LockHashFn)(const uint8_t *data, size_t len, uint8_t *out);

typedef struct {
  bool set; //!< A PIN has been set
  uint8_t salt[LOCK_SALT_LEN];
  uint8_t hash[LOCK_HASH_LEN]; //!< SHA-256(salt || pin)
  uint8_t failures;            //!< Consecutive wrong attempts
  uint32_t locked_until_s;     //!< Monotonic seconds; attempts refused before this
} LockRecord;

typedef enum {
  LockResultOk,
  LockResultWrong,
  LockResultLockedOut,
  LockResultNoPin,
} LockResult;

//! Sets a new PIN with the given salt. Clears the failure state.
void lock_core_set_pin(LockRecord *rec, const char pin[LOCK_PIN_LEN],
                       const uint8_t salt[LOCK_SALT_LEN], LockHashFn hash);

//! Checks a PIN attempt at time `now_s`, updating the failure state.
LockResult lock_core_check_pin(LockRecord *rec, const char pin[LOCK_PIN_LEN], uint32_t now_s,
                               LockHashFn hash);

//! Seconds until another attempt is allowed. 0 when allowed now.
uint32_t lock_core_retry_after_s(const LockRecord *rec, uint32_t now_s);

//! Wait for a given number of failures, in seconds. 0 below the free tries.
uint32_t lock_core_backoff_s(uint8_t failures);
