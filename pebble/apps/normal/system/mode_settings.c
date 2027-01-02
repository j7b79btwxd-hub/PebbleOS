/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "settings/speaker_volume_window.h"

#include <stdio.h>

#include <pbl/i18n/i18n.h>
#include <pbl/util/size.h>
#include <pbl/util/trig.h>

#include <pebble/applib/graphics/graphics.h>
#include <pebble/applib/ui/vibes.h>
#include <pebble/apps/system/auto_curve.h>
#include <pebble/apps/system/brightness_slider.h>
#include <pebble/apps/system/dark_mode_hours.h>
#include <pebble/apps/system/mode_settings.h>
#include <pebble/apps/system/settings/menu.h>
#include <pebble/apps/system_app_ids.h>
#include <pebble/process_management/app_manager.h>
#include <pebble/services/light.h>
#include <pebble/shell/prefs.h>
#include <pebble/ui/kino/reel_custom.h>
#include <pebble/ui/popup_menu.h>

typedef struct {
  //! The items after a line, or a title with a line on each side, are a group
  const char *group;
  const char *label;
  //! Used instead of the label, if set
  const char *(*get_label)(void);
  //! Without these, the setting is On or Off
  const char *(*get_value)(void);
  void (*change)(void);
  //! Optional, for an item that depends on another one
  bool (*is_shown)(void);
  ModeSetting setting;
  //! Optional, for a value that low power mode may limit
  bool (*is_limited)(void);
} Item;

typedef struct {
  const char *name;
  const Item *items;
  uint16_t count;
  void (*draw_icon)(GContext *ctx, GPoint center);
} Page;

static const char s_line[] = "";
static const char s_light_stays_on[] = pbl_i18n_noop("Light stays on");
static const char s_light_for[] = pbl_i18n_noop("Turn light on for");
static const char s_vibrate_for[] = pbl_i18n_noop("Vibrate for");
#ifdef CONFIG_SPEAKER
static const char s_sound_for[] = pbl_i18n_noop("Sound for");
#endif

static const char *prv_on_off(bool on) {
  return on ? pbl_i18n_noop("On") : pbl_i18n_noop("Off");
}

//! The mode whose settings the open popup changes
static DeviceMode s_edited_mode;

//! Low power mode was on for that mode when the popup opened
static bool s_low_power;

//! It overrides an item of the popup, which starts with a notice about it
static bool s_has_notice;

static bool prv_notice_is_shown(void) {
  return s_has_notice;
}

#define NOTICE_ITEM {.label = "", .get_value = prv_no_value, .is_shown = prv_notice_is_shown}

//! The popup is not in Settings, so it has an item that goes there
static bool s_has_advanced;

static bool prv_advanced_is_shown(void) {
  return s_has_advanced;
}

static const char *prv_no_value(void) {
  return "";
}

static void prv_advanced_open(void) {
  app_manager_put_launch_app_event(&(AppLaunchEventConfig){
    .id = APP_ID_SETTINGS,
    .common.args = SETTINGS_LAUNCH_ARGS_MODE(s_edited_mode),
    .common.reason = APP_LAUNCH_SYSTEM,
  });
}

#define ADVANCED_ITEM                                                                         \
  {s_line, pbl_i18n_noop("Advanced"), .get_value = prv_no_value, .change = prv_advanced_open, \
   .is_shown = prv_advanced_is_shown}

static uint8_t prv_get(ModeSetting setting) {
  return device_mode_get_setting(s_edited_mode, setting);
}

static void prv_set(ModeSetting setting, uint8_t value) {
  device_mode_set_setting(s_edited_mode, setting, value);
}

static bool prv_is_current(void) {
  return s_edited_mode == device_mode_get();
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
      return light_get_readable_intensity();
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
    return pbl_i18n_noop("Auto");
  }
  if (intensity == 0) {
    return pbl_i18n_noop("Off");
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
  brightness_slider_push(pbl_i18n_noop("Brightness"), nullptr, prv_brightness_intensity(),
                         prv_brightness_is_auto(), &s_config);
}

#ifdef CONFIG_DYNAMIC_BACKLIGHT
static const char *prv_curve_value(void) {
  return prv_brightness_is_auto() ? auto_curve_get_name(device_mode_get_curve_choice(s_edited_mode))
                                  : pbl_i18n_noop("Not used");
}

static void prv_curve_change(void) {
  auto_curve_menu_push(s_edited_mode);
}
#endif

#ifdef CONFIG_SENSOR_ACCEL
//! The gesture is chosen in the settings
static const char *prv_wake_label(void) {
  return (backlight_get_wake_gesture() == BacklightWakeGestureRaise) ? pbl_i18n_noop("Wrist raise")
                                                                     : pbl_i18n_noop("Shake");
}
#endif

static const uint8_t s_light_times[] = {5, 10, 15, 30, 60};

//! @return The next longer one, then the shortest again
static uint8_t prv_next_time(const uint8_t *times, size_t count, uint8_t current) {
  for (size_t i = 0; i < count; i++) {
    if (times[i] > current) {
      return times[i];
    }
  }
  return times[0];
}

static uint8_t prv_light_time(void) {
  return (uint8_t)(device_mode_get_light_time_ms(s_edited_mode) / 1000);
}

static const char *prv_light_time_value(void) {
  static char s_value[8];
  uint32_t time_ms = device_mode_get_light_time_ms(s_edited_mode);
  if (s_low_power) {
    time_ms = device_mode_limit_light_time_ms(time_ms);
  }
  snprintf(s_value, sizeof(s_value), "%u s", (uint8_t)(time_ms / 1000));
  return s_value;
}

static bool prv_light_time_is_limited(void) {
  // No choice is left at the limit either
  return device_mode_limit_light_time_ms(UINT32_MAX) <=
         device_mode_get_light_time_ms(s_edited_mode);
}

static void prv_light_time_change(void) {
  const uint8_t next =
      prv_next_time(s_light_times, PBL_ARRAY_SIZE(s_light_times), prv_light_time());
  device_mode_set_light_time_ms(s_edited_mode, next * 1000U);
  if (prv_is_current()) {
    // Starts over with the new time
    light_enable_interaction(true);
  }
}

#ifdef CONFIG_SENSOR_ACCEL
static const uint8_t s_raise_times[] = {15, 30, 45, 60, 120};

static uint8_t prv_raise_time(void) {
  return (uint8_t)(device_mode_get_raise_time_ms(s_edited_mode) / 1000);
}

static const char *prv_raise_time_value(void) {
  static char s_value[8];
  if (backlight_get_wake_gesture() != BacklightWakeGestureRaise || !prv_get(ModeSettingWake)) {
    return pbl_i18n_noop("Not used");
  }
  snprintf(s_value, sizeof(s_value), "%u s", prv_raise_time());
  return s_value;
}

static bool prv_raise_time_is_limited(void) {
  return device_mode_is_off_in_low_power(ModeSettingWake);
}

static void prv_raise_time_change(void) {
  const uint8_t next =
      prv_next_time(s_raise_times, PBL_ARRAY_SIZE(s_raise_times), prv_raise_time());
  device_mode_set_raise_time_ms(s_edited_mode, next * 1000U);
}
#endif

static const char *prv_dark_mode_value(void) {
  static const char *const s_names[] = {
    [DarkModeOff] = pbl_i18n_noop("Off"),
    [DarkModeOn] = pbl_i18n_noop("On"),
    [DarkModeScheduled] = pbl_i18n_noop("Schedule"),
  };
  return s_names[device_mode_get_dark_mode(s_edited_mode)];
}

static void prv_dark_mode_change(void) {
  const DarkMode dark_mode = device_mode_get_dark_mode(s_edited_mode);
  device_mode_set_dark_mode(s_edited_mode,
                            (dark_mode == DarkModeScheduled) ? DarkModeOff : dark_mode + 1);
}

static bool prv_dark_hours_are_shown(void) {
  return device_mode_get_dark_mode(s_edited_mode) == DarkModeScheduled;
}

static const char *prv_dark_hours_value(void) {
  static char s_hours[32];
  dark_mode_hours_format(s_edited_mode, s_hours, sizeof(s_hours));
  return s_hours;
}

static void prv_dark_hours_change(void) {
  dark_mode_hours_push(s_edited_mode);
}

static const Item s_screen_items[] = {
  NOTICE_ITEM,
  {.label = pbl_i18n_noop("Brightness"),
   .get_value = prv_brightness_value,
   .change = prv_brightness_change},
#ifdef CONFIG_DYNAMIC_BACKLIGHT
  {.label = pbl_i18n_noop("Auto curve"), .get_value = prv_curve_value, .change = prv_curve_change},
#endif
  {s_light_stays_on, pbl_i18n_noop("After a press"), .get_value = prv_light_time_value,
   .change = prv_light_time_change, .is_limited = prv_light_time_is_limited},
#ifdef CONFIG_SENSOR_ACCEL
  {s_light_stays_on, pbl_i18n_noop("Wrist up"), .get_value = prv_raise_time_value,
   .change = prv_raise_time_change, .is_limited = prv_raise_time_is_limited},
#endif
  {s_line, pbl_i18n_noop("Dark mode"), .get_value = prv_dark_mode_value,
   .change = prv_dark_mode_change},
  {s_line, pbl_i18n_noop("Hours"), .get_value = prv_dark_hours_value,
   .change = prv_dark_hours_change, .is_shown = prv_dark_hours_are_shown},
#ifdef CONFIG_TOUCH
  {s_line, pbl_i18n_noop("Touch"), .setting = ModeSettingTouch},
#endif
  {s_line, pbl_i18n_noop("Notifications"), .setting = ModeSettingShowNotifications},
#ifdef CONFIG_SENSOR_ACCEL
  {s_light_for, .get_label = prv_wake_label, .setting = ModeSettingWake},
#endif
#ifdef CONFIG_TOUCH
  {s_light_for, pbl_i18n_noop("Touch"), .setting = ModeSettingTouchLight},
#endif
  {s_light_for, pbl_i18n_noop("Alarms"), .setting = ModeSettingAlarmLight},
  {s_light_for, pbl_i18n_noop("Calls"), .setting = ModeSettingCallLight},
  {s_light_for, pbl_i18n_noop("Notifications"), .setting = ModeSettingNotificationLight},
  {s_light_for, pbl_i18n_noop("Battery"), .setting = ModeSettingBatteryLight},
  {s_light_for, pbl_i18n_noop("Apps"), .setting = ModeSettingAppLight},
  ADVANCED_ITEM,
};

static const struct {
  uint8_t percent;
  const char *name;
} s_vibe_levels[] = {
  {0, pbl_i18n_noop("Off")},
  {40, pbl_i18n_noop("Low")},
  {60, pbl_i18n_noop("Medium")},
  {100, pbl_i18n_noop("High")}
};

static bool prv_vibration_is_limited(void) {
  const uint8_t level = prv_get(ModeSettingVibration);
  return s_low_power && device_mode_limit_vibration(level) < level;
}

static size_t prv_vibe_level_index(void) {
  uint8_t level = prv_get(ModeSettingVibration);
  if (s_low_power) {
    level = device_mode_limit_vibration(level);
  }
  size_t i = 0;
  while (i + 1 < PBL_ARRAY_SIZE(s_vibe_levels) && s_vibe_levels[i].percent < level) {
    i++;
  }
  return i;
}

static const char *prv_vibration_value(void) {
  return s_vibe_levels[prv_vibe_level_index()].name;
}

static void prv_vibration_change(void) {
  const size_t next = (prv_vibe_level_index() + 1) % PBL_ARRAY_SIZE(s_vibe_levels);
  prv_set(ModeSettingVibration, s_vibe_levels[next].percent);
  if (prv_vibration_is_limited()) {
    // Past the strongest one in low power
    prv_set(ModeSettingVibration, s_vibe_levels[0].percent);
  }
  if (prv_is_current()) {
    // Feel the new level
    vibes_short_pulse();
  }
}

#ifdef CONFIG_SPEAKER
static const char *prv_volume_value(void) {
  static char s_volume[8];
  const uint8_t volume = prv_get(ModeSettingVolume);
  if (volume == 0) {
    return pbl_i18n_noop("Off");
  }
  snprintf(s_volume, sizeof(s_volume), "%u%%", volume);
  return s_volume;
}

static void prv_volume_change(void) {
  speaker_volume_window_push(s_edited_mode);
}
#endif

static const Item s_noise_items[] = {
  NOTICE_ITEM,
  {.label = pbl_i18n_noop("Vibration"),
   .get_value = prv_vibration_value,
   .change = prv_vibration_change,
   .is_limited = prv_vibration_is_limited},
#ifdef CONFIG_SPEAKER
  {.label = pbl_i18n_noop("Volume"), .get_value = prv_volume_value, .change = prv_volume_change},
#endif
  {s_vibrate_for, pbl_i18n_noop("Alarms"), .setting = ModeSettingAlarms},
  {s_vibrate_for, pbl_i18n_noop("Calls"), .setting = ModeSettingCalls},
  {s_vibrate_for, pbl_i18n_noop("Notifications"), .setting = ModeSettingNotifications},
  {s_vibrate_for, pbl_i18n_noop("Battery"), .setting = ModeSettingBatteryVibration},
  {s_vibrate_for, pbl_i18n_noop("Apps"), .setting = ModeSettingAppVibration},
#ifdef CONFIG_SPEAKER
  {s_sound_for, pbl_i18n_noop("Alarms"), .setting = ModeSettingAlarmSound},
  {s_sound_for, pbl_i18n_noop("Calls"), .setting = ModeSettingCallSound},
  {s_sound_for, pbl_i18n_noop("Notifications"), .setting = ModeSettingNotificationSound},
  {s_sound_for, pbl_i18n_noop("Battery"), .setting = ModeSettingBatterySound},
  {s_sound_for, pbl_i18n_noop("Apps"), .setting = ModeSettingAppSound},
#endif
  ADVANCED_ITEM,
};

static uint16_t prv_get_count(void *context) {
  const Page *page = context;
  uint16_t count = 0;
  for (uint16_t i = 0; i < page->count; i++) {
    count += !page->items[i].is_shown || page->items[i].is_shown();
  }
  return count;
}

//! @param index Among the items that are shown
static const Item *prv_get_item(uint16_t index, void *context) {
  const Item *item = ((const Page *)context)->items;
  while ((item->is_shown && !item->is_shown()) || index-- > 0) {
    item++;
  }
  return item;
}

static const char *prv_get_label(uint16_t index, void *context) {
  const Item *item = prv_get_item(index, context);
  return item->get_label ? item->get_label() : item->label;
}

static bool prv_item_is_overridden(const Item *item) {
  const bool affected = item->get_value ? (item->is_limited && item->is_limited())
                                        : device_mode_is_off_in_low_power(item->setting);
  return s_low_power && affected;
}

static bool prv_is_overridden(uint16_t index, void *context) {
  return prv_item_is_overridden(prv_get_item(index, context));
}

static const PopupNotice *prv_get_notice([[maybe_unused]] void *context) {
  static const PopupNotice s_notice = {
    .title = pbl_i18n_noop("Low power mode enabled"),
    .text = pbl_i18n_noop("Some settings are overridden in low power mode"),
  };
  return s_has_notice ? &s_notice : nullptr;
}

static const char *prv_get_value(uint16_t index, void *context) {
  const Item *item = prv_get_item(index, context);
  if (item->get_value) {
    return item->get_value();
  }
  const bool on = prv_get(item->setting);
  return (on && prv_is_overridden(index, context)) ? pbl_i18n_noop("Paused") : prv_on_off(on);
}

static const char *prv_get_header(uint16_t index, void *context) {
  const char *group = prv_get_item(index, context)->group;
  const bool same = (index > 0) && group == prv_get_item(index - 1, context)->group;
  return same ? nullptr : group;
}

static bool prv_select(uint16_t index, void *context) {
  const Item *item = prv_get_item(index, context);
  if (item->change) {
    item->change();
  } else {
    prv_set(item->setting, !prv_get(item->setting));
  }
  return false;
}

//! These settings are for this mode only
static const char *prv_get_note([[maybe_unused]] void *context) {
  static char s_note[POPUP_FRAME_NOTE_LEN];
  char mode[POPUP_FRAME_NOTE_LEN - 2];
  pbl_i18n_get_with_buffer(mode_settings_get_mode_name(s_edited_mode), mode, sizeof(mode));
  snprintf(s_note, sizeof(s_note), "(%s)", mode);
  return s_note;
}

/////////////////////
// Icons

void mode_settings_draw_screen_icon(GContext *ctx, GPoint c) {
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

void mode_settings_draw_noise_icon(GContext *ctx, GPoint c) {
  // A speaker and its waves
  graphics_fill_rect(ctx, &GRect(c.x - 11, c.y - 4, 5, 9));
  for (int16_t i = 0; i < 6; i++) {
    graphics_fill_rect(ctx, &GRect(c.x - 6 + i, c.y - 4 - i, 1, 9 + 2 * i));
  }
  graphics_draw_arc(ctx, GRect(c.x - 6, c.y - 6, 13, 13), GOvalScaleModeFitCircle,
                    TRIG_MAX_ANGLE / 8, 3 * TRIG_MAX_ANGLE / 8);
  graphics_draw_arc(ctx, GRect(c.x - 11, c.y - 11, 23, 23), GOvalScaleModeFitCircle,
                    TRIG_MAX_ANGLE / 8, 3 * TRIG_MAX_ANGLE / 8);
}

static GSize prv_icon_get_size([[maybe_unused]] KinoReel *reel) {
  return GSize(25, 25);
}

static void prv_icon_draw(KinoReel *reel, GContext *ctx, GPoint offset,
                          [[maybe_unused]] KinoReelProcessor *processor) {
  const GColor color = popup_frame_get_header_fg_color();
  graphics_context_set_fill_color(ctx, color);
  graphics_context_set_stroke_color(ctx, color);
  graphics_context_set_stroke_width(ctx, 3);
  const Page *page = kino_reel_custom_get_data(reel);
  page->draw_icon(ctx, GPoint(offset.x + 12, offset.y + 12));
}

/////////////////////
// Popups

static void prv_push(DeviceMode mode, const Page *page) {
  static const PopupMenuConfig s_config = {
    .get_note = prv_get_note,
    .get_label = prv_get_label,
    .get_value = prv_get_value,
    .get_header = prv_get_header,
    .is_overridden = prv_is_overridden,
    .get_notice = prv_get_notice,
    .select = prv_select,
    .get_count = prv_get_count,
  };
  static const KinoReelImpl s_icon_impl = {
    .reel_type = KinoReelTypeCustom,
    .get_size = prv_icon_get_size,
    .draw_processed = prv_icon_draw,
  };
  s_edited_mode = mode;
  s_low_power = prv_is_current() && device_mode_is_low_power();
  s_has_notice = false;
  for (uint16_t i = 0; i < page->count; i++) {
    s_has_notice = s_has_notice || prv_item_is_overridden(&page->items[i]);
  }
  popup_menu_push(page->name, kino_reel_custom_create(&s_icon_impl, (void *)page), page->count,
                  &s_config, (void *)page);
}

void mode_settings_push_screen(DeviceMode mode, bool has_advanced) {
  s_has_advanced = has_advanced;
  static const Page s_page = {
    pbl_i18n_noop("Screen"), s_screen_items, PBL_ARRAY_SIZE(s_screen_items),
    mode_settings_draw_screen_icon
  };
  prv_push(mode, &s_page);
}

void mode_settings_push_noise(DeviceMode mode, bool has_advanced) {
  s_has_advanced = has_advanced;
  static const Page s_page = {
    pbl_i18n_noop("Noise"), s_noise_items, PBL_ARRAY_SIZE(s_noise_items),
    mode_settings_draw_noise_icon
  };
  prv_push(mode, &s_page);
}

const char *mode_settings_get_mode_name(DeviceMode mode) {
  static const char *const s_names[DeviceModeCount] = {
    [DeviceModeNormal] = pbl_i18n_noop("Normal"),
    [DeviceModeQuiet] = pbl_i18n_noop("Quiet"),
    [DeviceModeTheater] = pbl_i18n_noop("Theater"),
    [DeviceModeSleep] = pbl_i18n_noop("Sleep"),
  };
  return s_names[mode];
}
