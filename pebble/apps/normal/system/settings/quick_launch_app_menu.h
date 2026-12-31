/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <pebble/graphics/ui/window.h>
#include <pebble/shell/normal/quick_launch.h>

typedef enum QuickLaunchMenuCategory {
  //! Entries that are only visible in Quick Launch, e.g. the system toggles.
  QuickLaunchMenuCategoryActions,
  //! Regular launcher apps.
  QuickLaunchMenuCategoryApps,
} QuickLaunchMenuCategory;

typedef enum QuickLaunchPress {
  QuickLaunchPressTap, //!< Up and Down only
  QuickLaunchPressDouble,
  QuickLaunchPressHold,
} QuickLaunchPress;

//! @return The app or action of a button, or INSTALL_ID_INVALID
AppInstallId quick_launch_press_get_app(ButtonId button, QuickLaunchPress press);

//! @param button The button whose binding is being edited.
//! @param press The kind of press that the binding is for.
//! @param category Which kind of target the menu lists.
//! @param parent The category menu to unwind along with this one on selection.
void quick_launch_app_menu_window_push(ButtonId button, QuickLaunchPress press,
                                       QuickLaunchMenuCategory category, Window *parent);
