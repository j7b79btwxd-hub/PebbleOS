# SPDX-FileCopyrightText: 2026 Core Devices LLC
# SPDX-License-Identifier: Apache-2.0

pbl_library()
pbl_library_sources(
  als_screen_compensation_fb.c
  als_screen_compensation_math.c
  als_screen_compensation_region.c
  console.c
  light_curve.c
  service.c
  raise.c
  raise_core.c
)
if(CONFIG_SERVICE_NOTIFICATIONS)
  pbl_library_sources(device_mode.c device_mode_schedule.c)
else()
  pbl_library_sources(device_mode_none.c)
endif()
