/* PIN storage and lockout logic. No firmware dependencies. */
#include "lock_core.h"

#include <string.h>

static void prv_hash_pin(const uint8_t salt[LOCK_SALT_LEN], const char pin[LOCK_PIN_LEN],
                         LockHashFn hash, uint8_t out[LOCK_HASH_LEN]) {
  uint8_t buf[LOCK_SALT_LEN + LOCK_PIN_LEN];
  memcpy(buf, salt, LOCK_SALT_LEN);
  memcpy(buf + LOCK_SALT_LEN, pin, LOCK_PIN_LEN);
  hash(buf, sizeof(buf), out);
}

// Constant-time comparison, so the time taken does not reveal the matching prefix.
static bool prv_equal(const uint8_t *a, const uint8_t *b, size_t len) {
  uint8_t diff = 0;
  for (size_t i = 0; i < len; i++) {
    diff |= (uint8_t)(a[i] ^ b[i]);
  }
  return diff == 0;
}

uint32_t lock_core_backoff_s(uint8_t failures) {
  if (failures < LOCK_BACKOFF_FREE_TRIES) {
    return 0;
  }
  uint32_t wait = LOCK_BACKOFF_BASE_S;
  for (uint8_t i = LOCK_BACKOFF_FREE_TRIES; i < failures && wait < LOCK_BACKOFF_MAX_S; i++) {
    wait *= 2;
  }
  return wait > LOCK_BACKOFF_MAX_S ? LOCK_BACKOFF_MAX_S : wait;
}

void lock_core_set_pin(LockRecord *rec, const char pin[LOCK_PIN_LEN],
                       const uint8_t salt[LOCK_SALT_LEN], LockHashFn hash) {
  memcpy(rec->salt, salt, LOCK_SALT_LEN);
  prv_hash_pin(rec->salt, pin, hash, rec->hash);
  rec->set = true;
  rec->failures = 0;
  rec->locked_until_s = 0;
}

uint32_t lock_core_retry_after_s(const LockRecord *rec, uint32_t now_s) {
  if (rec->locked_until_s <= now_s) {
    return 0;
  }
  return rec->locked_until_s - now_s;
}

LockResult lock_core_check_pin(LockRecord *rec, const char pin[LOCK_PIN_LEN], uint32_t now_s,
                               LockHashFn hash) {
  if (!rec->set) {
    return LockResultNoPin;
  }
  if (lock_core_retry_after_s(rec, now_s) > 0) {
    return LockResultLockedOut;
  }

  uint8_t candidate[LOCK_HASH_LEN];
  prv_hash_pin(rec->salt, pin, hash, candidate);
  if (prv_equal(candidate, rec->hash, LOCK_HASH_LEN)) {
    rec->failures = 0;
    rec->locked_until_s = 0;
    return LockResultOk;
  }

  if (rec->failures < UINT8_MAX) {
    rec->failures++;
  }
  rec->locked_until_s = now_s + lock_core_backoff_s(rec->failures);
  return LockResultWrong;
}
