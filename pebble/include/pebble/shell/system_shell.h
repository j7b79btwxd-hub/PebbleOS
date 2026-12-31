/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stdbool.h>

#include <pebble/process_management/app_install_types.h>
#include <pebble/services/touch/edge_swipe.h>

typedef struct CompositorTransition CompositorTransition;
typedef struct LaunchConfigCommon LaunchConfigCommon;

const CompositorTransition *shell_get_watchface_compositor_animation(bool watchface_is_destination);

const CompositorTransition *shell_get_close_compositor_animation(AppInstallId current_app_id,
                                                                 AppInstallId next_app_id);

const CompositorTransition *shell_get_open_compositor_animation(AppInstallId current_app_id,
                                                                AppInstallId next_app_id,
                                                                const LaunchConfigCommon *config);

//! Open or close an app after a swipe from an edge of the display.
void shell_handle_edge_swipe(EdgeSwipeEdge edge);

//! Go to the watchface as a hand covers an app, if the settings say so.
void shell_handle_cover(void);
