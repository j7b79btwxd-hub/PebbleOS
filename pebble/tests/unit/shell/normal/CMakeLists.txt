# SPDX-FileCopyrightText: 2026 Core Devices LLC
# SPDX-License-Identifier: Apache-2.0

pebble_unit_test(test_normal_system_app_state_machine
  SOURCES
    pebble/apps/normal/shell/normal/system_app_state_machine.c
)

pebble_unit_test(test_double_press
  SOURCES
    pebble/apps/normal/shell/normal/double_press.c
)

pebble_unit_test(test_watchface_modes
  SOURCES
    pebble/apps/normal/shell/normal/watchface_modes.c
  DEFINES CONFIG_SERVICE_LOCK
)

pebble_unit_test(test_app_idle_timeout
  SOURCES
    pebble/apps/normal/shell/normal/app_idle_timeout.c
)

pebble_unit_test(test_battery_ui_fsm
  SOURCES
    pebble/apps/normal/shell/normal/battery_ui_fsm.c
    pebble/apps/common/services/battery/battery_curve.c
  PLATFORMS emery
  DEFINES
    CONFIG_BATTERY_WARNING_FIRST_PERCENT=0
    CONFIG_BATTERY_WARNING_SECOND_PERCENT=0
    CONFIG_SERVICE_BATTERY_LOW_POWER_PERCENT=5
    CONFIG_SERVICE_BATTERY_CAPACITY_HOURS=144
)

pebble_unit_test(test_battery_ui_fsm_percent
  SOURCE test_battery_ui_fsm.c
  SOURCES
    pebble/apps/normal/shell/normal/battery_ui_fsm.c
    pebble/apps/common/services/battery/battery_curve.c
  PLATFORMS emery
  DEFINES
    CONFIG_BATTERY_WARNING_FIRST_PERCENT=12
    CONFIG_BATTERY_WARNING_SECOND_PERCENT=8
    CONFIG_SERVICE_BATTERY_LOW_POWER_PERCENT=5
    CONFIG_SERVICE_BATTERY_CAPACITY_HOURS=144
)

pebble_unit_test(test_dark_mode_updater
  SOURCES
    pebble/apps/normal/shell/normal/dark_mode_updater.c
    tests/unit/support/fakes/fake_rtc.c
    pebble/tests/unit/support/fakes/fake_tz_storage.c
)

pebble_unit_test(test_update_reminder
  SOURCES
    pebble/apps/normal/shell/normal/update_reminder.c
  DEFINES CONFIG_SERVICE_LOCK
)

pebble_unit_test(test_status_ring
  SOURCES
    pebble/apps/normal/shell/normal/status_ring.c
  DEFINES
    CONFIG_SERVICE_AWAKE
    CONFIG_SERVICE_COMPOSITOR_RING
    CONFIG_SERVICE_LOCK
)

pebble_unit_test(test_shell_prefs
  MODULES settings
  SOURCES
    pebble/apps/normal/shell/normal/prefs.c
    tests/unit/support/fakes/fake_rtc.c
  DEFINES
    CONFIG_ACCEL_SENSITIVITY
    CONFIG_ALS_BITS=12
    CONFIG_APP_SCALING
    CONFIG_BACKLIGHT_HAS_COLOR
    CONFIG_DYNAMIC_BACKLIGHT
    CONFIG_ORIENTATION_MANAGER
    CONFIG_SERVICE_ACCEL_MANAGER_DEFAULT_SENSITIVITY=55
    CONFIG_SERVICE_HRM
    CONFIG_SERVICE_LIGHT_BACKLIGHT_DEFAULT_COLOR=0xFFFFFF
    CONFIG_SERVICE_LIGHT_DARK_THRESHOLD=100
    CONFIG_TOUCH
)

pebble_unit_test(test_prefs_sync
  SOURCES
    pebble/apps/normal/shell/normal/prefs_sync.c
)

pebble_unit_test(test_first_action
  SOURCES
    pebble/apps/normal/shell/normal/first_action.c
  DEFINES CONFIG_SERVICE_AWAKE
)
