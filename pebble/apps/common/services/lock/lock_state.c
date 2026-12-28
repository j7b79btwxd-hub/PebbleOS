/* Lock state, PIN entry and notification redaction. No firmware dependencies. */
#include "lock_state.h"

#include <string.h>

void pin_entry_reset(PinEntry *entry) {
  memset(entry, 0, sizeof(*entry));
  entry->digits[0] = '0';
}

static void prv_set_digit(PinEntry *entry, char digit) {
  entry->digits[entry->count] = digit;
  entry->cursor = 0;
}

PinOutcome pin_entry_handle(PinEntry *entry, PinEvent event, char digit) {
  switch (event) {
    case PinEventUp:
      entry->cursor = (uint8_t)((entry->cursor + 1) % 10);
      entry->digits[entry->count] = (char)('0' + entry->cursor);
      break;

    case PinEventDown:
      entry->cursor = (uint8_t)((entry->cursor + 9) % 10);
      entry->digits[entry->count] = (char)('0' + entry->cursor);
      break;

    case PinEventSelect:
      prv_set_digit(entry, (char)('0' + entry->cursor));
      entry->count++;
      if (entry->count == LOCK_PIN_LEN) {
        return PinOutcomeSubmitted;
      }
      entry->digits[entry->count] = '0';
      break;

    case PinEventTapDigit:
      if (digit < '0' || digit > '9') {
        break;
      }
      entry->digits[entry->count] = digit;
      entry->cursor = (uint8_t)(digit - '0');
      entry->count++;
      if (entry->count == LOCK_PIN_LEN) {
        return PinOutcomeSubmitted;
      }
      entry->digits[entry->count] = '0';
      entry->cursor = 0;
      break;

    case PinEventBack:
    case PinEventTapBackspace:
      if (entry->count == 0) {
        return event == PinEventBack ? PinOutcomeCancelled : PinOutcomeEditing;
      }
      entry->count--;
      entry->digits[entry->count] = '0';
      entry->cursor = 0;
      break;
  }
  return PinOutcomeEditing;
}

void lock_model_lock(LockModel *model) {
  if (model->pin.set) {
    model->state = LockStateLocked;
  }
}

LockResult lock_model_try_unlock(LockModel *model, const char pin[LOCK_PIN_LEN], uint32_t now_s,
                                 LockHashFn hash) {
  LockResult result = lock_core_check_pin(&model->pin, pin, now_s, hash);
  if (result == LockResultOk) {
    model->state = LockStateUnlocked;
  }
  return result;
}

NotificationView lock_redact_notification(LockState state, const char *app_name, int icon_id,
                                          const char *body) {
  NotificationView view = {
    .app_name = app_name,
    .icon_id = icon_id,
    .body = body,
    .hint = NULL,
  };
  if (state == LockStateLocked) {
    view.body = NULL;
    view.hint = "Unlock to display notification";
  }
  return view;
}
