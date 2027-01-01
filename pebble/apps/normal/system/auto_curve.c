/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <stdio.h>
#include <string.h>

#include <pbl/i18n/i18n.h>
#include <pbl/util/size.h>

#include <pebble/applib/app_malloc.h>
#include <pebble/apps/system/auto_curve.h>
#include <pebble/apps/system/brightness_slider.h>
#include <pebble/services/light.h>
#include <pebble/services/light_curve.h>
#include <pebble/ui/app_window_stack.h>
#include <pebble/ui/popup_menu.h>

const char *auto_curve_get_name(ModeCurve curve) {
  switch (curve) {
    case ModeCurveSame:
      return pbl_i18n_noop("As Normal");
    case ModeCurveBright:
      return pbl_i18n_noop("Bright");
    case ModeCurveStandard:
      return pbl_i18n_noop("Standard");
    case ModeCurveDim:
      return pbl_i18n_noop("Dim");
    case ModeCurveCustom:
      return pbl_i18n_noop("Custom");
    default:
      return pbl_i18n_noop("Off");
  }
}

const char *auto_curve_get_max_name(void) {
  return backlight_max_scales() ? pbl_i18n_noop("Ratio") : pbl_i18n_noop("Cap");
}

static void prv_use_curve(DeviceMode mode, ModeCurve curve) {
  device_mode_set_curve_choice(mode, curve);
  device_mode_set_setting(mode, ModeSettingBrightness, ModeBrightnessAuto);
  // Show it
  light_enable_interaction(true);
}

/////////////////////
// Editor of the custom curve

typedef struct {
  Window *window;
  DeviceMode mode;
  LightCurve curve; //!< not saved yet
  bool changed;
  uint8_t selected; //!< level that the popup over the list is about
} CurveEditor;

//! The open editor, as the slider has no context
static CurveEditor *s_editor;

static void prv_editor_save(void) {
  CurveEditor *editor = s_editor;
  // The maximum must not lower the levels that were just chosen
  uint8_t max =
      (backlight_max_scales() && editor->curve.count > 0) ? 100 : backlight_get_intensity();
  for (uint8_t i = 0; i < editor->curve.count; i++) {
    max = PBL_MAX(max, editor->curve.points[i].intensity);
  }
  if (max != backlight_get_intensity()) {
    backlight_set_intensity(max);
  }
  device_mode_set_custom_curve(editor->mode, &editor->curve);
  ModeCurve curve = ModeCurveCustom;
  if (editor->curve.count == 0) {
    curve = (editor->mode == DeviceModeNormal) ? ModeCurveStandard : ModeCurveSame;
  }
  prv_use_curve(editor->mode, curve);
  editor->changed = false;
}

// Slider for a new level

static void prv_level_submit(uint32_t lux, uint8_t intensity) {
  light_curve_add(&s_editor->curve, lux, intensity);
  s_editor->changed = true;
}

static uint8_t prv_level_suggest(uint32_t lux) {
  return light_get_auto_intensity(s_editor->mode, lux);
}

static void prv_add_level(void) {
  static const BrightnessSliderConfig s_config = {
    .submit = prv_level_submit,
    .suggest = prv_level_suggest,
  };
  brightness_slider_push(pbl_i18n_noop("Add a level"), nullptr, backlight_get_intensity(),
                         false /* is_auto */, &s_config);
}

// Popup for a level of the list

static void prv_level_save(uint8_t intensity, [[maybe_unused]] bool is_auto) {
  s_editor->curve.points[s_editor->selected].intensity = intensity;
  s_editor->changed = true;
}

static const char *prv_level_label(uint16_t index, [[maybe_unused]] void *context) {
  return index == 0 ? pbl_i18n_noop("Brightness") : pbl_i18n_noop("Remove");
}

static bool prv_level_select(uint16_t index, [[maybe_unused]] void *context) {
  static const BrightnessSliderConfig s_config = {.save = prv_level_save};
  if (index == 0) {
    brightness_slider_push(pbl_i18n_noop("Brightness"), nullptr,
                           s_editor->curve.points[s_editor->selected].intensity,
                           false /* is_auto */, &s_config);
  } else {
    light_curve_remove(&s_editor->curve, s_editor->selected);
    s_editor->changed = true;
  }
  return true;
}

static void prv_open_level(uint8_t index) {
  static const PopupMenuConfig s_config = {
    .get_label = prv_level_label,
    .select = prv_level_select,
  };
  s_editor->selected = index;
  char title[16];
  snprintf(title, sizeof(title), "%u lux", s_editor->curve.points[index].lux);
  popup_menu_push(title, nullptr, 2, &s_config, nullptr);
}

// Question before the changes are lost

static const char *prv_unsaved_label(uint16_t index, [[maybe_unused]] void *context) {
  return index == 0 ? pbl_i18n_noop("Save") : pbl_i18n_noop("Discard");
}

static bool prv_unsaved_select(uint16_t index, [[maybe_unused]] void *context) {
  if (index == 0) {
    prv_editor_save();
  }
  app_window_stack_remove(s_editor->window, false /* animated */);
  return true;
}

static bool prv_editor_can_close([[maybe_unused]] void *context) {
  static const PopupMenuConfig s_config = {
    .get_label = prv_unsaved_label,
    .select = prv_unsaved_select,
  };
  if (s_editor->changed) {
    popup_menu_push(pbl_i18n_noop("Save the curve?"), nullptr, 2, &s_config, nullptr);
    return false;
  }
  return true;
}

// The list: a row to add a level, the levels, and a row to save

static uint16_t prv_editor_count([[maybe_unused]] void *context) {
  return s_editor->curve.count + 2;
}

static bool prv_is_level(uint16_t index) {
  return index >= 1 && index <= s_editor->curve.count;
}

static const char *prv_editor_label(uint16_t index, [[maybe_unused]] void *context) {
  static char s_label[12];
  if (!prv_is_level(index)) {
    return index == 0 ? pbl_i18n_noop("Add a level") : pbl_i18n_noop("Save curve");
  }
  snprintf(s_label, sizeof(s_label), "%u lux", s_editor->curve.points[index - 1].lux);
  return s_label;
}

static const char *prv_editor_value(uint16_t index, [[maybe_unused]] void *context) {
  static char s_value[8];
  if (!prv_is_level(index)) {
    return "";
  }
  snprintf(s_value, sizeof(s_value), "%u%%",
           brightness_slider_get_percent(s_editor->curve.points[index - 1].intensity));
  return s_value;
}

static bool prv_editor_select(uint16_t index, [[maybe_unused]] void *context) {
  if (index == 0) {
    prv_add_level();
    return false;
  }
  if (prv_is_level(index)) {
    prv_open_level(index - 1);
    return false;
  }
  prv_editor_save();
  return true;
}

static void prv_editor_closed(void *context) {
  app_free(context);
  s_editor = nullptr;
}

void auto_curve_editor_push(DeviceMode mode) {
  static const PopupMenuConfig s_config = {
    .get_label = prv_editor_label,
    .get_value = prv_editor_value,
    .get_count = prv_editor_count,
    .select = prv_editor_select,
    .can_close = prv_editor_can_close,
    .closed = prv_editor_closed,
  };
  s_editor = app_zalloc_check(sizeof(*s_editor));
  s_editor->mode = mode;
  s_editor->curve = *device_mode_get_custom_curve(mode);
  popup_menu_push(pbl_i18n_noop("Custom curve"), nullptr, prv_editor_count(nullptr), &s_config,
                  s_editor);
  s_editor->window = app_window_stack_get_top_window();
}

/////////////////////
// Menu

static const ModeCurve s_curves[] = {
  ModeCurveSame, ModeCurveDim, ModeCurveStandard, ModeCurveBright, ModeCurveCustom
};
static DeviceMode s_menu_mode;

//! Normal has no other mode to follow
static uint16_t prv_first_curve(void) {
  return (s_menu_mode == DeviceModeNormal) ? 1 : 0;
}

//! After the curves come the row that edits the custom one, and the one about the maximum
static bool prv_is_edit_row(uint16_t index) {
  return index + prv_first_curve() == PBL_ARRAY_SIZE(s_curves);
}

static bool prv_is_max_row(uint16_t index) {
  return index + prv_first_curve() == PBL_ARRAY_SIZE(s_curves) + 1;
}

static const char *prv_menu_label(uint16_t index, [[maybe_unused]] void *context) {
  if (prv_is_max_row(index)) {
    return pbl_i18n_noop("Maximum");
  }
  return prv_is_edit_row(index) ? pbl_i18n_noop("Edit custom")
                                : auto_curve_get_name(s_curves[index + prv_first_curve()]);
}

static const char *prv_menu_value(uint16_t index, [[maybe_unused]] void *context) {
  if (prv_is_max_row(index)) {
    return auto_curve_get_max_name();
  }
  const bool is_auto =
      device_mode_get_setting(s_menu_mode, ModeSettingBrightness) == ModeBrightnessAuto;
  return (is_auto && !prv_is_edit_row(index) &&
          s_curves[index + prv_first_curve()] == device_mode_get_curve_choice(s_menu_mode))
             ? pbl_i18n_noop("On")
             : "";
}

static bool prv_menu_select(uint16_t index, [[maybe_unused]] void *context) {
  if (prv_is_max_row(index)) {
    backlight_set_max_scales(!backlight_max_scales());
    // Show it
    light_enable_interaction(true);
    return false;
  }
  if (prv_is_edit_row(index)) {
    auto_curve_editor_push(s_menu_mode);
    return true;
  }
  const ModeCurve curve = s_curves[index + prv_first_curve()];
  if (curve == ModeCurveCustom && device_mode_get_custom_curve(s_menu_mode)->count == 0) {
    // Nothing to use yet
    auto_curve_editor_push(s_menu_mode);
    return true;
  }
  prv_use_curve(s_menu_mode, curve);
  return true;
}

void auto_curve_menu_push(DeviceMode mode) {
  static const PopupMenuConfig s_config = {
    .get_label = prv_menu_label,
    .get_value = prv_menu_value,
    .select = prv_menu_select,
  };
  s_menu_mode = mode;
  const uint16_t first = prv_first_curve();
  const ModeCurve choice = device_mode_get_curve_choice(mode);
  uint16_t selected = 0;
  for (uint16_t i = first; i < PBL_ARRAY_SIZE(s_curves); i++) {
    if (s_curves[i] == choice) {
      selected = i - first;
    }
  }
  popup_menu_push_selected(pbl_i18n_noop("Auto curve"), nullptr,
                           PBL_ARRAY_SIZE(s_curves) + 2 - first, selected, &s_config, nullptr);
}
