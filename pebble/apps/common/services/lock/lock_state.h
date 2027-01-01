/* Lock state, PIN entry and notification redaction. No firmware dependencies. */
#pragma once

#include "lock_core.h"

#include <stdbool.h>
#include <stddef.h>

#include <pebble/services/lock_entry.h>

typedef enum {
  LockStateUnlocked,
  LockStateLocked,
} LockState;

typedef struct {
  LockState state;
  LockRecord pin;
} LockModel;

//! Starts with an empty entry and the cursor on 0.
void pin_entry_reset(PinEntry *entry);

//! Applies one input event. `digit` is only read for PinEventTapDigit.
PinOutcome pin_entry_handle(PinEntry *entry, PinEvent event, char digit);

//! Locks the watch. Does nothing when no PIN is set.
void lock_model_lock(LockModel *model);

//! Unlocks on a right PIN, returns the check result.
LockResult lock_model_try_unlock(LockModel *model, const char pin[LOCK_PIN_LEN], uint32_t now_s,
                                 LockHashFn hash);

//! What a notification row shows. When locked, text and sender are hidden.
typedef struct {
  const char *app_name; //!< Always shown
  int icon_id;          //!< Always shown
  const char *body;     //!< NULL when hidden
  const char *hint;     //!< "Unlock to display notification" when hidden, NULL otherwise
} NotificationView;

NotificationView lock_redact_notification(LockState state, const char *app_name, int icon_id,
                                          const char *body);
