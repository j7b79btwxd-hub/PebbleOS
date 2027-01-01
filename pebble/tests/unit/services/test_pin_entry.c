/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl_test.h>
#include <pebble/services/lock_entry.h>

PBL_TEST(pin_entry, select_needs_a_digit) {
  PinEntry entry;
  pin_entry_reset(&entry);
  pbl_test_assert_eq(entry.cursor, PIN_CURSOR_NONE);
  pin_entry_handle(&entry, PinEventSelect, 0);
  pbl_test_assert_eq(entry.count, 0);

  // Up starts at 0, Down at 9
  pin_entry_handle(&entry, PinEventUp, 0);
  pin_entry_handle(&entry, PinEventSelect, 0);
  pin_entry_handle(&entry, PinEventDown, 0);
  pin_entry_handle(&entry, PinEventSelect, 0);
  pbl_test_assert_eq(entry.count, 2);
  pbl_test_assert_eq(entry.digits[0], '0');
  pbl_test_assert_eq(entry.digits[1], '9');
  pbl_test_assert_eq(entry.cursor, PIN_CURSOR_NONE);
}

PBL_TEST(pin_entry, digits_wrap_around) {
  PinEntry entry;
  pin_entry_reset(&entry);
  pin_entry_handle(&entry, PinEventDown, 0);
  pin_entry_handle(&entry, PinEventUp, 0);
  pbl_test_assert_eq(entry.cursor, 0);
  pin_entry_handle(&entry, PinEventDown, 0);
  pbl_test_assert_eq(entry.cursor, 9);
}

PBL_TEST(pin_entry, submits_the_last_digit) {
  PinEntry entry;
  pin_entry_reset(&entry);
  for (char digit = '1'; digit < '4'; digit++) {
    pbl_test_assert_eq(pin_entry_handle(&entry, PinEventTapDigit, digit), PinOutcomeEditing);
  }
  pbl_test_assert_eq(pin_entry_handle(&entry, PinEventTapDigit, '4'), PinOutcomeSubmitted);
  pbl_test_assert_mem_eq(entry.digits, "1234", LOCK_PIN_LEN);
}

PBL_TEST(pin_entry, back_deletes_then_cancels) {
  PinEntry entry;
  pin_entry_reset(&entry);
  pin_entry_handle(&entry, PinEventTapDigit, '7');
  pin_entry_handle(&entry, PinEventUp, 0);
  pbl_test_assert_eq(pin_entry_handle(&entry, PinEventBack, 0), PinOutcomeEditing);
  pbl_test_assert_eq(entry.count, 0);
  pbl_test_assert_eq(entry.cursor, PIN_CURSOR_NONE);
  pbl_test_assert_eq(pin_entry_handle(&entry, PinEventBack, 0), PinOutcomeCancelled);
}
