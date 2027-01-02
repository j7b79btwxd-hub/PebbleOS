/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "experimental.h"

#include "color_grid.h"
#include "touch_test.h"
#include "window.h"

#ifdef CONFIG_SETTINGS_EXPERIMENTAL

#include <pbl/i18n/i18n.h>
#include <pbl/kernel/fatal.h>
#include <pbl/util/size.h>

#include <pebble/applib/app_malloc.h>
#include <pebble/apps/system/settings/option_menu.h>
#include <pebble/services/activity/activity.h>
#include <pebble/services/device_mode.h>
#include <pebble/services/light.h>
#include <pebble/shell/prefs.h>
#include <pebble/ui/ui.h>

typedef enum {
  GroupWake,
  GroupScreen,
  GroupKeyboard,
  GroupFirmware,
  GroupTests,
} Group;

static const char *const s_group_titles[] = {
  /// Title above the settings on how the watch wakes up and reacts to the wrist
  [GroupWake] = pbl_i18n_noop("Wake and Gestures"),
  [GroupScreen] = pbl_i18n_noop("Screen"),
  [GroupKeyboard] = pbl_i18n_noop("Keyboard"),
  [GroupFirmware] = pbl_i18n_noop("Firmware"),
  /// Title above the screens that test the hardware
  [GroupTests] = pbl_i18n_noop("Tests"),
};

//! A feature that can be turned on or off, or a screen or list. To add one, add it to s_features.
typedef struct {
  Group group;
  const char *title;
  void (*open)(void);              //!< Opens a screen or a list of choices. NULL for the others.
  const char *(*get_choice)(void); //!< The current choice of a list. NULL for the others.
  bool (*get)(void);
  void (*set)(bool enabled);
  bool (*is_visible)(void); //!< NULL if always
  bool (*is_paused)(void);  //!< On, but without effect for now. NULL if never.
} Feature;

#ifdef CONFIG_BACKLIGHT
static bool prv_can_set_fine_levels(void) {
  return backlight_is_enabled() && light_can_set_fine_levels();
}

static bool prv_can_set_low_levels(void) {
  return prv_can_set_fine_levels() && backlight_has_fine_levels();
}
#endif

#ifdef CONFIG_SERVICE_TICK_TIMER_IDLE
static const uint8_t s_idle_values[] = {1, 2, 5, 10, 15, 20, 30};
static const char *s_idle_labels[] = {
  pbl_i18n_noop("1 Second"),   pbl_i18n_noop("2 Seconds"),  pbl_i18n_noop("5 Seconds"),
  pbl_i18n_noop("10 Seconds"), pbl_i18n_noop("15 Seconds"), pbl_i18n_noop("20 Seconds"),
  pbl_i18n_noop("30 Seconds"),
};
static_assert(PBL_ARRAY_SIZE(s_idle_values) == PBL_ARRAY_SIZE(s_idle_labels), "");

static int prv_idle_get_index(void) {
  for (size_t i = 0; i < PBL_ARRAY_SIZE(s_idle_values); i++) {
    if (s_idle_values[i] == shell_prefs_get_idle_watchface_s()) {
      return i;
    }
  }
  return 0;
}

static const char *prv_idle_get_choice(void) {
  return s_idle_labels[prv_idle_get_index()];
}

static void prv_idle_select(OptionMenu *option_menu, int selection, void *context) {
  shell_prefs_set_idle_watchface_s(s_idle_values[selection]);
  app_window_stack_remove(&option_menu->window, true /* animated */);
}

static void prv_idle_menu_push(void) {
  const OptionMenuCallbacks callbacks = {
    .select = prv_idle_select,
  };
  /// Title of the list of refresh speeds, short to fit a round screen
  settings_option_menu_push(pbl_i18n_noop("Idle Refresh"), OptionMenuContentType_SingleLine,
                            prv_idle_get_index(), &callbacks, PBL_ARRAY_SIZE(s_idle_labels),
                            true /* icons_enabled */, s_idle_labels, nullptr);
}
#endif

#ifdef CONFIG_TOUCH
static const char *s_offset_labels[KeyboardOffsetCount] = {
  [KeyboardOffsetLotHigher] = pbl_i18n_noop("A Lot Higher"),
  [KeyboardOffsetHigher] = pbl_i18n_noop("Higher"),
  [KeyboardOffsetBitHigher] = pbl_i18n_noop("A Bit Higher"),
  [KeyboardOffsetNone] = pbl_i18n_noop("No Offset"),
  [KeyboardOffsetBitLower] = pbl_i18n_noop("A Bit Lower"),
  [KeyboardOffsetLower] = pbl_i18n_noop("Lower"),
  [KeyboardOffsetLotLower] = pbl_i18n_noop("A Lot Lower"),
};

static const char *prv_offset_get_choice(void) {
  return s_offset_labels[shell_prefs_get_keyboard_offset()];
}

static void prv_offset_select(OptionMenu *option_menu, int selection, void *context) {
  shell_prefs_set_keyboard_offset((KeyboardOffset)selection);
  app_window_stack_remove(&option_menu->window, true /* animated */);
}

static void prv_offset_menu_push(void) {
  const OptionMenuCallbacks callbacks = {
    .select = prv_offset_select,
  };
  /// Title of the list of keyboard offsets, short to fit a round screen
  settings_option_menu_push(pbl_i18n_noop("Vertical Offset"), OptionMenuContentType_SingleLine,
                            shell_prefs_get_keyboard_offset(), &callbacks, KeyboardOffsetCount,
                            true /* icons_enabled */, s_offset_labels, nullptr);
}
#endif

static const char *s_first_action_labels[FirstActionCount] = {
  [FirstActionInteract] = pbl_i18n_noop("Wake and Interact"),
  [FirstActionWake] = pbl_i18n_noop("Wake Only"),
  [FirstActionVibrate] = pbl_i18n_noop("Wake and Vibrate"),
};

static const char *prv_first_action_get_choice(void) {
  return s_first_action_labels[shell_prefs_get_first_action()];
}

static void prv_first_action_select(OptionMenu *option_menu, int selection, void *context) {
  shell_prefs_set_first_action((FirstAction)selection);
  app_window_stack_remove(&option_menu->window, true /* animated */);
}

static void prv_first_action_menu_push(void) {
  const OptionMenuCallbacks callbacks = {
    .select = prv_first_action_select,
  };
  /// Title of the list for the first action when asleep, short to fit a round screen
  settings_option_menu_push(pbl_i18n_noop("First Action"), OptionMenuContentType_SingleLine,
                            shell_prefs_get_first_action(), &callbacks, FirstActionCount,
                            true /* icons_enabled */, s_first_action_labels, nullptr);
}

//! Keep the features of a group together
static const Feature s_features[] = {
  {
    .group = GroupWake,
    /// Settings item: what the first button or touch does while the light is off
    .title = pbl_i18n_noop("First Action When Asleep"),
    .open = prv_first_action_menu_push,
    .get_choice = prv_first_action_get_choice,
  },
#ifdef CONFIG_SERVICE_WRIST_FLICK
  {
    .group = GroupWake,
    /// Settings item: a quick turn of the wrist closes a notification or silences a call
    .title = pbl_i18n_noop("Flick to Dismiss"),
    .get = shell_prefs_get_wrist_flick,
    .set = shell_prefs_set_wrist_flick,
    .is_paused = device_mode_is_low_power,
  },
#endif
#ifdef CONFIG_SERVICE_ACTIVITY
  {
    .group = GroupWake,
    /// Settings item: a screen shows how the user slept once they wake up
    .title = pbl_i18n_noop("Morning Screen"),
    .get = activity_prefs_morning_screen_is_enabled,
    .set = activity_prefs_morning_screen_set_enabled,
    .is_paused = device_mode_is_low_power,
  },
#endif
#ifdef CONFIG_SERVICE_COMPOSITOR_RING
  {
    .group = GroupScreen,
    /// Settings item: a colored line around the screen shows if the watch charges, is asleep, etc.
    .title = pbl_i18n_noop("Status Ring"),
    .get = shell_prefs_get_status_ring,
    .set = shell_prefs_set_status_ring,
  },
  {
    .group = GroupScreen,
    /// Settings item: the line around the screen glows while the watch is asleep
    .title = pbl_i18n_noop("Ring Glow When Asleep"),
    .get = shell_prefs_get_ring_glow_asleep,
    .set = shell_prefs_set_ring_glow_asleep,
    .is_visible = shell_prefs_get_status_ring,
  },
  {
    .group = GroupScreen,
    /// Settings item: the line around the screen glows while the watch is full on the charger
    .title = pbl_i18n_noop("Ring Glow When Full"),
    .get = shell_prefs_get_ring_glow_full,
    .set = shell_prefs_set_ring_glow_full,
    .is_visible = shell_prefs_get_status_ring,
  },
#endif
#ifdef CONFIG_SERVICE_TICK_TIMER_IDLE
  {
    .group = GroupScreen,
    /// Settings item: how often a watchface with seconds refreshes while nobody looks at it
    .title = pbl_i18n_noop("Idle Watchface Refresh"),
    .open = prv_idle_menu_push,
    .get_choice = prv_idle_get_choice,
  },
#endif
#ifdef CONFIG_BACKLIGHT
  {
    .group = GroupScreen,
    .title = pbl_i18n_noop("Finer Brightness"),
    .get = backlight_has_fine_levels,
    .set = backlight_set_fine_levels,
    .is_visible = prv_can_set_fine_levels,
  },
  {
    .group = GroupScreen,
    .title = pbl_i18n_noop("Low Brightness"),
    .get = backlight_has_low_levels,
    .set = backlight_set_low_levels,
    .is_visible = prv_can_set_low_levels,
  },
  {
    .group = GroupScreen,
    /// Settings item: the backlight fades between two levels, instead of changing at once
    .title = pbl_i18n_noop("Smooth Brightness"),
    .get = backlight_is_smooth,
    .set = backlight_set_smooth,
    .is_visible = backlight_is_enabled,
    .is_paused = device_mode_is_low_power,
  },
#endif
#ifdef CONFIG_TOUCH
  {
    .group = GroupKeyboard,
    /// Settings item: how far above or below the finger the keyboard takes a touch
    .title = pbl_i18n_noop("Keyboard Vertical Offset"),
    .open = prv_offset_menu_push,
    .get_choice = prv_offset_get_choice,
    .is_visible = touch_is_globally_enabled,
  },
  {
    .group = GroupKeyboard,
    /// Settings item: a box tells what a key of the keyboard did, or why it did nothing
    .title = pbl_i18n_noop("Keyboard Info Box"),
    .get = shell_prefs_get_keyboard_info,
    .set = shell_prefs_set_keyboard_info,
  },
#endif
  {
    .group = GroupFirmware,
    /// Settings item: a popup suggests to look for a new firmware every one or two weeks
    .title = pbl_i18n_noop("Update Reminder"),
    .get = shell_prefs_get_update_reminder,
    .set = shell_prefs_set_update_reminder,
  },
  {
    .group = GroupTests,
    /// Settings item: a page with all the colors that the screen can show
    .title = pbl_i18n_noop("Color Grid"),
    .open = settings_color_grid_push,
  },
#ifdef CONFIG_TOUCH
  {
    .group = GroupTests,
    .title = pbl_i18n_noop("Touch Test"),
    .open = settings_touch_test_push,
    .is_visible = touch_is_globally_enabled,
  },
#endif
};

static bool prv_is_visible(const Feature *feature) {
  return feature->is_visible == nullptr || feature->is_visible();
}

static const Feature *prv_get_feature(uint16_t row) {
  for (size_t i = 0; i < PBL_ARRAY_SIZE(s_features); i++) {
    if (prv_is_visible(&s_features[i]) && row-- == 0) {
      return &s_features[i];
    }
  }
  pbl_panic();
}

static uint16_t prv_num_rows_cb(SettingsCallbacks *context) {
  uint16_t rows = 0;
  for (size_t i = 0; i < PBL_ARRAY_SIZE(s_features); i++) {
    if (prv_is_visible(&s_features[i])) {
      rows++;
    }
  }
  return rows;
}

//! The title of a group, above its first visible row
static const char *prv_get_header_cb(SettingsCallbacks *context, uint16_t row) {
  const Group group = prv_get_feature(row)->group;
  return (row == 0 || prv_get_feature(row - 1)->group != group) ? s_group_titles[group] : nullptr;
}

static void prv_draw_row_cb(SettingsCallbacks *context, GContext *ctx, const Layer *cell_layer,
                            uint16_t row, bool selected) {
  const Feature *feature = prv_get_feature(row);
  if (feature->open != nullptr) {
    const char *choice = (feature->get_choice != nullptr) ? feature->get_choice() : nullptr;
    menu_cell_basic_draw(ctx, cell_layer, pbl_i18n_get(feature->title, context),
                         choice ? pbl_i18n_get(choice, context) : nullptr, nullptr);
    return;
  }
  const char *state = pbl_i18n_noop("On");
  if (!feature->get()) {
    state = pbl_i18n_noop("Off");
  } else if (feature->is_paused != nullptr && feature->is_paused()) {
    state = pbl_i18n_noop("Paused");
  }
  menu_cell_basic_draw(ctx, cell_layer, pbl_i18n_get(feature->title, context),
                       pbl_i18n_get(state, context), nullptr);
}

static void prv_select_click_cb(SettingsCallbacks *context, uint16_t row) {
  const Feature *feature = prv_get_feature(row);
  if (feature->open != nullptr) {
    feature->open();
    return;
  }
  feature->set(!feature->get());
  // Others may appear or disappear
  settings_menu_reload_data(SettingsMenuItemExperimental);
  settings_menu_mark_dirty(SettingsMenuItemExperimental);
}

static void prv_deinit_cb(SettingsCallbacks *context) {
  pbl_i18n_free_all(context);
  app_free(context);
}

static Window *prv_init(void) {
  SettingsCallbacks *callbacks = app_malloc_check(sizeof(*callbacks));
  *callbacks = (SettingsCallbacks){
    .deinit = prv_deinit_cb,
    .draw_row = prv_draw_row_cb,
    .select_click = prv_select_click_cb,
    .num_rows = prv_num_rows_cb,
    .get_header = prv_get_header_cb,
  };
  return settings_window_create(SettingsMenuItemExperimental, callbacks);
}

const SettingsModuleMetadata *settings_experimental_get_info(void) {
  static const SettingsModuleMetadata s_module_info = {
    /// Title of the page in Settings with features that are still being tried out
    .name = pbl_i18n_noop("Experimental"),
    .init = prv_init,
  };

  return &s_module_info;
}

#endif
