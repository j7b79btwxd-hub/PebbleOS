# SPDX-FileCopyrightText: 2026 Core Devices LLC
# SPDX-License-Identifier: Apache-2.0

pbl_library()
if(CONFIG_SHELL_SDK)
  pbl_library_sources_glob(RECURSE sdk/*.c)
else()
  file(GLOB_RECURSE sources CONFIGURE_DEPENDS normal/*.c)
  if(NOT CONFIG_WATCHFACE_PREVIEWS)
    list(FILTER sources EXCLUDE REGEX "/watchface_previews(_generate)?\\.c$")
  endif()
  if(NOT CONFIG_SERVICE_COMPOSITOR_RING)
    list(FILTER sources EXCLUDE REGEX "/status_ring\\.c$")
  endif()
  pbl_library_sources(${sources})
endif()
