/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/kernel/malloc.h>

#include <pebble/apps/system/launcher/launcher.h>
#include <pebble/apps/system_app_ids.h>
#include <pebble/graphics/ui/input.h>
#include <pebble/process_management/app_install_manager.h>
#include <pebble/process_management/app_install_types.h>
#include <pebble/process_management/app_manager.h>
#include <pebble/services/compositor/compositor_transitions.h>
#include <pebble/services/touch/edge_swipe.h>
#include <pebble/shell/normal/watchface.h>
#include <pebble/shell/prefs.h>
#include <pebble/shell/system_shell.h>
#include <pebble/shell/system_theme.h>

#define WATCHFACE_SHUTTER_COLOR system_theme_get_bg_color()
#define HEALTH_SHUTTER_COLOR    PBL_IF_COLOR_ELSE(GColorBlack, GColorWhite)
#define ACTION_SHUTTER_COLOR    PBL_IF_COLOR_ELSE(GColorLightGray, GColorWhite)

static const CompositorTransition *prv_get_watchface_compositor_animation(
    CompositorTransitionDirection direction) {
  return PBL_IF_RECT_ELSE(compositor_shutter_transition_get(direction, WATCHFACE_SHUTTER_COLOR),
                          compositor_port_hole_transition_app_get(direction));
}

static const CompositorTransition *prv_get_health_compositor_animation(
    CompositorTransitionDirection direction) {
  return PBL_IF_RECT_ELSE(compositor_shutter_transition_get(direction, HEALTH_SHUTTER_COLOR),
                          compositor_port_hole_transition_app_get(direction));
}

// Health card navigation is mirrored when quick launched with Down (the app then sits below
// the watchface), so its open/close animations must be mirrored too.
static bool prv_health_launch_is_reversed(AppLaunchReason reason, ButtonId button,
                                          const void *args) {
  const AppQuickLaunchAction action = (AppQuickLaunchAction)(uintptr_t)args;
  return (reason == APP_LAUNCH_QUICK_LAUNCH) && (button == BUTTON_ID_DOWN) &&
         ((action == APP_QUICK_LAUNCH_ACTION_TAP) || (action == APP_QUICK_LAUNCH_ACTION_HOLD));
}

static const CompositorTransition *prv_health_open_transition(const LaunchConfigCommon *config) {
  if (prv_health_launch_is_reversed(config->reason, config->button, config->args)) {
    // Down quick launch: health enters from the bottom, pushing the watchface up
    return PBL_IF_RECT_ELSE(
        compositor_slide_transition_app_get(true /* slide_up */),
        compositor_port_hole_transition_app_get(CompositorTransitionDirectionDown));
  }
  return prv_get_health_compositor_animation(CompositorTransitionDirectionUp);
}

static CompositorTransitionDirection prv_health_close_direction(void) {
  const ProcessContext *context = app_manager_get_task_context();
  return prv_health_launch_is_reversed(context->launch_reason, context->launch_button,
                                       context->args)
             ? CompositorTransitionDirectionUp
             : CompositorTransitionDirectionDown;
}

static const CompositorTransition *prv_get_action_compositor_animation(
    CompositorTransitionDirection direction) {
  return PBL_IF_RECT_ELSE(compositor_shutter_transition_get(direction, ACTION_SHUTTER_COLOR),
                          nullptr);
}

const CompositorTransition *shell_get_watchface_compositor_animation(
    bool watchface_is_destination) {
  const CompositorTransitionDirection direction = watchface_is_destination
                                                      ? CompositorTransitionDirectionLeft
                                                      : CompositorTransitionDirectionRight;
  return prv_get_watchface_compositor_animation(direction);
}

static const CompositorTransition *prv_app_launcher_transition_animation(
    CompositorTransitionDirection direction) {
#if PBL_RECT
  const bool app_is_destination = (direction == CompositorTransitionDirectionRight);
  return compositor_launcher_app_transition_get(app_is_destination);
#else
  return compositor_port_hole_transition_app_get(direction);
#endif
}

static CompositorTransitionDirection prv_opposite(CompositorTransitionDirection direction) {
  switch (direction) {
    case CompositorTransitionDirectionUp:
      return CompositorTransitionDirectionDown;
    case CompositorTransitionDirectionDown:
      return CompositorTransitionDirectionUp;
    case CompositorTransitionDirectionLeft:
      return CompositorTransitionDirectionRight;
    case CompositorTransitionDirectionRight:
      return CompositorTransitionDirectionLeft;
    default:
      return direction;
  }
}

//! The panels around the watchface and the launcher move with the finger that slides them.
//! Except for the slide, the transitions are named after where the view goes, against the content.
static const CompositorTransition *prv_get_panel_compositor_animation(
    CompositorTransitionDirection direction) {
#if PBL_RECT
  if (direction == CompositorTransitionDirectionUp ||
      direction == CompositorTransitionDirectionDown) {
    return compositor_slide_transition_app_get(direction == CompositorTransitionDirectionUp);
  }
  return compositor_shutter_transition_get(prv_opposite(direction), ACTION_SHUTTER_COLOR);
#else
  return compositor_port_hole_transition_app_get(prv_opposite(direction));
#endif
}

static bool prv_opened_by_swipe(void) {
  const ProcessContext *context = app_manager_get_task_context();
  return context->launch_reason == APP_LAUNCH_USER && context->args == EDGE_SWIPE_LAUNCH_ARGS;
}

const CompositorTransition *shell_get_close_compositor_animation(AppInstallId current_app_id,
                                                                 AppInstallId next_app_id) {
  if (current_app_id == APP_ID_CONTROL_CENTER) {
    return prv_get_panel_compositor_animation(CompositorTransitionDirectionLeft);
  }
  if (current_app_id == APP_ID_NOTIFICATIONS && prv_opened_by_swipe()) {
    return prv_get_panel_compositor_animation(CompositorTransitionDirectionUp);
  }

  const CompositorTransition *res = nullptr;
  AppInstallEntry *app_entry = pbl_zalloc_check(sizeof(AppInstallEntry));

  if (app_install_get_entry_for_install_id(next_app_id, app_entry) &&
      app_install_entry_is_watchface(app_entry)) {
    if (current_app_id == APP_ID_LAUNCHER_MENU) {
      res = prv_get_watchface_compositor_animation(CompositorTransitionDirectionLeft);
      goto done;
    } else if (current_app_id == APP_ID_HEALTH_APP) {
      res = prv_get_health_compositor_animation(prv_health_close_direction());
      goto done;
    } else {
      res = prv_get_action_compositor_animation(CompositorTransitionDirectionLeft);
      goto done;
    }
  }

  if (next_app_id == APP_ID_LAUNCHER_MENU) {
    res = prv_app_launcher_transition_animation(CompositorTransitionDirectionLeft);
    goto done;
  }

  // If we get here, we don't use a compositor animation for the transition

done:
  pbl_free(app_entry);
  return res;
}

const CompositorTransition *shell_get_open_compositor_animation(AppInstallId current_app_id,
                                                                AppInstallId next_app_id,
                                                                const LaunchConfigCommon *config) {
  if (next_app_id == APP_ID_CONTROL_CENTER) {
    return prv_get_panel_compositor_animation(CompositorTransitionDirectionRight);
  }
  if (current_app_id == APP_ID_CONTROL_CENTER) {
    return prv_get_panel_compositor_animation(CompositorTransitionDirectionLeft);
  }

  const CompositorTransition *res = nullptr;
  AppInstallEntry *app_entry = pbl_zalloc_check(sizeof(AppInstallEntry));

  if (app_install_get_entry_for_install_id(current_app_id, app_entry)) {
    if (app_install_entry_is_watchface(app_entry)) {
      if (next_app_id == APP_ID_LAUNCHER_MENU) {
        res = prv_get_watchface_compositor_animation(CompositorTransitionDirectionRight);
        goto done;
      } else if (next_app_id == APP_ID_HEALTH_APP) {
        res = prv_health_open_transition(config);
        goto done;
      }
    } else if ((current_app_id == APP_ID_HEALTH_APP) &&
               app_install_get_entry_for_install_id(next_app_id, app_entry) &&
               app_install_entry_is_watchface(app_entry)) {
      res = prv_get_health_compositor_animation(prv_health_close_direction());
      goto done;
    }
  }

  if (current_app_id == APP_ID_LAUNCHER_MENU) {
    res = prv_app_launcher_transition_animation(CompositorTransitionDirectionRight);
    goto done;
  }

  // If we get here, we don't use a compositor animation for the transition

done:
  pbl_free(app_entry);
  return res;
}

#ifdef CONFIG_TOUCH_EDGE_SWIPES
static void prv_open_by_swipe(AppInstallId id, const void *args,
                              CompositorTransitionDirection direction) {
  app_manager_put_launch_app_event(&(AppLaunchEventConfig){
    .id = id,
    .common.reason = APP_LAUNCH_USER,
    .common.args = args,
    .common.transition = prv_get_panel_compositor_animation(direction),
  });
}

void shell_handle_edge_swipe(EdgeSwipeEdge edge) {
  static const LauncherMenuArgs s_launcher_args = {.reset_scroll = true};
  graphics_input_haptic(GraphicsHaptic_TouchTick);
  if (edge == EdgeSwipeEdge_Bottom && app_manager_get_current_app_id() == APP_ID_LAUNCHER_MENU) {
    watchface_launch_default(prv_get_panel_compositor_animation(CompositorTransitionDirectionUp));
    return;
  }
  if (!app_manager_is_watchface_running() &&
      (edge == EdgeSwipeEdge_Right || edge == EdgeSwipeEdge_Bottom)) {
    app_manager_close_current_app(true /* gracefully */);
    return;
  }
  switch (edge) {
    case EdgeSwipeEdge_Top:
      prv_open_by_swipe(APP_ID_NOTIFICATIONS, EDGE_SWIPE_LAUNCH_ARGS,
                        CompositorTransitionDirectionDown);
      break;
    case EdgeSwipeEdge_Left:
      prv_open_by_swipe(APP_ID_CONTROL_CENTER, EDGE_SWIPE_LAUNCH_ARGS,
                        CompositorTransitionDirectionRight);
      break;
    case EdgeSwipeEdge_Bottom:
      prv_open_by_swipe(APP_ID_LAUNCHER_MENU, &s_launcher_args, CompositorTransitionDirectionUp);
      break;
    default:
      break;
  }
}
#endif

void shell_handle_cover(void) {
  // Music stays, so that a covered watch can go on controlling it
  if (shell_prefs_get_cover_to_watchface() && app_manager_get_current_app_id() != APP_ID_MUSIC) {
    watchface_launch_default(shell_get_watchface_compositor_animation(true));
  }
}
