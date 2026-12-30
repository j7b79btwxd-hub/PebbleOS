/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/kernel/time.h>
#include <pbl/util/size.h>

#include <pbl_test.h>
#include <pebble/services/device_mode.h>
#include <pebble/services/notifications/alerts.h>
#include <pebble/services/notifications/alerts_preferences.h>
#include <pebble/services/notifications/alerts_private.h>

// Stubs
/////////////////////////////////
#include <fake_rtc.h>

// Overrides
/////////////////////////////////
void do_not_disturb_init(void) {
  return;
}

void do_not_disturb_handle_pref_synced(void) {
  return;
}

void vibe_intensity_init(void) {
  return;
}

static bool s_low_power_active = false;

bool low_power_is_active(void) {
  return s_low_power_active;
}

static bool s_settings[ModeSettingCount];

uint8_t device_mode_get_current_setting(ModeSetting setting) {
  return s_settings[setting];
}

#define NOTIFICATION_VIBE_HOLDOFF_TICKS 3073024 // Just above 3 seconds
// Setup
/////////////////////////////////

PBL_TEST_SETUP(alerts) {
  for (ModeSetting i = 0; i < ModeSettingCount; i++) {
    s_settings[i] = (i != ModeSettingCallSound && i != ModeSettingNotificationSound);
  }
  s_low_power_active = false;
  // The last vibration of the previous test is long over
  fake_rtc_set_ticks(pbl_uptime_ticks() + NOTIFICATION_VIBE_HOLDOFF_TICKS);
  alerts_set_mask(AlertMaskAllOn);
}

PBL_TEST_TEARDOWN(alerts) {
}

// Tests
/////////////////////////////////

PBL_TEST(alerts, enabled) {
  alerts_set_mask(AlertMaskAllOn);
  pbl_test_assert(alerts_get_mask() == AlertMaskAllOn);

  // Should allow all notifications to go through
  pbl_test_assert(alerts_should_notify_for_type(AlertMobile));
  pbl_test_assert(alerts_should_notify_for_type(AlertReminder));
  pbl_test_assert(alerts_should_notify_for_type(AlertPhoneCall));

  // Should not allow invalid Notifications though
  pbl_test_assert(!alerts_should_notify_for_type(AlertInvalid));
}

PBL_TEST(alerts, disabled) {
  pbl_test_assert(alerts_get_mask() == AlertMaskAllOn);

  // Should not allow any notifications through
  alerts_set_mask(AlertMaskAllOff);

  pbl_test_assert(!alerts_should_notify_for_type(AlertInvalid));
  pbl_test_assert(!alerts_should_notify_for_type(AlertMobile));
  pbl_test_assert(!alerts_should_notify_for_type(AlertReminder));
  pbl_test_assert(!alerts_should_notify_for_type(AlertPhoneCall));
}

PBL_TEST(alerts, low_power) {
  pbl_test_assert(alerts_get_mask() == AlertMaskAllOn);

  // Should not allow any notifications through while in low power
  s_low_power_active = true;

  pbl_test_assert(!alerts_should_notify_for_type(AlertInvalid));
  pbl_test_assert(!alerts_should_notify_for_type(AlertMobile));
  pbl_test_assert(!alerts_should_notify_for_type(AlertReminder));
  pbl_test_assert(!alerts_should_notify_for_type(AlertPhoneCall));
}

PBL_TEST(alerts, phone_calls_only) {
  pbl_test_assert(alerts_get_mask() == AlertMaskAllOn);

  alerts_set_mask(AlertMaskPhoneCalls);

  // Should allow a phone call notification
  pbl_test_assert(alerts_should_notify_for_type(AlertPhoneCall));

  // Should not allow any other notifications through
  pbl_test_assert(!alerts_should_notify_for_type(AlertInvalid));
  pbl_test_assert(!alerts_should_notify_for_type(AlertMobile));
  pbl_test_assert(!alerts_should_notify_for_type(AlertReminder));
}

PBL_TEST(alerts, migration) {
  pbl_test_assert(alerts_get_mask() == AlertMaskAllOn);

  alerts_set_mask(AlertMaskAllOnLegacy);

  pbl_test_assert(alerts_get_mask() == AlertMaskAllOn);
}

PBL_TEST(alerts, mode_silences_notifications) {
  s_settings[ModeSettingNotifications] = false;
  s_settings[ModeSettingNotificationLight] = false;

  const AlertType types[] = {AlertMobile, AlertReminder, AlertOther};
  for (size_t i = 0; i < PBL_ARRAY_SIZE(types); i++) {
    pbl_test_assert(alerts_should_notify_for_type(types[i]));
    pbl_test_assert(!alerts_should_vibrate_for_type(types[i]));
    pbl_test_assert(!alerts_should_enable_backlight_for_type(types[i]));
  }
  pbl_test_assert(alerts_should_vibrate_for_type(AlertPhoneCall));
  // It lights the display to be answered
  pbl_test_assert(alerts_should_enable_backlight_for_type(AlertPhoneCall));
}

PBL_TEST(alerts, mode_silences_calls) {
  s_settings[ModeSettingCalls] = false;
  s_settings[ModeSettingNotificationLight] = false;

  pbl_test_assert(alerts_should_notify_for_type(AlertPhoneCall));
  pbl_test_assert(!alerts_should_vibrate_for_type(AlertPhoneCall));
  pbl_test_assert(!alerts_should_enable_backlight_for_type(AlertPhoneCall));
  pbl_test_assert(alerts_should_vibrate_for_type(AlertMobile));
}

PBL_TEST(alerts, sound_is_apart_from_vibration) {
  s_settings[ModeSettingCallSound] = true;
  s_settings[ModeSettingCalls] = false;

  pbl_test_assert(alerts_should_sound_for_type(AlertPhoneCall));
  pbl_test_assert(!alerts_should_vibrate_for_type(AlertPhoneCall));
  pbl_test_assert(!alerts_should_sound_for_type(AlertMobile));

  s_settings[ModeSettingNotificationSound] = true;
  pbl_test_assert(alerts_should_sound_for_type(AlertMobile));
  alerts_set_mask(AlertMaskAllOff);
  pbl_test_assert(!alerts_should_sound_for_type(AlertMobile));
}

PBL_TEST(alerts, vibrations_have_a_holdoff) {
  pbl_test_assert(alerts_should_vibrate_for_type(AlertMobile));
  alerts_set_notification_vibe_timestamp();
  pbl_test_assert(!alerts_should_vibrate_for_type(AlertMobile));
  fake_rtc_set_ticks(pbl_uptime_ticks() + NOTIFICATION_VIBE_HOLDOFF_TICKS);
  pbl_test_assert(alerts_should_vibrate_for_type(AlertMobile));
}
