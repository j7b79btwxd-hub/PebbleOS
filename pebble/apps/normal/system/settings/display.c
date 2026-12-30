/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "display.h"

#include "content_size.h"
#include "motion_test.h"
#include "window.h"

#include <stdio.h>
#include <string.h>

#include <pbl/drivers/als.h>
#include <pbl/i18n/i18n.h>
#include <pbl/kernel/fatal.h>
#include <pbl/util/math.h>
#include <pbl/util/size.h>

#include <pebble/applib/app_malloc.h>
#include <pebble/applib/app_timer.h>
#include <pebble/apps/system/auto_curve.h>
#include <pebble/apps/system/brightness_slider.h>
#include <pebble/apps/system/settings/menu.h>
#include <pebble/apps/system/settings/option_menu.h>
#include <pebble/process_state/app_state/app_state.h>
#include <pebble/resource/language_pack.h>
#include <pebble/services/device_mode.h>
#include <pebble/services/language_pack.h>
#include <pebble/services/light.h>
#include <pebble/shell/prefs.h>
#include <pebble/shell/system_theme.h>
#include <pebble/ui/ui.h>

// Forward decl so the parent menu can push the Backlight submenu.
#ifdef CONFIG_BACKLIGHT
static void prv_backlight_submenu_push(void);
#endif

typedef struct SettingsDisplayData {
  SettingsCallbacks callbacks;
  struct pbl_i18n_catalog_info packs[LANGUAGE_PACK_COUNT];
  uint8_t pack_slots[LANGUAGE_PACK_COUNT];
  uint8_t pack_count;
  const char *language_labels[LANGUAGE_PACK_COUNT + 1];
} SettingsDisplayData;

#ifdef CONFIG_BACKLIGHT
typedef struct SettingsBacklightData {
  SettingsCallbacks callbacks;
#ifdef CONFIG_ALS
  char als_value_buffer[16]; // Buffer for ALS value display
#endif
  char backlight_percent_buffer[16]; // Buffer for backlight percentage display
  char intensity_buffer[8];
  AppTimer *update_timer; // Timer for live updating debug values
#ifdef CONFIG_ALS
  bool als_primed; // Whether we currently hold a pbl_als_prime() ref
#endif
} SettingsBacklightData;
#endif

static void prv_language_menu_select(OptionMenu *option_menu, int selection, void *context) {
  SettingsDisplayData *data = settings_option_menu_get_context((SettingsOptionMenuData *)context);
  if (selection > 0) {
    const uint8_t slot = data->pack_slots[selection - 1];
    struct pbl_i18n_catalog_info current;
    const struct pbl_i18n_catalog_info *previous = &data->packs[slot];
    if (!language_pack_get_info(slot, &current) || current.version != previous->version ||
        strcmp(current.locale, previous->locale) != 0) {
      app_window_stack_remove(&option_menu->window, true /* animated */);
      return;
    }
  }
  const ShellLanguage language =
      selection == 0 ? ShellLanguageEnglish
                     : shell_language_for_pack_slot(data->pack_slots[selection - 1]);
  app_window_stack_remove(&option_menu->window, true /* animated */);
  shell_prefs_set_language(language);
}

static void prv_language_menu_push(SettingsDisplayData *data) {
  data->pack_count = 0;
  data->language_labels[0] = "English";
  int selected = 0;
  for (uint8_t slot = 0; slot < LANGUAGE_PACK_COUNT; ++slot) {
    struct pbl_i18n_catalog_info *pack = &data->packs[slot];
    const bool valid = language_pack_get_info(slot, pack);
    if (!valid) {
      continue;
    }
    data->pack_slots[data->pack_count] = slot;
    data->language_labels[++data->pack_count] = pack->name;
    if (!shell_prefs_get_language_english() &&
        shell_prefs_get_language() == shell_language_for_pack_slot(slot)) {
      selected = data->pack_count;
    }
  }
  const uint8_t count = data->pack_count + 1;
  const OptionMenuCallbacks callbacks = {
    .select = prv_language_menu_select,
  };
  settings_option_menu_push(pbl_i18n_noop("Language"), OptionMenuContentType_SingleLine, selected,
                            &callbacks, count, false /* icons_enabled */, data->language_labels,
                            data);
}

// Text Size
/////////////////////////////

static const char *s_text_size_names[] = {
  [SettingsContentSize_Small] = pbl_i18n_noop("Smaller"),
  [SettingsContentSize_Default] = pbl_i18n_ctx_noop("TextSize", "Default"),
  [SettingsContentSize_Large] = pbl_i18n_noop("Larger"),
};

static void prv_text_size_menu_select(OptionMenu *option_menu, int selection, void *context) {
  system_theme_set_content_size(settings_content_size_to_preferred_size(selection));
  app_window_stack_remove(&option_menu->window, true /* animated */);
}

static void prv_text_size_menu_push(SettingsDisplayData *data) {
  const OptionMenuCallbacks callbacks = {
    .select = prv_text_size_menu_select,
  };
  /// The option in the Settings app for choosing the text size of the system UI.
  const char *title = pbl_i18n_noop("Text Size");
  const SettingsContentSize index =
      settings_content_size_from_preferred_size(system_theme_get_content_size());
  settings_option_menu_push(title, OptionMenuContentType_SingleLine, index, &callbacks,
                            SettingsContentSizeCount, true /* icons_enabled */, s_text_size_names,
                            data);
}

#ifdef CONFIG_BACKLIGHT
//! A brightness set here applies again, whatever was chosen in the control center
static void prv_use_auto_brightness(void) {
  device_mode_set_setting(DeviceModeNormal, ModeSettingBrightness, ModeBrightnessAuto);
}

// Intensity Settings
/////////////////////////////

static void prv_intensity_save(uint8_t intensity, [[maybe_unused]] bool is_auto) {
  prv_use_auto_brightness();
  backlight_set_intensity(intensity);
  settings_menu_mark_dirty(SettingsMenuItemDisplay);
}

static const char *prv_intensity_title(void) {
#ifdef CONFIG_DYNAMIC_BACKLIGHT
  if (backlight_is_dynamic_intensity_enabled()) {
    return pbl_i18n_noop("Max Intensity");
  }
#endif
  return pbl_i18n_noop("Intensity");
}

static void prv_intensity_slider_push(SettingsBacklightData *data) {
  static const BrightnessSliderConfig s_config = {.save = prv_intensity_save};
  brightness_slider_push(pbl_i18n_get(prv_intensity_title(), data), nullptr,
                         backlight_get_intensity(), false /* is_auto */, &s_config);
}

#ifdef CONFIG_SENSOR_ACCEL
// The movement that wakes the backlight
enum {
  WakeRaise,
  WakeShake,
  WakeOff
};
static const char *s_wake_labels[] = {
  pbl_i18n_noop("Raise"), pbl_i18n_noop("Shake"), pbl_i18n_noop("Off")
};

static int prv_wake_get_selection_index(void) {
  if (!backlight_is_motion_enabled()) {
    return WakeOff;
  }
  return (backlight_get_wake_gesture() == BacklightWakeGestureRaise) ? WakeRaise : WakeShake;
}

static void prv_wake_menu_select(OptionMenu *option_menu, int selection, void *context) {
  if (selection != WakeOff) {
    backlight_set_wake_gesture((selection == WakeRaise) ? BacklightWakeGestureRaise
                                                        : BacklightWakeGestureShake);
  }
  backlight_set_motion_enabled(selection != WakeOff);
  app_window_stack_remove(&option_menu->window, true /* animated */);
}

static void prv_wake_menu_push(SettingsDisplayData *data) {
  const OptionMenuCallbacks callbacks = {
    .select = prv_wake_menu_select,
  };
  const char *title =
      PBL_IF_RECT_ELSE(pbl_i18n_noop("WAKE GESTURE"), pbl_i18n_noop("Wake Gesture"));
  settings_option_menu_push(title, OptionMenuContentType_SingleLine, prv_wake_get_selection_index(),
                            &callbacks, PBL_ARRAY_SIZE(s_wake_labels), true /* icons_enabled */,
                            s_wake_labels, data);
}
#endif

#endif // CONFIG_BACKLIGHT

#ifdef CONFIG_ORIENTATION_MANAGER
// Orientation Settings
/////////////////////////////
static const char *s_display_orientation_labels[] = {
  pbl_i18n_ctx_noop("Orientation", "Default"),
  pbl_i18n_noop("Left-Handed"),
};

static int prv_display_orientation_get_selection_index() {
  return display_orientation_is_left() ? 1 : 0;
}

static void prv_display_orientation_menu_select(OptionMenu *option_menu, int selection,
                                                void *context) {
  if (prv_display_orientation_get_selection_index() == selection) {
    // No change
    app_window_stack_remove(&option_menu->window, true /* animated */);
    return;
  }

  display_orientation_set_left(!display_orientation_is_left());
  app_window_stack_remove(&option_menu->window, true /* animated */);
}

static void prv_display_orientation_menu_push(SettingsDisplayData *data) {
  const int index = prv_display_orientation_get_selection_index();
  const OptionMenuCallbacks callbacks = {
    .select = prv_display_orientation_menu_select,
  };

  const char *title = pbl_i18n_noop("Orientation");
  settings_option_menu_push(title, OptionMenuContentType_SingleLine, index, &callbacks,
                            PBL_ARRAY_SIZE(s_display_orientation_labels), true,
                            s_display_orientation_labels, data);
}
#endif

#ifdef CONFIG_BACKLIGHT
// Timeout Settings
/////////////////////////////

// Manual: button and touch presses
static const uint32_t s_timeout_values[] = {5000, 10000, 15000, 30000, 60000};
static const char *s_timeout_labels[] = {
  pbl_i18n_noop("5 Seconds"), pbl_i18n_noop("10 Seconds"), pbl_i18n_noop("15 Seconds"),
  pbl_i18n_noop("30 Seconds"), pbl_i18n_noop("60 Seconds")
};

// Automatic: raise, motion and notifications
static const uint32_t s_auto_timeout_values[] = {3000, 5000, 8000};
static const char *s_auto_timeout_labels[] = {
  pbl_i18n_noop("3 Seconds"), pbl_i18n_noop("5 Seconds"), pbl_i18n_noop("8 Seconds")
};

static int prv_timeout_index(const uint32_t *values, size_t count, uint32_t timeout_ms) {
  for (size_t i = 0; i < count; i++) {
    if (values[i] == timeout_ms) {
      return i;
    }
  }
  return 0;
}

static int prv_timeout_get_selection_index() {
  return prv_timeout_index(s_timeout_values, PBL_ARRAY_SIZE(s_timeout_values),
                           backlight_get_manual_timeout_ms());
}

static int prv_auto_timeout_get_selection_index() {
  return prv_timeout_index(s_auto_timeout_values, PBL_ARRAY_SIZE(s_auto_timeout_values),
                           backlight_get_timeout_ms());
}

static void prv_timeout_menu_select(OptionMenu *option_menu, int selection, void *context) {
  backlight_set_manual_timeout_ms(s_timeout_values[selection]);
  app_window_stack_remove(&option_menu->window, true /* animated */);
}

static void prv_auto_timeout_menu_select(OptionMenu *option_menu, int selection, void *context) {
  backlight_set_timeout_ms(s_auto_timeout_values[selection]);
  app_window_stack_remove(&option_menu->window, true /* animated */);
}

static void prv_timeout_menu_push(SettingsBacklightData *data) {
  const OptionMenuCallbacks callbacks = {
    .select = prv_timeout_menu_select,
  };
  const char *title = PBL_IF_RECT_ELSE(pbl_i18n_noop("MANUAL"), pbl_i18n_noop("Manual"));
  settings_option_menu_push(
      title, OptionMenuContentType_SingleLine, prv_timeout_get_selection_index(), &callbacks,
      PBL_ARRAY_SIZE(s_timeout_labels), true /* icons_enabled */, s_timeout_labels, data);
}

static void prv_auto_timeout_menu_push(SettingsBacklightData *data) {
  const OptionMenuCallbacks callbacks = {
    .select = prv_auto_timeout_menu_select,
  };
  const char *title = PBL_IF_RECT_ELSE(pbl_i18n_noop("AUTO"), pbl_i18n_noop("Automatic"));
  settings_option_menu_push(
      title, OptionMenuContentType_SingleLine, prv_auto_timeout_get_selection_index(), &callbacks,
      PBL_ARRAY_SIZE(s_auto_timeout_labels), true /* icons_enabled */, s_auto_timeout_labels, data);
}

// Touch Wake Settings
/////////////////////////////
#ifdef CONFIG_TOUCH
static const char *s_touch_wake_labels[] = {
  [BacklightTouchWake_DoubleTap] = pbl_i18n_noop("Double Tap"),
  [BacklightTouchWake_Tap] = pbl_i18n_noop("Tap"),
  [BacklightTouchWake_Off] = pbl_i18n_ctx_noop("TouchWake", "Off"),
};

static void prv_touch_wake_menu_select(OptionMenu *option_menu, int selection, void *context) {
  backlight_set_touch_wake((BacklightTouchWake)selection);
  app_window_stack_remove(&option_menu->window, true /* animated */);
}

static void prv_touch_wake_menu_push(SettingsBacklightData *data) {
  const int index = (int)backlight_get_touch_wake();
  const OptionMenuCallbacks callbacks = {
    .select = prv_touch_wake_menu_select,
  };
  const char *title =
      PBL_IF_RECT_ELSE(pbl_i18n_noop("WAKE ON TOUCH"), pbl_i18n_noop("Wake on touch"));
  settings_option_menu_push(title, OptionMenuContentType_SingleLine, index, &callbacks,
                            PBL_ARRAY_SIZE(s_touch_wake_labels), true /* icons_enabled */,
                            s_touch_wake_labels, data);
}
#endif

// Dynamic Backlight Settings
/////////////////////////////
#ifdef CONFIG_DYNAMIC_BACKLIGHT
static const char *s_dynamic_mode_labels[ModeCurveCount] = {
  [BacklightDynamicMode_Off] = pbl_i18n_ctx_noop("DynBacklight", "Off"),
  [BacklightDynamicMode_Bright] = pbl_i18n_noop("Bright"),
  [BacklightDynamicMode_Standard] = pbl_i18n_noop("Standard"),
  [BacklightDynamicMode_Dim] = pbl_i18n_noop("Dim"),
  [ModeCurveCustom] = pbl_i18n_noop("Custom"),
};

static void prv_dynamic_mode_menu_select(OptionMenu *option_menu, int selection, void *context) {
  if (selection == ModeCurveCustom) {
    auto_curve_editor_push(DeviceModeNormal);
    app_window_stack_remove(&option_menu->window, false /* animated */);
    return;
  }
  prv_use_auto_brightness();
  device_mode_set_curve_choice(DeviceModeNormal, (ModeCurve)selection);
  // Show it
  light_enable_interaction(true);
  app_window_stack_remove(&option_menu->window, true /* animated */);
}

static void prv_dynamic_mode_menu_push(SettingsBacklightData *data) {
  const int index = (int)device_mode_get_curve_choice(DeviceModeNormal);
  const OptionMenuCallbacks callbacks = {
    .select = prv_dynamic_mode_menu_select,
  };
  const char *title =
      PBL_IF_RECT_ELSE(pbl_i18n_noop("DYNAMIC BACKLIGHT"), pbl_i18n_noop("Dynamic Backlight"));
  settings_option_menu_push(title, OptionMenuContentType_SingleLine, index, &callbacks,
                            PBL_ARRAY_SIZE(s_dynamic_mode_labels), true /* icons_enabled */,
                            s_dynamic_mode_labels, data);
}
#endif

// Backlight Preset Settings
/////////////////////////////
static const char *s_backlight_preset_labels[BacklightPresetCount] = {
  [BacklightPreset_MaxBrightness] = pbl_i18n_noop("Max Brightness"),
  [BacklightPreset_Standard] = pbl_i18n_noop("Standard"),
  [BacklightPreset_BatterySaver] = pbl_i18n_noop("Battery Saver"),
  [BacklightPreset_Advanced] = pbl_i18n_noop("Advanced"),
};

static void prv_preset_menu_select(OptionMenu *option_menu, int selection, void *context) {
  prv_use_auto_brightness();
  backlight_set_preset((BacklightPreset)selection);
  if (selection != BacklightPreset_Advanced) {
    // Briefly turn the light on so the user sees the new preset's brightness.
    light_enable_interaction(true);
  }
  // Selecting (or leaving) Advanced adds/removes the Backlight Settings row.
  settings_menu_reload_data(SettingsMenuItemDisplay);
  settings_menu_mark_dirty(SettingsMenuItemDisplay);
  app_window_stack_remove(&option_menu->window, true /* animated */);
}

static void prv_preset_menu_push(SettingsDisplayData *data) {
  const int index = (int)backlight_get_preset();
  const OptionMenuCallbacks callbacks = {
    .select = prv_preset_menu_select,
  };
  const char *title = PBL_IF_RECT_ELSE(pbl_i18n_noop("BACKLIGHT"), pbl_i18n_noop("Backlight"));
  settings_option_menu_push(title, OptionMenuContentType_SingleLine, index, &callbacks,
                            PBL_ARRAY_SIZE(s_backlight_preset_labels), true /* icons_enabled */,
                            s_backlight_preset_labels, data);
}
#endif // CONFIG_BACKLIGHT

// Legacy App Mode Settings (Obelix only)
/////////////////////////////
#ifdef CONFIG_APP_SCALING
static const char *s_legacy_app_mode_labels[] = {
  pbl_i18n_noop("Centered"), pbl_i18n_noop("Scaled (Nearest)"), pbl_i18n_noop("Scaled (Bilinear)")
};

static void prv_legacy_app_mode_menu_select(OptionMenu *option_menu, int selection, void *context) {
  shell_prefs_set_legacy_app_render_mode((LegacyAppRenderMode)selection);
  app_window_stack_remove(&option_menu->window, true /*animated*/);
}

static void prv_legacy_app_mode_menu_push(SettingsDisplayData *data) {
  const int index = (int)shell_prefs_get_legacy_app_render_mode();
  const OptionMenuCallbacks callbacks = {
    .select = prv_legacy_app_mode_menu_select,
  };
  const char *title = pbl_i18n_noop("Legacy App Display");
  settings_option_menu_push(title, OptionMenuContentType_SingleLine, index, &callbacks,
                            PBL_ARRAY_SIZE(s_legacy_app_mode_labels), false /* icons_enabled */,
                            s_legacy_app_mode_labels, data);
}
#endif

#ifdef CONFIG_BACKLIGHT
// Backlight submenu
//////////////////////////////////////////////////////////////////////////////

enum SettingsBacklightItem {
  SettingsBacklightMode,
#ifdef CONFIG_ALS
  SettingsBacklightAmbientSensor,
#endif
#ifdef CONFIG_DYNAMIC_BACKLIGHT
  SettingsBacklightDynamicIntensity,
#endif
  SettingsBacklightIntensity,
#ifdef CONFIG_DYNAMIC_BACKLIGHT
  SettingsBacklightMaxScales,
#endif
#ifdef CONFIG_TOUCH
  SettingsBacklightTouchWake,
#endif
  SettingsBacklightTimeout,
  SettingsBacklightAutoTimeout,
  NumSettingsBacklightItems
};

static bool prv_backlight_item_is_visible(uint16_t item) {
  switch (item) {
    case SettingsBacklightMode:
    case SettingsBacklightTimeout:
    case SettingsBacklightAutoTimeout:
      // Always shown, even when the backlight is off.
      return true;
#ifdef CONFIG_TOUCH
    // The wake-on-touch row is only relevant when global touch is enabled.
    // It gets hidden dynamically (not just gated at compile time) so users
    // don't see a dangling backlight option that can't do anything.
    case SettingsBacklightTouchWake:
      return backlight_is_enabled() && touch_is_globally_enabled();
#endif
#ifdef CONFIG_DYNAMIC_BACKLIGHT
    case SettingsBacklightMaxScales:
      return backlight_is_enabled() && backlight_is_dynamic_intensity_enabled();
#endif
    default:
      return backlight_is_enabled();
  }
}

static uint16_t prv_backlight_item_from_row(uint16_t row) {
  uint16_t visible_row = 0;
  for (uint16_t item = 0; item < NumSettingsBacklightItems; item++) {
    if (!prv_backlight_item_is_visible(item)) {
      continue;
    }
    if (visible_row == row) {
      return item;
    }
    visible_row++;
  }
  pbl_panic();
}

static void prv_backlight_select_click_cb(SettingsCallbacks *context, uint16_t row) {
  SettingsBacklightData *data = (SettingsBacklightData *)context;
  switch (prv_backlight_item_from_row(row)) {
    case SettingsBacklightMode:
      light_toggle_enabled();
      break;
#ifdef CONFIG_TOUCH
    case SettingsBacklightTouchWake:
      prv_touch_wake_menu_push(data);
      break;
#endif
#ifdef CONFIG_ALS
    case SettingsBacklightAmbientSensor:
      light_toggle_ambient_sensor_enabled();
      break;
#endif
#ifdef CONFIG_DYNAMIC_BACKLIGHT
    case SettingsBacklightDynamicIntensity:
      prv_dynamic_mode_menu_push(data);
      break;
#endif
    case SettingsBacklightIntensity:
      prv_intensity_slider_push(data);
      break;
#ifdef CONFIG_DYNAMIC_BACKLIGHT
    case SettingsBacklightMaxScales:
      backlight_set_max_scales(!backlight_max_scales());
      light_enable_interaction(true);
      break;
#endif
    case SettingsBacklightTimeout:
      prv_timeout_menu_push(data);
      break;
    case SettingsBacklightAutoTimeout:
      prv_auto_timeout_menu_push(data);
      break;
    default:
      pbl_panic();
  }
  settings_menu_reload_data(SettingsMenuItemDisplay);
  settings_menu_mark_dirty(SettingsMenuItemDisplay);
}

static void prv_backlight_draw_row_cb(SettingsCallbacks *context, GContext *ctx,
                                      const Layer *cell_layer, uint16_t row, bool selected) {
  SettingsBacklightData *data = (SettingsBacklightData *)context;
  const char *title = nullptr;
  const char *subtitle = nullptr;
  switch (prv_backlight_item_from_row(row)) {
    case SettingsBacklightMode:
      title = pbl_i18n_noop("Backlight");
      if (backlight_is_enabled()) {
#ifdef CONFIG_DYNAMIC_BACKLIGHT
        if (backlight_is_dynamic_intensity_enabled()) {
          uint8_t current_percent = light_get_current_brightness_percent();
          snprintf(data->backlight_percent_buffer, sizeof(data->backlight_percent_buffer),
                   pbl_i18n_get("On - %d%%", data), (int)current_percent);
          subtitle = data->backlight_percent_buffer;
        } else {
          subtitle = pbl_i18n_ctx_noop("DeviceState", "On");
        }
#else
        subtitle = pbl_i18n_ctx_noop("DeviceState", "On");
#endif
      } else {
        subtitle = pbl_i18n_ctx_noop("DeviceState", "Off");
      }
      break;
#ifdef CONFIG_TOUCH
    case SettingsBacklightTouchWake:
      title = pbl_i18n_noop("Wake on touch");
      subtitle = s_touch_wake_labels[backlight_get_touch_wake()];
      break;
#endif
#ifdef CONFIG_ALS
    case SettingsBacklightAmbientSensor:
      title = pbl_i18n_noop("Ambient Sensor");
      if (backlight_is_ambient_sensor_enabled()) {
        uint32_t als_value = light_get_ambient_gate_lux();
        snprintf(data->als_value_buffer, sizeof(data->als_value_buffer),
                 pbl_i18n_get("On (%d)", data), (int)als_value);
        subtitle = data->als_value_buffer;
      } else {
        subtitle = pbl_i18n_ctx_noop("DeviceState", "Off");
      }
      break;
#endif
#ifdef CONFIG_DYNAMIC_BACKLIGHT
    case SettingsBacklightDynamicIntensity:
      title = pbl_i18n_noop("Dynamic Backlight");
      subtitle = s_dynamic_mode_labels[device_mode_get_curve_choice(DeviceModeNormal)];
      break;
#endif
    case SettingsBacklightIntensity:
      title = prv_intensity_title();
      snprintf(data->intensity_buffer, sizeof(data->intensity_buffer), "%u%%",
               brightness_slider_get_percent(backlight_get_intensity()));
      subtitle = data->intensity_buffer;
      break;
#ifdef CONFIG_DYNAMIC_BACKLIGHT
    case SettingsBacklightMaxScales:
      title = pbl_i18n_noop("Maximum Works As");
      subtitle = auto_curve_get_max_name();
      break;
#endif
    case SettingsBacklightTimeout:
      title = pbl_i18n_noop("Manual timeout");
      subtitle = s_timeout_labels[prv_timeout_get_selection_index()];
      break;
    case SettingsBacklightAutoTimeout:
      title = pbl_i18n_noop("Auto timeout");
      subtitle = s_auto_timeout_labels[prv_auto_timeout_get_selection_index()];
      break;
    default:
      pbl_panic();
  }
  // Some rows have no subtitle
  menu_cell_basic_draw(ctx, cell_layer, pbl_i18n_get(title, data),
                       subtitle ? pbl_i18n_get(subtitle, data) : nullptr, nullptr);
}

static uint16_t prv_backlight_num_rows_cb(SettingsCallbacks *context) {
  uint16_t rows = 0;
  for (uint16_t item = 0; item < NumSettingsBacklightItems; item++) {
    if (prv_backlight_item_is_visible(item)) {
      rows++;
    }
  }
  return rows;
}

// Timer refresh while the Backlight submenu is visible — lets us live-update
// the ALS reading and the dynamic-backlight percentage subtitle.
#define UPDATE_INTERVAL_MS 500
static void prv_backlight_update_timer_cb(void *context) {
  SettingsBacklightData *data = (SettingsBacklightData *)context;
  settings_menu_mark_dirty(SettingsMenuItemDisplay);
  data->update_timer = app_timer_register(UPDATE_INTERVAL_MS, prv_backlight_update_timer_cb, data);
}

static void prv_backlight_appear_cb(SettingsCallbacks *context) {
  SettingsBacklightData *data = (SettingsBacklightData *)context;
  if (!data->update_timer) {
    data->update_timer =
        app_timer_register(UPDATE_INTERVAL_MS, prv_backlight_update_timer_cb, data);
  }
#ifdef CONFIG_ALS
  // Hold the ALS in continuous mode while this submenu is visible so the
  // 500 ms refresh tick doesn't pay a full integration time per read.
  if (!data->als_primed) {
    pbl_als_prime(ALS);
    data->als_primed = true;
  }
#endif
}

static void prv_backlight_hide_cb(SettingsCallbacks *context) {
  SettingsBacklightData *data = (SettingsBacklightData *)context;
  if (data->update_timer) {
    app_timer_cancel(data->update_timer);
    data->update_timer = nullptr;
  }
#ifdef CONFIG_ALS
  if (data->als_primed) {
    pbl_als_release(ALS);
    data->als_primed = false;
  }
#endif
}

static void prv_backlight_deinit_cb(SettingsCallbacks *context) {
  SettingsBacklightData *data = (SettingsBacklightData *)context;
  if (data->update_timer) {
    app_timer_cancel(data->update_timer);
    data->update_timer = nullptr;
  }
#ifdef CONFIG_ALS
  if (data->als_primed) {
    pbl_als_release(ALS);
    data->als_primed = false;
  }
#endif
  pbl_i18n_free_all(data);
  app_free(data);
}

static void prv_backlight_submenu_push(void) {
  SettingsBacklightData *data = app_malloc_check(sizeof(*data));
  *data = (SettingsBacklightData){};

  data->callbacks = (SettingsCallbacks){
    .deinit = prv_backlight_deinit_cb,
    .draw_row = prv_backlight_draw_row_cb,
    .select_click = prv_backlight_select_click_cb,
    .num_rows = prv_backlight_num_rows_cb,
    .appear = prv_backlight_appear_cb,
    .hide = prv_backlight_hide_cb,
  };

  const char *title = pbl_i18n_noop("Backlight Settings");
  Window *window =
      settings_window_create_with_title(SettingsMenuItemDisplay, title, &data->callbacks);
  app_window_stack_push(window, true /* animated */);
}
#endif // CONFIG_BACKLIGHT

// Display top-level menu
//////////////////////////////////////////////////////////////////////////////

// Keyboard Settings
/////////////////////////////
static const char *s_keyboard_labels[KeyboardLayoutCount] = {
  [KeyboardLayoutAlphabetical] = pbl_i18n_noop("Alphabetical"),
  [KeyboardLayoutQwerty] = "QWERTY",
  [KeyboardLayoutAzerty] = "AZERTY",
};

static void prv_keyboard_menu_select(OptionMenu *option_menu, int selection, void *context) {
  shell_prefs_set_keyboard_layout((KeyboardLayout)selection);
  app_window_stack_remove(&option_menu->window, true /* animated */);
}

static void prv_keyboard_menu_push(SettingsDisplayData *data) {
  const OptionMenuCallbacks callbacks = {
    .select = prv_keyboard_menu_select,
  };
  const char *title = PBL_IF_RECT_ELSE(pbl_i18n_noop("KEYBOARD"), pbl_i18n_noop("Keyboard"));
  settings_option_menu_push(
      title, OptionMenuContentType_SingleLine, shell_prefs_get_keyboard_layout(), &callbacks,
      PBL_ARRAY_SIZE(s_keyboard_labels), true /* icons_enabled */, s_keyboard_labels, data);
}

// Recent Apps Settings
/////////////////////////////
static const char *s_recent_apps_labels[RECENT_APPS_COUNT_MAX + 1] = {
  pbl_i18n_noop("None"), "1", "2", "3", "4", "5", "6", "7", "8",
};

static void prv_recent_apps_menu_select(OptionMenu *option_menu, int selection, void *context) {
  shell_prefs_set_recent_apps_count((uint8_t)selection);
  app_window_stack_remove(&option_menu->window, true /* animated */);
}

static void prv_recent_apps_menu_push(SettingsDisplayData *data) {
  const OptionMenuCallbacks callbacks = {
    .select = prv_recent_apps_menu_select,
  };
  const char *title = PBL_IF_RECT_ELSE(pbl_i18n_noop("RECENT APPS"), pbl_i18n_noop("Recent Apps"));
  settings_option_menu_push(
      title, OptionMenuContentType_SingleLine, shell_prefs_get_recent_apps_count(), &callbacks,
      PBL_ARRAY_SIZE(s_recent_apps_labels), true /* icons_enabled */, s_recent_apps_labels, data);
}

enum SettingsDisplayItem {
#ifdef CONFIG_BACKLIGHT
  SettingsDisplayBacklight,
  SettingsDisplayBacklightSettings,
  SettingsDisplayFineLevels,
  SettingsDisplayLowLevels,
#ifdef CONFIG_SENSOR_ACCEL
  SettingsDisplayWake,
  SettingsDisplayMotionTest,
#endif
#endif
#ifdef CONFIG_TOUCH
  SettingsDisplayTouchNav,
  SettingsDisplayTouchNavMenus,
#ifdef CONFIG_HAPTICS
  SettingsDisplayTouchHaptics,
#endif
#endif
#ifdef CONFIG_ORIENTATION_MANAGER
  SettingsDisplayOrientation,
#endif
  SettingsDisplayTextSize,
  SettingsDisplayLanguage,
  SettingsDisplayKeyboard,
  SettingsDisplayRecentApps,
#ifdef CONFIG_APP_SCALING
  SettingsDisplayLegacyAppMode,
#endif
  NumSettingsDisplayItems
};

static bool prv_display_item_is_visible(uint16_t item) {
#ifdef CONFIG_BACKLIGHT
  // The full backlight submenu only shows for the Advanced backlight mode;
  // the presets cover everything it contains.
  if (item == SettingsDisplayBacklightSettings) {
    return backlight_get_preset() == BacklightPreset_Advanced;
  }
  if (item == SettingsDisplayFineLevels) {
    return backlight_is_enabled() && light_can_set_fine_levels();
  }
  if (item == SettingsDisplayLowLevels) {
    return backlight_is_enabled() && light_can_set_fine_levels() && backlight_has_fine_levels();
  }
#ifdef CONFIG_SENSOR_ACCEL
  if (item == SettingsDisplayWake || item == SettingsDisplayMotionTest) {
    return backlight_is_enabled();
  }
#endif
#endif
#ifdef CONFIG_TOUCH
  // The Touch Navigation row (native menu gestures) only has an effect while the master Touch
  // switch is on.
  if (item == SettingsDisplayTouchNavMenus) {
    return touch_is_globally_enabled();
  }
#ifdef CONFIG_HAPTICS
  // Touch haptics answer the menu gestures, so they need touch navigation too.
  if (item == SettingsDisplayTouchHaptics) {
    return touch_is_globally_enabled() && touch_navigation_menu_is_enabled();
  }
#endif
#endif
  return true;
}

static uint16_t prv_display_item_from_row(uint16_t row) {
  uint16_t visible_row = 0;
  for (uint16_t item = 0; item < NumSettingsDisplayItems; item++) {
    if (!prv_display_item_is_visible(item)) {
      continue;
    }
    if (visible_row == row) {
      return item;
    }
    visible_row++;
  }
  pbl_panic();
}

static void prv_display_select_click_cb(SettingsCallbacks *context, uint16_t row) {
  switch (prv_display_item_from_row(row)) {
#ifdef CONFIG_BACKLIGHT
    case SettingsDisplayBacklight:
      prv_preset_menu_push((SettingsDisplayData *)context);
      break;
    case SettingsDisplayBacklightSettings:
      prv_backlight_submenu_push();
      break;
    case SettingsDisplayFineLevels:
      backlight_set_fine_levels(!backlight_has_fine_levels());
      break;
    case SettingsDisplayLowLevels:
      backlight_set_low_levels(!backlight_has_low_levels());
      break;
#ifdef CONFIG_SENSOR_ACCEL
    case SettingsDisplayWake:
      prv_wake_menu_push((SettingsDisplayData *)context);
      break;
    case SettingsDisplayMotionTest:
      settings_motion_test_push();
      break;
#endif
#endif
#ifdef CONFIG_TOUCH
    case SettingsDisplayTouchNav:
      // The master "Touch" row IS the global touch kill switch:
      // off = sensor down, events dropped, nothing touch-driven anywhere.
      touch_set_globally_enabled(!touch_is_globally_enabled());
      break;
    case SettingsDisplayTouchNavMenus:
      touch_set_navigation_menu_enabled(!touch_navigation_menu_is_enabled());
      break;
#ifdef CONFIG_HAPTICS
    case SettingsDisplayTouchHaptics:
      touch_set_haptics_enabled(!touch_haptics_is_enabled());
      break;
#endif
#endif
#ifdef CONFIG_ORIENTATION_MANAGER
    case SettingsDisplayOrientation:
      prv_display_orientation_menu_push((SettingsDisplayData *)context);
      break;
#endif
    case SettingsDisplayTextSize:
      prv_text_size_menu_push((SettingsDisplayData *)context);
      break;
    case SettingsDisplayLanguage:
      prv_language_menu_push((SettingsDisplayData *)context);
      break;
    case SettingsDisplayKeyboard:
      prv_keyboard_menu_push((SettingsDisplayData *)context);
      break;
    case SettingsDisplayRecentApps:
      prv_recent_apps_menu_push((SettingsDisplayData *)context);
      break;
#ifdef CONFIG_APP_SCALING
    case SettingsDisplayLegacyAppMode:
      prv_legacy_app_mode_menu_push((SettingsDisplayData *)context);
      break;
#endif
    default:
      pbl_panic();
  }
  settings_menu_reload_data(SettingsMenuItemDisplay);
  settings_menu_mark_dirty(SettingsMenuItemDisplay);
}

static void prv_display_draw_row_cb(SettingsCallbacks *context, GContext *ctx,
                                    const Layer *cell_layer, uint16_t row, bool selected) {
  SettingsDisplayData *data = (SettingsDisplayData *)context;
  const char *title = nullptr;
  const char *subtitle = nullptr;
  switch (prv_display_item_from_row(row)) {
#ifdef CONFIG_BACKLIGHT
    case SettingsDisplayBacklight:
      title = pbl_i18n_noop("Backlight");
      subtitle = backlight_is_enabled() ? s_backlight_preset_labels[backlight_get_preset()]
                                        : pbl_i18n_ctx_noop("DeviceState", "Off");
      break;
    case SettingsDisplayBacklightSettings:
      title = pbl_i18n_noop("Backlight Settings");
      break;
    case SettingsDisplayFineLevels:
      title = pbl_i18n_noop("Finer Brightness");
      subtitle = backlight_has_fine_levels() ? pbl_i18n_ctx_noop("DeviceState", "On")
                                             : pbl_i18n_ctx_noop("DeviceState", "Off");
      break;
    case SettingsDisplayLowLevels:
      title = pbl_i18n_noop("Low Brightness");
      subtitle = backlight_has_low_levels() ? pbl_i18n_ctx_noop("DeviceState", "On")
                                            : pbl_i18n_ctx_noop("DeviceState", "Off");
      break;
#ifdef CONFIG_SENSOR_ACCEL
    case SettingsDisplayWake:
      title = pbl_i18n_noop("Wake Gesture");
      subtitle = s_wake_labels[prv_wake_get_selection_index()];
      break;
    case SettingsDisplayMotionTest:
      title = pbl_i18n_noop("Motion Test");
      break;
#endif
#endif
#ifdef CONFIG_TOUCH
    case SettingsDisplayTouchNav:
      title = pbl_i18n_noop("Touch");
      subtitle = touch_is_globally_enabled() ? pbl_i18n_noop("On") : pbl_i18n_noop("Off");
      break;
    case SettingsDisplayTouchNavMenus:
      title = pbl_i18n_noop("Touch Navigation");
      subtitle = touch_navigation_menu_is_enabled() ? pbl_i18n_noop("On") : pbl_i18n_noop("Off");
      break;
#ifdef CONFIG_HAPTICS
    case SettingsDisplayTouchHaptics:
      title = pbl_i18n_noop("Touch Haptics");
      subtitle = touch_haptics_is_enabled() ? pbl_i18n_noop("On") : pbl_i18n_noop("Off");
      break;
#endif
#endif
#ifdef CONFIG_ORIENTATION_MANAGER
    case SettingsDisplayOrientation:
      title = pbl_i18n_noop("Orientation");
      subtitle = s_display_orientation_labels[prv_display_orientation_get_selection_index()];
      break;
#endif
    case SettingsDisplayTextSize: {
      /// String within Settings->Display that describes the text font size
      title = pbl_i18n_noop("Text Size");
      const SettingsContentSize index =
          settings_content_size_from_preferred_size(system_theme_get_content_size());
      subtitle = (index < SettingsContentSizeCount) ? s_text_size_names[index] : "";
      break;
    }
    case SettingsDisplayLanguage:
      title = pbl_i18n_noop("Language");
      subtitle = pbl_i18n_get_lang_name();
      break;
    case SettingsDisplayKeyboard:
      title = pbl_i18n_noop("Keyboard");
      subtitle = s_keyboard_labels[shell_prefs_get_keyboard_layout()];
      break;
    case SettingsDisplayRecentApps:
      title = pbl_i18n_noop("Recent Apps");
      subtitle = s_recent_apps_labels[shell_prefs_get_recent_apps_count()];
      break;
#ifdef CONFIG_APP_SCALING
    case SettingsDisplayLegacyAppMode:
      title = pbl_i18n_noop("Legacy Apps");
      subtitle = s_legacy_app_mode_labels[shell_prefs_get_legacy_app_render_mode()];
      break;
#endif
    default:
      pbl_panic();
  }
  // Some rows have no subtitle
  menu_cell_basic_draw(ctx, cell_layer, pbl_i18n_get(title, data),
                       subtitle ? pbl_i18n_get(subtitle, data) : nullptr, nullptr);
}

static uint16_t prv_display_num_rows_cb(SettingsCallbacks *context) {
  uint16_t rows = 0;
  for (uint16_t item = 0; item < NumSettingsDisplayItems; item++) {
    if (prv_display_item_is_visible(item)) {
      rows++;
    }
  }
  return rows;
}

static void prv_display_deinit_cb(SettingsCallbacks *context) {
  SettingsDisplayData *data = (SettingsDisplayData *)context;
  pbl_i18n_free_all(data);
  app_free(data);
}

static Window *prv_init(void) {
  SettingsDisplayData *data = app_malloc_check(sizeof(*data));
  *data = (SettingsDisplayData){};

  data->callbacks = (SettingsCallbacks){
    .deinit = prv_display_deinit_cb,
    .draw_row = prv_display_draw_row_cb,
    .select_click = prv_display_select_click_cb,
    .num_rows = prv_display_num_rows_cb,
  };

  return settings_window_create(SettingsMenuItemDisplay, &data->callbacks);
}

const SettingsModuleMetadata *settings_display_get_info(void) {
  static const SettingsModuleMetadata s_module_info = {
    .name = pbl_i18n_noop("Display"),
    .init = prv_init,
  };

  return &s_module_info;
}
