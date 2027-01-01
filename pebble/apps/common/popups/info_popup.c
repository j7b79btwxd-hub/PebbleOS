/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pebble/graphics/ui/window.h>
#include <pebble/graphics/ui/window_stack.h>
#include <pebble/popups/info_popup.h>
#include <pebble/ui/modals/modal_manager.h>
#include <pebble/ui/title_box.h>

#define REMOVE_DELAY_MS 100

static Window s_window;
static TitleBox s_box;
static AppTimer *s_remove_timer;
static bool s_loaded;

// The press or touch that dismissed the box, until its release
static ButtonId s_held_button = NUM_BUTTONS;
static bool s_touch_held;

static bool prv_is_shown(void) {
  return s_loaded && modal_manager_is_window_visible(&s_window);
}

static void prv_remove(void *context) {
  if (s_window.is_render_scheduled) {
    // The screen still has the box
    s_remove_timer = app_timer_register(REMOVE_DELAY_MS, prv_remove, nullptr);
    return;
  }
  s_remove_timer = nullptr;
  window_stack_remove(&s_window, false /* animated */);
}

static void prv_cancel_remove(void) {
  if (s_remove_timer) {
    app_timer_cancel(s_remove_timer);
    s_remove_timer = nullptr;
  }
}

static void prv_handle_hidden(void *context) {
  // The window goes once a frame without the box is out, as nothing redraws the screen below
  prv_cancel_remove();
  s_remove_timer = app_timer_register(REMOVE_DELAY_MS, prv_remove, nullptr);
}

//! Transparent
static void prv_window_update_proc(Layer *layer, GContext *ctx) {
}

static void prv_unload(Window *window) {
  prv_cancel_remove();
  title_box_deinit(&s_box);
  window_deinit(window);
  s_loaded = false;
}

void info_popup_show(const char *title, const char *text) {
  prv_cancel_remove();
  if (!s_loaded) {
    window_init(&s_window, WINDOW_NAME("Info Popup"));
    window_set_window_handlers(&s_window, &(WindowHandlers){.unload = prv_unload});
    window_set_focusable(&s_window, false);
    window_set_transparent(&s_window, true);
    layer_set_update_proc(&s_window.layer, prv_window_update_proc);
    s_box = (TitleBox){};
    title_box_init(&s_box, &s_window.layer);
    s_box.hidden = prv_handle_hidden;
    s_loaded = true;
    modal_window_push(&s_window, ModalPriorityOverlay, false /* animated */);
  }
  title_box_show(&s_box, title, text);
}

bool info_popup_handle_button(ButtonId id, bool down) {
  if (!down) {
    const bool held = (id == s_held_button);
    if (held) {
      s_held_button = NUM_BUTTONS;
    }
    return held;
  }
  if (!prv_is_shown() || (id != BUTTON_ID_BACK && id != BUTTON_ID_SELECT)) {
    return false;
  }
  if (!title_box_dismiss(&s_box)) {
    return false;
  }
  s_held_button = id;
  return true;
}

bool info_popup_handle_touch(const TouchEvent *touch) {
  if (touch->type == TouchEvent_Touchdown) {
    s_touch_held = prv_is_shown() && title_box_dismiss_at(&s_box, GPoint(touch->x, touch->y));
    return s_touch_held;
  }
  const bool held = s_touch_held;
  if (touch->type == TouchEvent_Liftoff) {
    s_touch_held = false;
  }
  return held;
}
