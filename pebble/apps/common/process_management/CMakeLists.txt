# SPDX-FileCopyrightText: 2026 Core Devices LLC
# SPDX-License-Identifier: Apache-2.0

set(excl app_menu_data_source.c watchface_preview_store.c)
if(PBL_LINKER_SCRIPT)
  pbl_linker_sources(memory ram.ld)
  list(APPEND excl ram_native.c)
endif()
pbl_library()
file(GLOB sources CONFIGURE_DEPENDS *.c)
pbl_filter_sources(sources EXCLUDE ${excl})
pbl_library_sources(${sources})
pbl_library_sources_ifdef(CONFIG_APP_INSTALL app_menu_data_source.c)
pbl_library_sources_ifdef(CONFIG_WATCHFACE_PREVIEWS watchface_preview_store.c)
