/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "../settings/system.h"

#include <stdio.h>

#include <pbl/i18n/i18n.h>
#include <pbl/kernel/reboot.h>
#include <pbl/util/size.h>
#include <pbl/util/trig.h>

#include <pebble/applib/app.h>
#include <pebble/applib/app_launch_reason.h>
#include <pebble/applib/app_malloc.h>
#include <pebble/applib/app_timer.h>
#include <pebble/applib/battery_state_service.h>
#include <pebble/applib/graphics/fonts.h>
#include <pebble/applib/graphics/graphics.h>
#include <pebble/applib/tick_timer_service.h>
#include <pebble/applib/touch_service.h>
#include <pebble/apps/system/control_center.h>
#include <pebble/apps/system/lock_app.h>
#include <pebble/apps/system/mode_settings.h>
#include <pebble/apps/system_app_ids.h>
#include <pebble/graphics/ui/input.h>
#include <pebble/graphics/ui/window_private.h>
#include <pebble/process_management/app_manager.h>
#include <pebble/process_management/pebble_process_md.h>
#include <pebble/process_management/process_manager.h>
#include <pebble/process_state/app_state/app_state.h>
#include <pebble/services/activity/activity.h>
#include <pebble/services/clock.h>
#include <pebble/services/device_mode.h>
#include <pebble/services/light.h>
#include <pebble/services/lock.h>
#include <pebble/services/touch/edge_swipe.h>
#include <pebble/shell/normal/watchface.h>
#include <pebble/shell/prefs.h>
#include <pebble/shell/system_theme.h>
#include <pebble/ui/app_window_stack.h>
#include <pebble/ui/kino/reel_custom.h>
#include <pebble/ui/popup_menu.h>
#include <pebble/ui/tap_area.h>
#include <pebble/ui/title_box.h>

// The time, two tiles, a row with every mode, two tiles, the battery: laid out for the 260 px round
// display and the 200x228 one.
#define TILE_W    PBL_IF_ROUND_ELSE(76, 93)
#define TILE_H    PBL_IF_ROUND_ELSE(60, 52)
#define TIME_TOP  PBL_IF_ROUND_ELSE(5, 0)
#define TIME_H    24
#define BATTERY_H 20
#define GAP       6
#define MODES_W   PBL_IF_ROUND_ELSE(240, 192)
#define MODES_H   PBL_IF_ROUND_ELSE(66, 54)
#define CORNER    14
#define FOCUS_W   3

#define LOW_POWER_COLOR PBL_IF_COLOR_ELSE(GColorYellow, GColorWhite)
#define PLUGGED_COLOR   PBL_IF_COLOR_ELSE(GColorGreen, GColorWhite)

typedef enum {
  TileLock,
  TilePower,
  TileModes,
  TileScreen,
  TileNoise,
  TileCount,
} Tile;

typedef struct {
  Window window;
  Layer layer;
  TapArea tap_area;
  TitleBox box;
  Tile focus;
  bool picked;         //!< a mode was picked here, not asked about yet
  DeviceMode old_mode; //!< the mode before that
  void (*leave)(void); //!< how to leave once the question is answered
} ControlCenterData;

static const DeviceMode s_modes[] = {
  DeviceModeNormal,
  DeviceModeQuiet,
  DeviceModeTheater,
  DeviceModeSleep,
};

static_assert(PBL_ARRAY_SIZE(s_modes) == DeviceModeCount, "every mode is in the row");

/////////////////////
// Layout

static GRect prv_tile_rect(const ControlCenterData *data, Tile tile) {
  const GSize size = data->layer.bounds.size;
  const int16_t modes_top = (size.h - MODES_H) / 2;
  if (tile == TileModes) {
    return GRect((size.w - MODES_W) / 2, modes_top, MODES_W, MODES_H);
  }
  const bool right = (tile == TilePower || tile == TileNoise);
  const bool bottom = (tile == TileScreen || tile == TileNoise);
  return GRect(size.w / 2 + (right ? GAP / 2 : -GAP / 2 - TILE_W),
               bottom ? modes_top + MODES_H + GAP : modes_top - GAP - TILE_H, TILE_W, TILE_H);
}

static GRect prv_mode_rect(const ControlCenterData *data, size_t index) {
  const GRect row = prv_tile_rect(data, TileModes);
  const int16_t width = row.size.w / PBL_ARRAY_SIZE(s_modes);
  return GRect(row.origin.x + (int16_t)index * width, row.origin.y, width, row.size.h);
}

//! @return Where a tap switches low power: around the battery, below the tiles
static GRect prv_battery_rect(const ControlCenterData *data) {
  const GRect left = prv_tile_rect(data, TileScreen);
  const GRect right = prv_tile_rect(data, TileNoise);
  const int16_t top = left.origin.y + left.size.h;
  return GRect(left.origin.x, top, right.origin.x + right.size.w - left.origin.x,
               data->layer.bounds.size.h - top);
}

/////////////////////
// Icons, about 24 px, drawn in one color around a center

static void prv_fill_box(GContext *ctx, GPoint c, int16_t x, int16_t y, int16_t w, int16_t h) {
  graphics_fill_rect(ctx, &GRect(c.x + x, c.y + y, w, h));
}

static void prv_set_icon_color(GContext *ctx, GColor color) {
  graphics_context_set_fill_color(ctx, color);
  graphics_context_set_stroke_color(ctx, color);
  graphics_context_set_stroke_width(ctx, 3);
}

static void prv_draw_lock(GContext *ctx, GPoint c, GColor hole) {
  graphics_draw_circle(ctx, GPoint(c.x, c.y - 4), 6);
  graphics_fill_round_rect(ctx, &GRect(c.x - 10, c.y - 3, 20, 14), 3, GCornersAll);
  graphics_context_set_fill_color(ctx, hole);
  prv_fill_box(ctx, c, -1, 1, 3, 6);
}

static void prv_draw_power(GContext *ctx, GPoint c, GColor background) {
  // A power symbol
  graphics_draw_circle(ctx, GPoint(c.x, c.y + 1), 9);
  graphics_context_set_fill_color(ctx, background);
  prv_fill_box(ctx, c, -4, -12, 9, 10);
  graphics_draw_line(ctx, GPoint(c.x, c.y - 11), GPoint(c.x, c.y - 1));
}

static void prv_draw_bell(GContext *ctx, GPoint c) {
  graphics_fill_round_rect(ctx, &GRect(c.x - 7, c.y - 10, 15, 16), 7, GCornersTop);
  prv_fill_box(ctx, c, -10, 5, 21, 3);
  prv_fill_box(ctx, c, -2, 9, 5, 3);
}

static void prv_draw_quiet(GContext *ctx, GPoint c, GColor background) {
  // A no-entry sign
  graphics_fill_circle(ctx, c, 11);
  graphics_context_set_fill_color(ctx, background);
  prv_fill_box(ctx, c, -7, -2, 15, 4);
}

static void prv_draw_theater(GContext *ctx, GPoint c, GColor background) {
  // A strip of film
  graphics_fill_round_rect(ctx, &GRect(c.x - 12, c.y - 10, 25, 20), 2, GCornersAll);
  graphics_context_set_fill_color(ctx, background);
  for (int16_t x = -10; x <= 8; x += 6) {
    prv_fill_box(ctx, c, x, -8, 3, 3);
    prv_fill_box(ctx, c, x, 5, 3, 3);
  }
  prv_fill_box(ctx, c, -8, -3, 17, 6);
}

static void prv_draw_sleep(GContext *ctx, GPoint c, GColor background) {
  // A moon: a disc with a bite taken out
  graphics_fill_circle(ctx, c, 11);
  graphics_context_set_fill_color(ctx, background);
  graphics_fill_circle(ctx, GPoint(c.x + 6, c.y - 4), 9);
}

/////////////////////
// Drawing

static void prv_draw_label(GContext *ctx, const char *text, GRect tile, GColor color) {
  graphics_context_set_text_color(ctx, color);
  graphics_draw_text(ctx, pbl_i18n_get(text, app_state_get_user_data()),
                     fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD),
                     GRect(tile.origin.x, tile.origin.y + tile.size.h - 23, tile.size.w, 18),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);
}

static GPoint prv_icon_center(GRect tile) {
  return GPoint(tile.origin.x + tile.size.w / 2, tile.origin.y + PBL_IF_ROUND_ELSE(22, 18));
}

static void prv_draw_tile(GContext *ctx, const ControlCenterData *data, Tile tile) {
  const GRect rect = prv_tile_rect(data, tile);
  const bool active = (tile == TilePower && device_mode_is_low_power());
  const GColor background = active ? LOW_POWER_COLOR : GColorDarkGray;
  graphics_context_set_fill_color(ctx, background);
  graphics_fill_round_rect(ctx, &rect, CORNER, GCornersAll);

  const GPoint center = prv_icon_center(rect);
  GColor color = active ? GColorBlack : GColorWhite;
  const char *label = "";
  switch (tile) {
    case TileLock:
      // Nothing to lock with before a passcode is set
      color = lock_service_is_pin_set() ? GColorWhite : GColorLightGray;
      prv_set_icon_color(ctx, color);
      prv_draw_lock(ctx, center, background);
      label = lock_service_is_pin_set() ? pbl_i18n_noop("Lock") : pbl_i18n_noop("No code");
      break;
    case TilePower:
      prv_set_icon_color(ctx, color);
      prv_draw_power(ctx, center, background);
      label = active ? pbl_i18n_noop("Low power") : pbl_i18n_noop("Power");
      break;
    case TileScreen:
      prv_set_icon_color(ctx, color);
      mode_settings_draw_screen_icon(ctx, center);
      label = pbl_i18n_noop("Screen");
      break;
    case TileNoise:
      prv_set_icon_color(ctx, color);
      mode_settings_draw_noise_icon(ctx, center);
      label = pbl_i18n_noop("Noise");
      break;
    default:
      break;
  }
  prv_draw_label(ctx, label, rect, color);
}

static void prv_draw_modes(GContext *ctx, const ControlCenterData *data) {
  // The accent color while the row has the focus and Select changes the mode
  const GColor highlight = (data->focus == TileModes)   ? shell_prefs_get_theme_highlight_color()
                           : device_mode_is_low_power() ? LOW_POWER_COLOR
                                                        : GColorWhite;
  const DeviceMode current = device_mode_get();
  graphics_context_set_fill_color(ctx, GColorDarkGray);
  const GRect row = prv_tile_rect(data, TileModes);
  graphics_fill_round_rect(ctx, &row, CORNER, GCornersAll);

  for (size_t i = 0; i < PBL_ARRAY_SIZE(s_modes); i++) {
    const GRect rect = prv_mode_rect(data, i);
    const bool active = (s_modes[i] == current);
    const GColor background = active ? highlight : GColorDarkGray;
    const GColor color = active ? gcolor_legible_over(highlight) : GColorWhite;
    if (active) {
      graphics_context_set_fill_color(ctx, background);
      graphics_fill_round_rect(ctx, &rect, CORNER, GCornersAll);
    }
    const GPoint center = prv_icon_center(rect);
    prv_set_icon_color(ctx, color);
    switch (s_modes[i]) {
      case DeviceModeQuiet:
        prv_draw_quiet(ctx, center, background);
        break;
      case DeviceModeTheater:
        prv_draw_theater(ctx, center, background);
        break;
      case DeviceModeSleep:
        prv_draw_sleep(ctx, center, background);
        break;
      default:
        prv_draw_bell(ctx, center);
        break;
    }
    // Longer translations may use the space between two names
    const GRect label = grect_inset(rect, GEdgeInsets(0, -2));
    prv_draw_label(ctx, mode_settings_get_mode_name(s_modes[i]), label, color);
  }
}

static void prv_draw_time(GContext *ctx, const GRect *bounds) {
  char time[10];
  clock_copy_time_string(time, sizeof(time));
  graphics_context_set_text_color(ctx, GColorWhite);
  graphics_draw_text(ctx, time, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
                     GRect(0, TIME_TOP, bounds->size.w, TIME_H), GTextOverflowModeTrailingEllipsis,
                     GTextAlignmentCenter, nullptr);
}

static void prv_draw_battery(GContext *ctx, const GRect *bounds) {
  const BatteryChargeState state = battery_state_service_peek();
  const uint8_t percent = state.charge_percent;
  char label[8];
  snprintf(label, sizeof(label), "%u%%", percent);
  const GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
  const GSize text = graphics_text_layout_get_max_used_size(
      ctx, label, font, GRect(0, 0, 60, TIME_H), GTextOverflowModeTrailingEllipsis,
      GTextAlignmentLeft, nullptr);
  // The battery and its level, centered together
  const int16_t icon_w = 22;
  const int16_t x = (bounds->size.w - icon_w - 5 - text.w) / 2;
  const int16_t y = bounds->size.h - BATTERY_H - PBL_IF_ROUND_ELSE(7, 1);
  const GColor color = state.is_plugged             ? PLUGGED_COLOR
                       : device_mode_is_low_power() ? LOW_POWER_COLOR
                                                    : GColorWhite;
  prv_set_icon_color(ctx, color);
  graphics_context_set_stroke_width(ctx, 1);
  graphics_draw_rect(ctx, &GRect(x, y + 4, icon_w - 2, 11));
  graphics_fill_rect(ctx, &GRect(x + icon_w - 2, y + 7, 2, 5));
  graphics_fill_rect(ctx, &GRect(x + 2, y + 6, (int16_t)((icon_w - 6) * percent / 100), 7));
  graphics_context_set_text_color(ctx, GColorWhite);
  graphics_draw_text(ctx, label, font, GRect(x + icon_w + 5, y - 3, text.w + 1, TIME_H),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, nullptr);
}

static void prv_update_proc(Layer *layer, GContext *ctx) {
  const ControlCenterData *data = app_state_get_user_data();
  graphics_context_set_fill_color(ctx, GColorBlack);
  graphics_fill_rect(ctx, &layer->bounds);

  prv_draw_time(ctx, &layer->bounds);
  prv_draw_battery(ctx, &layer->bounds);
  for (Tile tile = 0; tile < TileCount; tile++) {
    if (tile != TileModes) {
      prv_draw_tile(ctx, data, tile);
    }
  }
  prv_draw_modes(ctx, data);

  const GRect focus = prv_tile_rect(data, data->focus);
  graphics_context_set_stroke_color(ctx, shell_prefs_get_theme_highlight_color());
  graphics_context_set_stroke_width(ctx, FOCUS_W);
  graphics_draw_round_rect(ctx, &focus, CORNER);
}

/////////////////////
// Low power

static void prv_toggle_low_power(void) {
  ControlCenterData *data = app_state_get_user_data();
  const bool on = !device_mode_is_low_power();
  device_mode_set_low_power(on);
  // Only modes picked from now on are asked about
  data->picked = false;
  layer_mark_dirty(&data->layer);
  if (!on) {
    title_box_show(&data->box, pbl_i18n_noop("Low power mode disabled"), nullptr);
    return;
  }
#ifdef CONFIG_TOUCH
  if (device_mode_get_setting(device_mode_get(), ModeSettingTouch)) {
    title_box_show(&data->box, pbl_i18n_noop("Low power mode enabled"),
                   pbl_i18n_noop("Touch will be off outside of control center."));
    return;
  }
#endif
  title_box_show(&data->box, pbl_i18n_noop("Low power mode enabled"), nullptr);
}

static const char *prv_question_label(uint16_t index, [[maybe_unused]] void *context) {
  return (index == 0) ? pbl_i18n_noop("Keep it on") : pbl_i18n_noop("Turn it off");
}

static void prv_leave_later([[maybe_unused]] void *context) {
  ControlCenterData *data = app_state_get_user_data();
  data->leave();
}

static bool prv_question_can_close(void *context) {
  const ControlCenterData *data = context;
  if (data->leave) {
    // Once the popup is done with the click
    app_timer_register(1, prv_leave_later, nullptr);
  }
  return true;
}

static bool prv_question_select(uint16_t index, void *context) {
  if (index != 0) {
    device_mode_set_low_power(false);
  }
  return prv_question_can_close(context);
}

//! Pick a mode here, unlike one that a schedule turns on
static void prv_pick_mode(ControlCenterData *data, DeviceMode mode) {
  if (!data->picked) {
    data->picked = true;
    data->old_mode = device_mode_get();
  }
  device_mode_set(mode);
}

//! The picked mode is final, not one on the way to another
//! @return True if another mode was picked
static bool prv_end_pick(ControlCenterData *data) {
  const bool changed = data->picked && device_mode_get() != data->old_mode;
  data->picked = false;
  if (changed && data->old_mode == DeviceModeSleep) {
    activity_end_sleep();
  }
  return changed;
}

//! Ask if low power goes on, if another mode was picked
//! @param leave Called after the answer, or NULL to stay
//! @return False if there is nothing to ask
static bool prv_ask_low_power(ControlCenterData *data, void (*leave)(void)) {
  const bool changed = prv_end_pick(data);
  if (!device_mode_is_low_power() || !changed) {
    return false;
  }
  static const PopupMenuConfig s_config = {
    .get_label = prv_question_label,
    .select = prv_question_select,
    .can_close = prv_question_can_close,
  };
  data->leave = leave;
  popup_menu_push(pbl_i18n_noop("Turn off low power?"), nullptr, 2, &s_config, data);
  return true;
}

/////////////////////
// The Power popup

typedef enum {
  PowerItemLowPower,
  PowerItemRestart,
  PowerItemShutDown,
  PowerItemCount,
} PowerItem;

static const char *prv_power_label(uint16_t index, [[maybe_unused]] void *context) {
  switch (index) {
    case PowerItemLowPower:
      return pbl_i18n_noop("Low power");
    case PowerItemRestart:
      return pbl_i18n_noop("Restart");
    default:
      return pbl_i18n_noop("Shut down");
  }
}

static const char *prv_power_value(uint16_t index, [[maybe_unused]] void *context) {
  if (index != PowerItemLowPower) {
    return "";
  }
  return device_mode_is_low_power() ? pbl_i18n_noop("On") : pbl_i18n_noop("Off");
}

static const char *prv_power_header(uint16_t index, [[maybe_unused]] void *context) {
  return (index == PowerItemRestart) ? "" : nullptr;
}

static bool prv_power_select(uint16_t index, [[maybe_unused]] void *context) {
  if (index == PowerItemLowPower) {
    prv_toggle_low_power();
    return true;
  }
  if (index == PowerItemRestart) {
    pbl_reboot();
  }
  settings_system_ask_shut_down();
  return true;
}

static GSize prv_power_icon_get_size([[maybe_unused]] KinoReel *reel) {
  return GSize(25, 25);
}

static void prv_power_icon_draw([[maybe_unused]] KinoReel *reel, GContext *ctx, GPoint offset,
                                [[maybe_unused]] KinoReelProcessor *processor) {
  prv_set_icon_color(ctx, popup_frame_get_header_fg_color());
  const GPoint c = GPoint(offset.x + 12, offset.y + 12);
  // Open at the top, where the header has no color of its own to erase with
  graphics_draw_arc(ctx, GRect(c.x - 10, c.y - 9, 21, 21), GOvalScaleModeFitCircle,
                    TRIG_MAX_ANGLE / 9, 8 * TRIG_MAX_ANGLE / 9);
  graphics_draw_line(ctx, GPoint(c.x, c.y - 11), GPoint(c.x, c.y - 1));
}

static void prv_open_power(void) {
  static const PopupMenuConfig s_config = {
    .get_label = prv_power_label,
    .get_value = prv_power_value,
    .get_header = prv_power_header,
    .select = prv_power_select,
  };
  static const KinoReelImpl s_icon_impl = {
    .reel_type = KinoReelTypeCustom,
    .get_size = prv_power_icon_get_size,
    .draw_processed = prv_power_icon_draw,
  };
  popup_menu_push(pbl_i18n_noop("Power"), kino_reel_custom_create(&s_icon_impl, nullptr),
                  PowerItemCount, &s_config, nullptr);
}

/////////////////////
// Actions

static void prv_launch_watchface(void) {
  app_manager_put_launch_app_event(&(AppLaunchEventConfig){
    .id = watchface_get_default_install_id(),
    .common.reason = APP_LAUNCH_SYSTEM,
  });
}

static void prv_press_tile(ControlCenterData *data, Tile tile) {
  switch (tile) {
    case TileLock:
      if (lock_service_is_pin_set()) {
        lock_service_lock();
        prv_launch_watchface();
      }
      break;
    case TilePower:
      prv_open_power();
      break;
    case TileScreen:
      mode_settings_push_screen(device_mode_get(), true /* has_advanced */);
      break;
    case TileNoise:
      mode_settings_push_noise(device_mode_get(), true /* has_advanced */);
      break;
    default:
      break;
  }
  layer_mark_dirty(&data->layer);
}

static void prv_move_focus(ControlCenterData *data, int step) {
  data->focus = (Tile)((data->focus + TileCount + step) % TileCount);
  layer_mark_dirty(&data->layer);
  prv_ask_low_power(data, nullptr);
}

static void prv_click_up([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  prv_move_focus(context, -1);
}

static void prv_click_down([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  prv_move_focus(context, 1);
}

static void prv_click_select([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  ControlCenterData *data = context;
  if (title_box_dismiss(&data->box)) {
    return;
  }
  if (data->focus == TileModes) {
    prv_pick_mode(data, (DeviceMode)((device_mode_get() + 1) % DeviceModeCount));
    // Sleep mode has its own brightness
    light_enable_interaction(true);
    layer_mark_dirty(&data->layer);
    return;
  }
  prv_press_tile(data, data->focus);
}

static void prv_minute_tick([[maybe_unused]] struct pbl_tm *tick_time,
                            [[maybe_unused]] TimeUnits units_changed) {
  ControlCenterData *data = app_state_get_user_data();
  layer_mark_dirty(&data->layer);
}

static void prv_battery_changed([[maybe_unused]] BatteryChargeState charge) {
  ControlCenterData *data = app_state_get_user_data();
  layer_mark_dirty(&data->layer);
}

static bool prv_back_closes(void) {
  return app_launch_reason() == APP_LAUNCH_USER &&
         process_manager_get_current_process_args() == EDGE_SWIPE_LAUNCH_ARGS;
}

static void prv_close(void) {
  app_window_stack_pop_all(false /* animated */);
}

static void prv_go_back(void) {
  if (prv_back_closes()) {
    prv_close();
    return;
  }
  // Back alternates between the launcher and the control center
  app_manager_put_launch_app_event(&(AppLaunchEventConfig){.id = APP_ID_LAUNCHER_MENU});
}

//! Leave, after the question about low power if there is one
static void prv_leave(ControlCenterData *data, void (*leave)(void)) {
  if (!prv_ask_low_power(data, leave)) {
    leave();
  }
}

static void prv_click_back([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  ControlCenterData *data = context;
  if (!title_box_dismiss(&data->box)) {
    prv_leave(data, prv_go_back);
  }
}

static void prv_click_config([[maybe_unused]] void *context) {
  window_single_click_subscribe(BUTTON_ID_UP, prv_click_up);
  window_single_click_subscribe(BUTTON_ID_DOWN, prv_click_down);
  window_single_click_subscribe(BUTTON_ID_SELECT, prv_click_select);
  window_single_click_subscribe(BUTTON_ID_BACK, prv_click_back);
}

static void prv_tap(GPoint point, void *context) {
  ControlCenterData *data = context;
  if (title_box_dismiss_at(&data->box, point)) {
    return;
  }
  for (size_t i = 0; i < PBL_ARRAY_SIZE(s_modes); i++) {
    const GRect rect = prv_mode_rect(data, i);
    if (grect_contains_point(&rect, &point)) {
      data->focus = TileModes;
      prv_pick_mode(data, s_modes[i]);
      // Sleep mode has its own brightness
      light_enable_interaction(true);
      graphics_input_haptic(GraphicsHaptic_TouchTick);
      layer_mark_dirty(&data->layer);
      prv_ask_low_power(data, nullptr);
      return;
    }
  }
  const GRect battery = prv_battery_rect(data);
  if (grect_contains_point(&battery, &point)) {
    prv_toggle_low_power();
    graphics_input_haptic(GraphicsHaptic_TouchTick);
    return;
  }
  for (Tile tile = TileLock; tile < TileCount; tile++) {
    const GRect rect = prv_tile_rect(data, tile);
    if (tile != TileModes && grect_contains_point(&rect, &point)) {
      data->focus = tile;
      layer_mark_dirty(&data->layer);
      graphics_input_haptic(GraphicsHaptic_TouchTick);
      if (!prv_ask_low_power(data, nullptr)) {
        prv_press_tile(data, tile);
      }
      return;
    }
  }
}

static void prv_swipe(SwipeDirection direction, void *context) {
  if (direction == SwipeDirection_Right) {
    prv_leave(context, prv_go_back);
  } else if (direction == SwipeDirection_Left) {
    // It is on the left of the watchface and the launcher
    prv_leave(context, prv_close);
  }
}

// Not over the popups
static void prv_window_appear([[maybe_unused]] Window *window) {
  edge_swipe_set_app_edges(EdgeSwipeEdge_Right);
}

static void prv_window_disappear([[maybe_unused]] Window *window) {
  edge_swipe_set_app_edges(EdgeSwipeEdge_None);
}

/////////////////////
// App boilerplate

static void prv_init(void) {
  ControlCenterData *data = app_zalloc_check(sizeof(*data));
  app_state_set_user_data(data);
  data->focus = TileLock;

  Window *window = &data->window;
  window_init(window, WINDOW_NAME("Control Center"));
  window_set_window_handlers(window, &(WindowHandlers){
                                       .appear = prv_window_appear,
                                       .disappear = prv_window_disappear,
                                     });
  // Opening the control center lights the screen, so the mode can be seen and changed in any mode
  // The way out of a mode that keeps the display dark
  light_set_lit_in_dark_modes(true);
  // A tap on the battery turns low power off again
  device_mode_set_touch_in_low_power(true);
  light_enable_interaction(true);
  window_set_overrides_back_button(window, true);
  window_set_click_config_provider_with_context(window, prv_click_config, data);
  layer_init(&data->layer, &window_get_root_layer(window)->frame);
  layer_set_update_proc(&data->layer, prv_update_proc);
  layer_add_child(window_get_root_layer(window), &data->layer);
  title_box_init(&data->box, window_get_root_layer(window));
  data->tap_area = (TapArea){.tap = prv_tap, .swipe = prv_swipe, .context = data};
  tap_area_init(&data->tap_area, &data->layer);
  // Touch works here even with Touch Navigation turned off
  app_touch_navigation_enable(true);
  tick_timer_service_subscribe(MINUTE_UNIT, prv_minute_tick);
  battery_state_service_subscribe(prv_battery_changed);
  app_window_stack_push(window, false);
}

static void prv_deinit(void) {
  light_set_lit_in_dark_modes(false);
  device_mode_set_touch_in_low_power(false);
  ControlCenterData *data = app_state_get_user_data();
  prv_end_pick(data);
  battery_state_service_unsubscribe();
  tick_timer_service_unsubscribe();
  tap_area_deinit(&data->tap_area);
  title_box_deinit(&data->box);
  pbl_i18n_free_all(data);
  app_free(data);
}

static void prv_main(void) {
  prv_init();
  app_event_loop();
  prv_deinit();
}

static const PebbleProcessMdSystem s_control_center_md = {
  .common =
      {
        .main_func = prv_main,
        // Listed with the actions of the Quick Launch settings
        .visibility = ProcessVisibilityQuickLaunch,
        // UUID: 5a9c3e71-2d8b-4f04-9c6a-0e7b1d2f8a35
        .uuid =
            {0x5a, 0x9c, 0x3e, 0x71, 0x2d, 0x8b, 0x4f, 0x04, 0x9c, 0x6a, 0x0e, 0x7b, 0x1d, 0x2f,
             0x8a, 0x35},
      },
  .name = pbl_i18n_noop("Control Center"),
  .run_level = ProcessAppRunLevelNormal,
};

const PebbleProcessMd *control_center_app_get_info(void) {
  return &s_control_center_md.common;
}
