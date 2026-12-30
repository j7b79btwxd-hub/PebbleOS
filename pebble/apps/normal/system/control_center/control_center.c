/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <stdio.h>
#include <string.h>

#include <pbl/kernel/reboot.h>
#include <pbl/util/size.h>
#include <pbl/util/trig.h>

#include <pebble/applib/app.h>
#include <pebble/applib/app_launch_reason.h>
#include <pebble/applib/app_malloc.h>
#include <pebble/applib/graphics/fonts.h>
#include <pebble/applib/graphics/graphics.h>
#include <pebble/applib/tick_timer_service.h>
#include <pebble/applib/touch_service.h>
#include <pebble/applib/ui/vibes.h>
#include <pebble/apps/system/auto_curve.h>
#include <pebble/apps/system/brightness_slider.h>
#include <pebble/apps/system/control_center.h>
#include <pebble/apps/system/lock_app.h>
#include <pebble/apps/system_app_ids.h>
#include <pebble/graphics/ui/input.h>
#include <pebble/graphics/ui/window_private.h>
#include <pebble/process_management/app_manager.h>
#include <pebble/process_management/pebble_process_md.h>
#include <pebble/process_management/process_manager.h>
#include <pebble/process_state/app_state/app_state.h>
#include <pebble/services/battery/battery_state.h>
#include <pebble/services/clock.h>
#include <pebble/services/device_mode.h>
#include <pebble/services/light.h>
#include <pebble/services/lock.h>
#include <pebble/services/notifications/alerts_preferences_private.h>
#include <pebble/services/touch/edge_swipe.h>
#include <pebble/shell/normal/watchface.h>
#include <pebble/shell/prefs.h>
#include <pebble/shell/system_theme.h>
#include <pebble/ui/app_window_stack.h>
#include <pebble/ui/kino/reel_custom.h>
#include <pebble/ui/popup_menu.h>
#include <pebble/ui/tap_area.h>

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

typedef enum {
  TileLock,
  TileReboot,
  TileModes,
  TileScreen,
  TileNoise,
  TileCount,
} Tile;

typedef struct {
  Window window;
  Layer layer;
  TapArea tap_area;
  Tile focus;
  bool confirm_reboot; //!< Reboot was pressed once
} ControlCenterData;

static const struct {
  DeviceMode mode;
  const char *name;
} s_modes[] = {
  {DeviceModeNormal, "Normal"},
  {DeviceModeQuiet, "Quiet"},
  {DeviceModeTheater, "Theater"},
  {DeviceModeSleep, "Sleep"},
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
  const bool right = (tile == TileReboot || tile == TileNoise);
  const bool bottom = (tile == TileScreen || tile == TileNoise);
  return GRect(size.w / 2 + (right ? GAP / 2 : -GAP / 2 - TILE_W),
               bottom ? modes_top + MODES_H + GAP : modes_top - GAP - TILE_H, TILE_W, TILE_H);
}

static GRect prv_mode_rect(const ControlCenterData *data, size_t index) {
  const GRect row = prv_tile_rect(data, TileModes);
  const int16_t width = row.size.w / PBL_ARRAY_SIZE(s_modes);
  return GRect(row.origin.x + (int16_t)index * width, row.origin.y, width, row.size.h);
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

static void prv_draw_reboot(GContext *ctx, GPoint c, GColor background) {
  // A power symbol
  graphics_draw_circle(ctx, GPoint(c.x, c.y + 1), 9);
  graphics_context_set_fill_color(ctx, background);
  prv_fill_box(ctx, c, -4, -12, 9, 10);
  graphics_draw_line(ctx, GPoint(c.x, c.y - 11), GPoint(c.x, c.y - 1));
}

static void prv_draw_screen(GContext *ctx, GPoint c) {
  // A sun
  graphics_fill_circle(ctx, c, 5);
  for (int i = 0; i < 8; i++) {
    const int32_t angle = TRIG_MAX_ANGLE * i / 8;
    const int32_t dx = sin_lookup(angle);
    const int32_t dy = -cos_lookup(angle);
    graphics_draw_line(ctx, GPoint(c.x + dx * 8 / TRIG_MAX_RATIO, c.y + dy * 8 / TRIG_MAX_RATIO),
                       GPoint(c.x + dx * 11 / TRIG_MAX_RATIO, c.y + dy * 11 / TRIG_MAX_RATIO));
  }
}

static void prv_draw_noise(GContext *ctx, GPoint c) {
  // A speaker and its waves
  prv_fill_box(ctx, c, -11, -4, 5, 9);
  for (int16_t i = 0; i < 6; i++) {
    prv_fill_box(ctx, c, -6 + i, -4 - i, 1, 9 + 2 * i);
  }
  graphics_draw_arc(ctx, GRect(c.x - 6, c.y - 6, 13, 13), GOvalScaleModeFitCircle,
                    TRIG_MAX_ANGLE / 8, 3 * TRIG_MAX_ANGLE / 8);
  graphics_draw_arc(ctx, GRect(c.x - 11, c.y - 11, 23, 23), GOvalScaleModeFitCircle,
                    TRIG_MAX_ANGLE / 8, 3 * TRIG_MAX_ANGLE / 8);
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
  graphics_draw_text(ctx, text, fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD),
                     GRect(tile.origin.x, tile.origin.y + tile.size.h - 23, tile.size.w, 18),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);
}

static GPoint prv_icon_center(GRect tile) {
  return GPoint(tile.origin.x + tile.size.w / 2, tile.origin.y + PBL_IF_ROUND_ELSE(22, 18));
}

static void prv_draw_tile(GContext *ctx, const ControlCenterData *data, Tile tile) {
  const GRect rect = prv_tile_rect(data, tile);
  const GColor background = GColorDarkGray;
  graphics_context_set_fill_color(ctx, background);
  graphics_fill_round_rect(ctx, &rect, CORNER, GCornersAll);

  const GPoint center = prv_icon_center(rect);
  GColor color = GColorWhite;
  char label[16] = "";
  switch (tile) {
    case TileLock:
      // Nothing to lock with before a passcode is set
      color = lock_service_is_pin_set() ? GColorWhite : GColorLightGray;
      prv_set_icon_color(ctx, color);
      prv_draw_lock(ctx, center, background);
      strcpy(label, lock_service_is_pin_set() ? "Lock" : "No code");
      break;
    case TileReboot:
      prv_set_icon_color(ctx, color);
      prv_draw_reboot(ctx, center, background);
      strcpy(label, data->confirm_reboot ? "Sure?" : "Restart");
      break;
    case TileScreen:
      prv_set_icon_color(ctx, color);
      prv_draw_screen(ctx, center);
      strcpy(label, "Screen");
      break;
    case TileNoise:
      prv_set_icon_color(ctx, color);
      prv_draw_noise(ctx, center);
      strcpy(label, "Noise");
      break;
    default:
      break;
  }
  prv_draw_label(ctx, label, rect, color);
}

static void prv_draw_modes(GContext *ctx, const ControlCenterData *data) {
  // White, or the accent color while the row has the focus and Select changes the mode
  const GColor highlight =
      (data->focus == TileModes) ? shell_prefs_get_theme_highlight_color() : GColorWhite;
  const DeviceMode current = device_mode_get();
  graphics_context_set_fill_color(ctx, GColorDarkGray);
  const GRect row = prv_tile_rect(data, TileModes);
  graphics_fill_round_rect(ctx, &row, CORNER, GCornersAll);

  for (size_t i = 0; i < PBL_ARRAY_SIZE(s_modes); i++) {
    const GRect rect = prv_mode_rect(data, i);
    const bool active = (s_modes[i].mode == current);
    const GColor background = active ? highlight : GColorDarkGray;
    const GColor color = active ? gcolor_legible_over(highlight) : GColorWhite;
    if (active) {
      graphics_context_set_fill_color(ctx, background);
      graphics_fill_round_rect(ctx, &rect, CORNER, GCornersAll);
    }
    const GPoint center = prv_icon_center(rect);
    prv_set_icon_color(ctx, color);
    switch (s_modes[i].mode) {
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
    prv_draw_label(ctx, s_modes[i].name, rect, color);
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
  const uint8_t percent = battery_get_charge_state().charge_percent;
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
  prv_set_icon_color(ctx, GColorWhite);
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

static const char *prv_mode_name(DeviceMode mode) {
  for (size_t i = 0; i < PBL_ARRAY_SIZE(s_modes); i++) {
    if (s_modes[i].mode == mode) {
      return s_modes[i].name;
    }
  }
  return "";
}

/////////////////////
// Quick settings: popups with the settings this watch has

typedef struct {
  const char *(*get_label)(void);
  const char *(*get_value)(void);
  void (*change)(void);
} QuickSetting;

typedef struct {
  const QuickSetting *settings;
  uint16_t count;
} QuickSettings;

static const char *prv_on_off(bool on) {
  return on ? "On" : "Off";
}

static const char *prv_brightness_label(void) {
  return "Brightness";
}

//! The mode whose settings the open popup changes
static DeviceMode s_edited_mode;

static uint8_t prv_get(ModeSetting setting) {
  return device_mode_get_setting(s_edited_mode, setting);
}

static void prv_set(ModeSetting setting, uint8_t value) {
  device_mode_set_setting(s_edited_mode, setting, value);
}

static bool prv_brightness_is_auto(void) {
  return backlight_is_enabled() && prv_get(ModeSettingBrightness) == ModeBrightnessAuto;
}

//! @return The intensity, in percent, or 0 for a dark display
static uint8_t prv_brightness_intensity(void) {
  const uint8_t value = backlight_is_enabled() ? prv_get(ModeSettingBrightness) : ModeBrightnessOff;
  switch (value) {
    case ModeBrightnessAuto:
      return backlight_get_intensity();
    case ModeBrightnessMax:
      return 100;
    case ModeBrightnessMin:
      return 1;
    case ModeBrightnessOff:
      return 0;
    default:
      return value - ModeBrightnessFixed;
  }
}

static const char *prv_brightness_value(void) {
  static char s_value[8];
  const uint8_t intensity = prv_brightness_intensity();
  if (prv_brightness_is_auto()) {
    return "Auto";
  }
  if (intensity == 0) {
    return "Off";
  }
  snprintf(s_value, sizeof(s_value), "%u%%", brightness_slider_get_percent(intensity));
  return s_value;
}

static void prv_brightness_save(uint8_t intensity, bool is_auto) {
  if (!backlight_is_enabled() && (is_auto || intensity > 0)) {
    // It was off for every mode, from the settings
    backlight_set_enabled(true);
  }
  prv_set(ModeSettingBrightness, is_auto          ? ModeBrightnessAuto
                                 : intensity == 0 ? ModeBrightnessOff
                                                  : ModeBrightnessFixed + intensity);
}

static void prv_brightness_change(void) {
  static const BrightnessSliderConfig s_config = {
    .save = prv_brightness_save,
    .has_auto = true,
    .has_off = true,
  };
  brightness_slider_push("Brightness", nullptr, prv_brightness_intensity(),
                         prv_brightness_is_auto(), &s_config);
}

#ifdef CONFIG_DYNAMIC_BACKLIGHT
static const char *prv_curve_label(void) {
  return "Auto curve";
}

static const char *prv_curve_value(void) {
  return prv_brightness_is_auto() ? auto_curve_get_name(device_mode_get_curve_choice(s_edited_mode))
                                  : "Not used";
}

static void prv_curve_change(void) {
  auto_curve_menu_push(s_edited_mode);
}
#endif

#ifdef CONFIG_SENSOR_ACCEL
//! The gesture is chosen in the settings
static const char *prv_wake_label(void) {
  return (backlight_get_wake_gesture() == BacklightWakeGestureRaise) ? "Raise to wake"
                                                                     : "Shake to wake";
}

static const char *prv_wake_value(void) {
  return prv_on_off(prv_get(ModeSettingWake));
}

static void prv_wake_change(void) {
  prv_set(ModeSettingWake, !prv_get(ModeSettingWake));
}
#endif

//! The same choices as "Manual timeout" in the settings
static const uint8_t s_light_times[] = {5, 10, 15, 30, 60};

static uint8_t prv_light_time(void) {
  return (uint8_t)(device_mode_get_light_time_ms(s_edited_mode) / 1000);
}

static const char *prv_light_time_label(void) {
  return "Light timeout";
}

static const char *prv_light_time_value(void) {
  static char s_value[8];
  snprintf(s_value, sizeof(s_value), "%u s", prv_light_time());
  return s_value;
}

static void prv_light_time_change(void) {
  // The next longer one, then the shortest again
  uint8_t next = s_light_times[0];
  for (size_t i = 0; i < PBL_ARRAY_SIZE(s_light_times); i++) {
    if (s_light_times[i] > prv_light_time()) {
      next = s_light_times[i];
      break;
    }
  }
  device_mode_set_light_time_ms(s_edited_mode, next * 1000U);
  // Starts over with the new time
  light_enable_interaction(true);
}

static const char *prv_dark_mode_label(void) {
  return "Dark mode";
}

static bool prv_is_dark(void) {
  const DarkMode dark_mode = device_mode_get_dark_mode(s_edited_mode);
  return (dark_mode == DarkModeScheduled) ? system_theme_is_dark_mode() : dark_mode == DarkModeOn;
}

static const char *prv_dark_mode_value(void) {
  return prv_on_off(prv_is_dark());
}

static void prv_dark_mode_change(void) {
  device_mode_set_dark_mode(s_edited_mode, prv_is_dark() ? DarkModeOff : DarkModeOn);
}

static const QuickSetting s_screen_settings[] = {
  {prv_brightness_label, prv_brightness_value, prv_brightness_change},
#ifdef CONFIG_DYNAMIC_BACKLIGHT
  {prv_curve_label, prv_curve_value, prv_curve_change},
#endif
#ifdef CONFIG_SENSOR_ACCEL
  {prv_wake_label, prv_wake_value, prv_wake_change},
#endif
  {prv_light_time_label, prv_light_time_value, prv_light_time_change},
  {prv_dark_mode_label, prv_dark_mode_value, prv_dark_mode_change},
};

static const struct {
  uint8_t percent;
  const char *name;
} s_vibe_levels[] = {{0, "Off"}, {40, "Low"}, {60, "Medium"}, {100, "High"}};

static size_t prv_vibe_level_index(void) {
  size_t i = 0;
  while (i + 1 < PBL_ARRAY_SIZE(s_vibe_levels) &&
         s_vibe_levels[i].percent < prv_get(ModeSettingVibration)) {
    i++;
  }
  return i;
}

static const char *prv_vibration_label(void) {
  return "Vibration";
}

static const char *prv_vibration_value(void) {
  return s_vibe_levels[prv_vibe_level_index()].name;
}

static void prv_vibration_change(void) {
  const size_t next = (prv_vibe_level_index() + 1) % PBL_ARRAY_SIZE(s_vibe_levels);
  prv_set(ModeSettingVibration, s_vibe_levels[next].percent);
  // Feel the new level
  vibes_short_pulse();
}

#ifdef CONFIG_SPEAKER
#define VOLUME_STEP 25

static const char *prv_speaker_label(void) {
  return "Speaker";
}

static const char *prv_speaker_value(void) {
  static char s_volume[8];
  if (alerts_preferences_get_speaker_muted()) {
    return prv_on_off(false);
  }
  snprintf(s_volume, sizeof(s_volume), "%u%%", alerts_preferences_get_speaker_volume());
  return s_volume;
}

static void prv_speaker_change(void) {
  // Off, 25%, 50%, 75%, 100%
  const uint8_t volume = alerts_preferences_get_speaker_volume();
  if (alerts_preferences_get_speaker_muted()) {
    alerts_preferences_set_speaker_volume(VOLUME_STEP);
    alerts_preferences_set_speaker_muted(false);
  } else if (volume >= 100) {
    alerts_preferences_set_speaker_muted(true);
  } else {
    alerts_preferences_set_speaker_volume((uint8_t)((volume / VOLUME_STEP + 1) * VOLUME_STEP));
  }
}
#endif

static const char *prv_alarms_label(void) {
  return "Alarms";
}

static const char *prv_calls_label(void) {
  return "Calls";
}

//! Without sound or vibration they still show
static const char *prv_on_silent(ModeSetting setting) {
  return prv_get(setting) ? "On" : "Silent";
}

static const char *prv_alarms_value(void) {
  return prv_on_silent(ModeSettingAlarms);
}

static const char *prv_calls_value(void) {
  return prv_on_silent(ModeSettingCalls);
}

static void prv_alarms_change(void) {
  prv_set(ModeSettingAlarms, !prv_get(ModeSettingAlarms));
}

static void prv_calls_change(void) {
  prv_set(ModeSettingCalls, !prv_get(ModeSettingCalls));
}

static const QuickSetting s_noise_settings[] = {
  {prv_vibration_label, prv_vibration_value, prv_vibration_change},
  {prv_alarms_label, prv_alarms_value, prv_alarms_change},
  {prv_calls_label, prv_calls_value, prv_calls_change},
#ifdef CONFIG_SPEAKER
  {prv_speaker_label, prv_speaker_value, prv_speaker_change},
#endif
};

static const QuickSettings s_screen = {s_screen_settings, PBL_ARRAY_SIZE(s_screen_settings)};
static const QuickSettings s_noise = {s_noise_settings, PBL_ARRAY_SIZE(s_noise_settings)};

static const char *prv_quick_label(uint16_t index, void *context) {
  const QuickSettings *quick = context;
  return quick->settings[index].get_label();
}

static const char *prv_quick_value(uint16_t index, void *context) {
  const QuickSettings *quick = context;
  return quick->settings[index].get_value();
}

static bool prv_quick_select(uint16_t index, void *context) {
  const QuickSettings *quick = context;
  quick->settings[index].change();
  return false;
}

//! These settings are for this mode only
static const char *prv_quick_note([[maybe_unused]] void *context) {
  static char s_note[POPUP_FRAME_NOTE_LEN];
  snprintf(s_note, sizeof(s_note), "(%s)", prv_mode_name(s_edited_mode));
  return s_note;
}

static const PopupMenuConfig s_quick_config = {
  .get_note = prv_quick_note,
  .get_label = prv_quick_label,
  .get_value = prv_quick_value,
  .select = prv_quick_select,
};

// The icons of the tiles, for the header of their popups

static GSize prv_icon_get_size([[maybe_unused]] KinoReel *reel) {
  return GSize(25, 25);
}

static void prv_icon_draw(KinoReel *reel, GContext *ctx, GPoint offset,
                          [[maybe_unused]] KinoReelProcessor *processor) {
  prv_set_icon_color(ctx, popup_frame_get_header_fg_color());
  const GPoint center = GPoint(offset.x + 12, offset.y + 12);
  if (kino_reel_custom_get_data(reel) == &s_screen) {
    prv_draw_screen(ctx, center);
  } else {
    prv_draw_noise(ctx, center);
  }
}

static void prv_open_quick_settings(const char *name, const QuickSettings *quick) {
  s_edited_mode = device_mode_get();
  static const KinoReelImpl s_icon_impl = {
    .reel_type = KinoReelTypeCustom,
    .get_size = prv_icon_get_size,
    .draw_processed = prv_icon_draw,
  };
  popup_menu_push(name, kino_reel_custom_create(&s_icon_impl, (void *)quick), quick->count,
                  &s_quick_config, (void *)quick);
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
  const bool confirmed_reboot = data->confirm_reboot;
  data->confirm_reboot = false;
  switch (tile) {
    case TileLock:
      if (lock_service_is_pin_set()) {
        lock_service_lock();
        prv_launch_watchface();
      }
      break;
    case TileReboot:
      if (confirmed_reboot) {
        pbl_reboot();
      }
      data->confirm_reboot = true;
      break;
    case TileScreen:
      prv_open_quick_settings("Screen", &s_screen);
      break;
    case TileNoise:
      prv_open_quick_settings("Noise", &s_noise);
      break;
    default:
      break;
  }
  layer_mark_dirty(&data->layer);
}

static void prv_move_focus(ControlCenterData *data, int step) {
  data->focus = (Tile)((data->focus + TileCount + step) % TileCount);
  data->confirm_reboot = false;
  layer_mark_dirty(&data->layer);
}

static void prv_click_up([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  prv_move_focus(context, -1);
}

static void prv_click_down([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  prv_move_focus(context, 1);
}

static void prv_click_select([[maybe_unused]] ClickRecognizerRef recognizer, void *context) {
  ControlCenterData *data = context;
  if (data->focus == TileModes) {
    device_mode_set((DeviceMode)((device_mode_get() + 1) % DeviceModeCount));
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

static void prv_click_back([[maybe_unused]] ClickRecognizerRef recognizer,
                           [[maybe_unused]] void *context) {
  prv_go_back();
}

static void prv_click_config([[maybe_unused]] void *context) {
  window_single_click_subscribe(BUTTON_ID_UP, prv_click_up);
  window_single_click_subscribe(BUTTON_ID_DOWN, prv_click_down);
  window_single_click_subscribe(BUTTON_ID_SELECT, prv_click_select);
  window_single_click_subscribe(BUTTON_ID_BACK, prv_click_back);
}

static void prv_tap(GPoint point, void *context) {
  ControlCenterData *data = context;
  for (size_t i = 0; i < PBL_ARRAY_SIZE(s_modes); i++) {
    const GRect rect = prv_mode_rect(data, i);
    if (grect_contains_point(&rect, &point)) {
      data->focus = TileModes;
      data->confirm_reboot = false;
      device_mode_set(s_modes[i].mode);
      // Sleep mode has its own brightness
      light_enable_interaction(true);
      graphics_input_haptic(GraphicsHaptic_TouchTick);
      layer_mark_dirty(&data->layer);
      return;
    }
  }
  for (Tile tile = TileLock; tile < TileCount; tile++) {
    const GRect rect = prv_tile_rect(data, tile);
    if (tile != TileModes && grect_contains_point(&rect, &point)) {
      data->focus = tile;
      graphics_input_haptic(GraphicsHaptic_TouchTick);
      prv_press_tile(data, tile);
      return;
    }
  }
}

static void prv_swipe(SwipeDirection direction, [[maybe_unused]] void *context) {
  if (direction == SwipeDirection_Right) {
    prv_go_back();
  } else if (direction == SwipeDirection_Left) {
    // It is on the left of the watchface and the launcher
    prv_close();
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
  light_enable_interaction(true);
  window_set_overrides_back_button(window, true);
  window_set_click_config_provider_with_context(window, prv_click_config, data);
  layer_init(&data->layer, &window_get_root_layer(window)->frame);
  layer_set_update_proc(&data->layer, prv_update_proc);
  layer_add_child(window_get_root_layer(window), &data->layer);
  data->tap_area = (TapArea){.tap = prv_tap, .swipe = prv_swipe, .context = data};
  tap_area_init(&data->tap_area, &data->layer);
  // Touch works here even with Touch Navigation turned off
  app_touch_navigation_enable(true);
  tick_timer_service_subscribe(MINUTE_UNIT, prv_minute_tick);
  app_window_stack_push(window, false);
}

static void prv_deinit(void) {
  light_set_lit_in_dark_modes(false);
  ControlCenterData *data = app_state_get_user_data();
  tick_timer_service_unsubscribe();
  tap_area_deinit(&data->tap_area);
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
  .name = "Control Center",
  .run_level = ProcessAppRunLevelNormal,
};

const PebbleProcessMd *control_center_app_get_info(void) {
  return &s_control_center_md.common;
}
