/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "../../system/watchface_carousel.h"
#include "watchface_previews_private.h"

#include <stdio.h>

#include <pbl/i18n/i18n.h>
#include <pbl/kernel/malloc.h>
#include <pbl/kernel/work.h>
#include <pbl/logging/logging.h>
#include <pbl/pp/session.h>
#include <pbl/util/math.h>
#include <pbl/util/size.h>

#include <pebble/applib/graphics/fonts.h>
#include <pebble/applib/graphics/graphics.h>
#include <pebble/apps/system_app_ids.h>
#include <pebble/core/event_loop.h>
#include <pebble/core/low_power.h>
#include <pebble/graphics/ui/window.h>
#include <pebble/graphics/ui/window_private.h>
#include <pebble/graphics/ui/window_stack.h>
#include <pebble/process_management/app_install_manager.h>
#include <pebble/process_management/app_manager.h>
#include <pebble/process_management/watchface_previews.h>
#include <pebble/services/app_cache.h>
#include <pebble/services/compositor/compositor.h>
#include <pebble/services/lock.h>
#include <pebble/shell/normal/watchface.h>
#include <pebble/shell/prefs.h>
#include <pebble/shell/system_theme.h>
#include <pebble/ui/modals/modal_manager.h>

#define MAX_WATCHFACES 64
//! Watchfaces without a picture, not to try again until the watch restarts
#define MAX_FAILED 16

//! For the window that asks to wait to come in
#define FIRST_START_MS 600
//! To see the full progress bar before the menu
#define FULL_BAR_MS 300
//! From the start of a watchface to its picture
#define TAKE_TIMEOUT_MS (15 * 1000)
//! Its binary may have to come from the phone first
#define START_TIMEOUT_MS  (60 * 1000)
#define REOPEN_TIMEOUT_MS (5 * 1000)

#define BAR_W      120
#define BAR_H      10
#define BAR_CORNER (BAR_H / 2)
//! The three texts together
#define TEXT_H 82

typedef struct {
  Window window;
  Layer layer;
  AppInstallId ids[MAX_WATCHFACES];
  uint8_t count;
  uint8_t next;
  uint8_t num_done; //!< with or without a picture
  AppInstallId current;
  bool is_started; //!< The current watchface runs
  bool is_retried; //!< The one before crashed on its way out, so it was started twice
  bool is_ending;  //!< The menu is about to open again
} Generator;

static Generator *s_generator;
static AppInstallId s_failed[MAX_FAILED];
static uint8_t s_next_failed;
//! The menu opens because this is over
static bool s_is_reopening;

static void prv_run(struct pbl_work *work);
static PBL_DELAYED_WORK_DEFINE(s_work, prv_run);

bool watchface_previews_is_generating(void) {
  return s_generator != nullptr;
}

/////////////////////
// Window

static void prv_draw_bar(const Generator *generator, GContext *ctx, int16_t left, int16_t top) {
  const GRect bar = GRect(left, top, BAR_W, BAR_H);
  graphics_context_set_fill_color(ctx, system_theme_get_bg_color());
  graphics_fill_round_rect(ctx, &bar, BAR_CORNER, GCornersAll);
  // A watchface that runs is half done, so the bar also moves with only one
  const int16_t halves = 2 * generator->num_done + (generator->is_started ? 1 : 0);
  if (halves > 0) {
    const int16_t width = PBL_MAX(BAR_W * halves / (2 * generator->count), BAR_H);
    graphics_context_set_fill_color(ctx, shell_prefs_get_theme_highlight_color());
    graphics_fill_round_rect(ctx, &GRect(left, top, width, BAR_H), BAR_CORNER, GCornersAll);
  }
}

static void prv_draw(Layer *layer, GContext *ctx) {
  const Generator *generator = window_get_user_data(layer_get_window(layer));
  watchface_carousel_draw_empty(ctx, generator);
  const GRect card = WATCHFACE_CAROUSEL_CARD;
  const int16_t top = card.origin.y + (card.size.h - TEXT_H) / 2;
  graphics_context_set_text_color(ctx, system_theme_get_fg_color());
  graphics_draw_text(ctx, pbl_i18n_get("Generating previews", generator),
                     fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
                     GRect(card.origin.x + 8, top, card.size.w - 16, 40), GTextOverflowModeWordWrap,
                     GTextAlignmentCenter, nullptr);
  graphics_draw_text(ctx, pbl_i18n_get("Please wait", generator),
                     fonts_get_system_font(FONT_KEY_GOTHIC_18),
                     GRect(card.origin.x, top + 38, card.size.w, 22),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);
  char progress[16];
  snprintf(progress, sizeof(progress), "%u / %u", generator->next, generator->count);
  graphics_draw_text(ctx, progress, fonts_get_system_font(FONT_KEY_GOTHIC_14),
                     GRect(card.origin.x, top + 60, card.size.w, 18),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);
  prv_draw_bar(generator, ctx, (layer->bounds.size.w - BAR_W) / 2,
               WATCHFACE_CAROUSEL_NAME_MIDDLE - BAR_H / 2);
}

static void prv_end(bool reopen);

static void prv_back([[maybe_unused]] ClickRecognizerRef recognizer,
                     [[maybe_unused]] void *context) {
  if (!s_generator->is_ending) {
    prv_end(true);
  }
}

static void prv_click_config([[maybe_unused]] void *context) {
  window_single_click_subscribe(BUTTON_ID_BACK, prv_back);
}

static void prv_unload(Window *window) {
  Generator *generator = window_get_user_data(window);
  // Also when something else closes all of the windows
  s_generator = nullptr;
  pbl_delayed_work_cancel(&s_work);
  layer_deinit(&generator->layer);
  pbl_i18n_free_all(generator);
  pbl_free(generator);
}

static void prv_push(Generator *generator) {
  Window *window = &generator->window;
  window_init(window, WINDOW_NAME("Generating Previews"));
  window_set_user_data(window, generator);
  window_set_window_handlers(window, &(WindowHandlers){.unload = prv_unload});
  window_set_overrides_back_button(window, true);
  window_set_click_config_provider_with_context(window, prv_click_config, generator);
  Layer *root = window_get_root_layer(window);
  layer_init(&generator->layer, &root->bounds);
  layer_set_update_proc(&generator->layer, prv_draw);
  layer_add_child(root, &generator->layer);
  // It takes the place of the menu, which looks the same
  modal_window_push(window, ModalPriorityGeneric, false /* animated */);
}

static void prv_close(void) {
  window_stack_remove(&s_generator->window, false /* animated */);
}

/////////////////////
// Watchfaces

static void prv_schedule(uint32_t delay_ms) {
  pbl_delayed_work_reschedule(&main_workq, &s_work, PBL_MSEC(delay_ms));
}

static bool prv_has_failed(AppInstallId id) {
  for (size_t i = 0; i < PBL_ARRAY_SIZE(s_failed); i++) {
    if (s_failed[i] == id) {
      return true;
    }
  }
  return false;
}

void watchface_previews_retry_failed(void) {
  for (size_t i = 0; i < PBL_ARRAY_SIZE(s_failed); i++) {
    s_failed[i] = INSTALL_ID_INVALID;
  }
}

static bool prv_can_start(AppInstallId id) {
  return !app_install_id_from_app_db(id) || app_cache_entry_exists(id) ||
         pbl_pp_session_get_system() != nullptr;
}

static bool prv_collect(AppInstallEntry *entry, void *data) {
  Generator *generator = data;
  if (app_install_entry_is_watchface(entry) && !app_install_entry_is_hidden(entry) &&
      app_install_entry_is_SDK_compatible(entry) && !prv_has_failed(entry->install_id) &&
      generator->count < MAX_WATCHFACES) {
    generator->ids[generator->count++] = entry->install_id;
  }
  return true;
}

//! Keep only the watchfaces that have no picture of the right size, and can have one now
static void prv_filter(Generator *generator) {
  const bool is_half = (shell_prefs_get_watchface_menu_style() == WatchfaceMenuStyleSmall);
  uint8_t count = 0;
  for (uint8_t i = 0; i < generator->count; i++) {
    const AppInstallId id = generator->ids[i];
    Uuid uuid;
    WatchfacePreviewInfo info;
    if (app_install_get_uuid_for_install_id(id, &uuid) &&
        !(watchface_preview_get_info(&uuid, &info) && info.is_half == is_half) &&
        prv_can_start(id)) {
      generator->ids[count++] = id;
    }
  }
  generator->count = count;
}

static void prv_start_current(void) {
  s_generator->is_started = false;
  prv_schedule(START_TIMEOUT_MS);
  // Not a launch by the user, which would make it the watchface of the mode
  app_manager_put_launch_app_event(&(AppLaunchEventConfig){
    .id = s_generator->current,
    .common.reason = APP_LAUNCH_SYSTEM,
  });
}

static void prv_start_next(void) {
  Generator *generator = s_generator;
  generator->is_started = false;
  layer_mark_dirty(&generator->layer);
  if (lock_service_is_locked() || low_power_is_active()) {
    prv_end(false);
    return;
  }
  if (generator->next == generator->count) {
    prv_end(true);
    return;
  }
  generator->current = generator->ids[generator->next++];
  generator->is_retried = false;
  prv_start_current();
}

void watchface_previews_generated(bool success) {
  if (!s_generator || s_generator->is_ending || s_generator->current == INSTALL_ID_INVALID) {
    return;
  }
  if (!success) {
    PBL_LOG_DBG("No preview of watchface %" PRId32, s_generator->current);
    s_failed[s_next_failed] = s_generator->current;
    s_next_failed = (s_next_failed + 1) % MAX_FAILED;
  }
  s_generator->num_done++;
  if (s_generator->next < s_generator->count) {
    prv_start_next();
    return;
  }
  s_generator->current = INSTALL_ID_INVALID;
  s_generator->is_started = false;
  layer_mark_dirty(&s_generator->layer);
  prv_schedule(FULL_BAR_MS);
}

void watchface_previews_start_refused(void) {
  watchface_previews_generated(false);
}

bool watchface_previews_can_take(void) {
  if (!s_generator) {
    return true;
  }
  if (s_generator->is_ending) {
    return false;
  }
  if (!modal_manager_is_window_visible(&s_generator->window) || compositor_is_frozen()) {
    // The time that this takes does not count
    prv_schedule(TAKE_TIMEOUT_MS);
    return false;
  }
  return true;
}

bool watchface_previews_can_take_next(void) {
  return s_generator && !s_generator->is_ending && s_generator->current != INSTALL_ID_INVALID;
}

/////////////////////
// Start and end

static void prv_end(bool reopen) {
  if (!reopen || app_manager_get_current_app_id() == APP_ID_WATCHFACES) {
    prv_close();
    return;
  }
  // The window stays until the menu is there
  s_generator->is_ending = true;
  s_is_reopening = true;
  prv_schedule(REOPEN_TIMEOUT_MS);
  app_manager_put_launch_app_event(&(AppLaunchEventConfig){
    .id = APP_ID_WATCHFACES,
    .common.reason = APP_LAUNCH_SYSTEM,
  });
}

static void prv_run([[maybe_unused]] struct pbl_work *work) {
  if (!s_generator) {
    return;
  }
  if (s_generator->is_ending) {
    s_is_reopening = false;
    prv_close();
  } else if (s_generator->current == INSTALL_ID_INVALID) {
    prv_start_next();
  } else if (s_generator->is_started && !watchface_previews_can_take()) {
    // A notification covers the window, or a screenshot is taken: this has more time now
    return;
  } else {
    watchface_previews_generated(false);
  }
}

bool watchface_previews_generate_app_started(AppInstallId id, bool crashed) {
  Generator *generator = s_generator;
  if (!generator) {
    return false;
  }
  if (generator->is_ending) {
    s_is_reopening = (id == APP_ID_WATCHFACES);
    prv_close();
    return false;
  }
  if (id == generator->current) {
    generator->is_started = true;
    layer_mark_dirty(&generator->layer);
    prv_schedule(TAKE_TIMEOUT_MS);
    return true;
  }
  if (id == INSTALL_ID_INVALID) {
    // Its binary comes from the phone
    return false;
  }
  if (crashed && !generator->is_started && !generator->is_retried) {
    generator->is_retried = true;
    prv_start_current();
  } else if (id == APP_ID_LAUNCHER_MENU || id == watchface_get_default_install_id()) {
    // It crashed, or did not start
    watchface_previews_generated(false);
  } else {
    // Something else opened, and stays
    prv_end(false);
  }
  return false;
}

static void prv_generate([[maybe_unused]] void *data) {
  const bool is_reopening = s_is_reopening;
  s_is_reopening = false;
  if (is_reopening || s_generator || launcher_popups_are_blocked() || lock_service_is_locked() ||
      low_power_is_active() || app_manager_get_current_app_id() != APP_ID_WATCHFACES) {
    return;
  }
  Generator *generator = pbl_zalloc(sizeof(*generator));
  if (!generator) {
    return;
  }
  app_install_enumerate_entries(prv_collect, generator);
  prv_filter(generator);
  if (generator->count == 0) {
    pbl_free(generator);
    return;
  }
  s_generator = generator;
  prv_push(generator);
  prv_schedule(FIRST_START_MS);
}

void watchface_previews_generate(void) {
  main_work_call(prv_generate, nullptr);
}
