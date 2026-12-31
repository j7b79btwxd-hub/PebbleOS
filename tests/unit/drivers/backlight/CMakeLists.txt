# SPDX-FileCopyrightText: 2026 Core Devices LLC
# SPDX-License-Identifier: Apache-2.0

pbl_unit_test(test_backlight
  SOURCES
    drivers/base/device.c
    drivers/backlight/backlight.c
  DEFINES
    CONFIG_DEVICE_LOG_LEVEL=0
)

pbl_unit_test(test_aw9364e
  SOURCES
    drivers/base/device.c
    drivers/backlight/backlight.c
    drivers/backlight/aw9364e.c
  DEFINES
    CONFIG_DEVICE_LOG_LEVEL=0
)
