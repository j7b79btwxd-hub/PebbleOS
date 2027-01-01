/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "modes.h"

#include "mode_watchface_menu.h"
#include "window.h"

#include <stdio.h>

#include <pbl/i18n/i18n.h>
#include <pbl/kernel/fatal.h>
#include <pbl/util/size.h>
#include <pbl/util/string.h>

#include <pebble/applib/app_malloc.h>
#include <pebble/applib/ui/action_menu_window.h>
#include <pebble/apps/system/mode_settings.h>
#include <pebble/apps/system/settings/menu.h>
#include <pebble/graphics/ui/action_menu_window_private.h>
#include <pebble/graphics/ui/menu_layer.h>
#include <pebble/process_management/app_install_manager.h>
#include <pebble/services/alarms/alarm.h>
#include <pebble/services/clock.h>
#include <pebble/services/device_mode.h>
#include <pebble/services/notifications/do_not_disturb.h>
#include <pebble/shell/normal/watchface.h>
#include <pebble/shell/prefs.h>
#include <pebble/shell/system_theme.h>
#include <pebble/ui/app_window_stack.h>
#include <pebble/ui/day_picker.h>
#include <pebble/ui/time_range_selection_window.h>
#include <resource/resource_ids.auto.h>

typedef struct {
  SettingsCallbacks callbacks;
  DeviceMode mode;
} ModePageData;

typedef struct {
  SettingsCallbacks callbacks;
  DeviceMode mode;
  DoNotDisturbScheduleSlot slots[DND_NUM_SCHEDULE_SLOTS];
  unsigned int row_slots[DND_NUM_SCHEDULE_SLOTS];
  unsigned int num_slots;
  unsigned int selected_slot;
  DoNotDisturbScheduleSlot new_slot;
  bool adding;
  char *action_menu_text;
  TimeRangeSelectionWindowData schedule_window;
  bool schedule_window_initialized;
  ActionMenuConfig action_menu;
  GBitmap add_icon;
  uint32_t add_icon_resource_id;
  bool show_limit_reached_text;
} ScheduleData;

typedef enum {
  ModeItemSchedule,
  ModeItemCalendarAware,
  // Only for Sleep
  ModeItemAutoSleep,
  ModeItemAutoWake,
  ModeItemScreen,
  ModeItemNoise,
  ModeItemWatchface,
  ModeItemAutoDismiss,
  ModeItemCount,
} ModeItem;

static_assert((int)DoNotDisturbScheduleKindEveryday == (int)DayPickerKindEveryday);
static_assert((int)DoNotDisturbScheduleKindWeekdays == (int)DayPickerKindWeekdays);
static_assert((int)DoNotDisturbScheduleKindWeekends == (int)DayPickerKindWeekends);
static_assert((int)DoNotDisturbScheduleKindCustom == (int)DayPickerKindCustom);

static void prv_get_dnd_time(const DoNotDisturbSchedule *schedule, char *time_string,
                             const uint8_t len) {
  clock_format_time(time_string, len, schedule->from_hour, schedule->from_minute, true);
  strcat(time_string, " - ");
  uint8_t current_length = strnlen(time_string, len);
  char *buffer = time_string + current_length;
  clock_format_time(buffer, len - current_length, schedule->to_hour, schedule->to_minute, true);
}

static void prv_load_schedules(ScheduleData *data) {
  data->num_slots = 0;
  for (unsigned int i = 0; i < DND_NUM_SCHEDULE_SLOTS; i++) {
    device_mode_get_schedule_slot(data->mode, i, &data->slots[i]);
    if (data->slots[i].used) {
      data->row_slots[data->num_slots++] = i;
    }
  }
}

static void prv_reload_schedules(ScheduleData *data) {
  settings_menu_reload_data(SettingsMenuItemModes);
}

static DayPickerResult prv_get_day_picker_result(const DoNotDisturbScheduleSlot *slot) {
  DayPickerResult result = {
    .kind = (DayPickerKind)slot->kind,
  };
  const uint8_t days = do_not_disturb_schedule_slot_get_days(slot);
  for (int i = 0; i < PBL_DAY_PER_WEEK; i++) {
    result.custom_days[i] = days & (1 << i);
  }
  return result;
}

static void prv_set_slot_days(DoNotDisturbScheduleSlot *slot, const DayPickerResult *result) {
  slot->kind = result->kind;
  slot->days = 0;
  if (result->kind == DayPickerKindCustom) {
    for (int i = 0; i < PBL_DAY_PER_WEEK; i++) {
      if (result->custom_days[i]) {
        slot->days |= 1 << i;
      }
    }
  }
}

static void prv_day_picker_push(DayPickerResult initial, DayPickerCallback callback,
                                ScheduleData *data) {
  const DayPickerConfig config = {
    .initial = initial,
    .highlight_color = shell_prefs_get_theme_highlight_color(),
  };
  day_picker_push(config, callback, data);
}

///////////////////////////////
// DND Action Menu Window
///////////////////////////////

enum {
  DNDMenuItemDisable = 0,
  DNDMenuItemChangeSchedule,
  DNDMenuItemChangeDays,
  DNDMenuItemDelete,
  DNDMenuItem_Count
};

//! Read the selected slot again, as the phone may have changed it since the list was loaded
static bool prv_get_selected_slot(ScheduleData *data, DoNotDisturbScheduleSlot *slot) {
  device_mode_get_schedule_slot(data->mode, data->selected_slot, slot);
  return slot->used;
}

static void prv_toggle_scheduled_dnd(ActionMenu *action_menu, const ActionMenuItem *item,
                                     void *context) {
  ScheduleData *data = context;
  DoNotDisturbScheduleSlot slot;
  if (prv_get_selected_slot(data, &slot)) {
    slot.enabled = !slot.enabled;
    device_mode_set_schedule_slot(data->mode, data->selected_slot, &slot);
  }
  prv_reload_schedules(data);
}

static void prv_complete_schedule(TimeRangeSelectionWindowData *schedule_window, void *context) {
  ScheduleData *data = context;
  DoNotDisturbScheduleSlot slot = data->new_slot;
  if (!data->adding && !prv_get_selected_slot(data, &slot)) {
    prv_reload_schedules(data);
    window_stack_remove(&schedule_window->window, true /* animated */);
    return;
  }
  slot.enabled = true;
  slot.schedule = (DoNotDisturbSchedule){
    .from_hour = schedule_window->from.hour,
    .from_minute = schedule_window->from.minute,
    .to_hour = schedule_window->to.hour,
    .to_minute = schedule_window->to.minute,
  };

  DoNotDisturbSchedule *schedule = &slot.schedule;
  if (schedule->from_hour == schedule->to_hour && schedule->from_minute == schedule->to_minute) {
    if ((schedule->to_minute = (schedule->to_minute + 1) % 60) == 0) {
      schedule->to_hour = (schedule->to_hour + 1) % 24;
    }
  }

  if (data->adding) {
    device_mode_add_schedule_slot(data->mode, &slot);
  } else {
    device_mode_set_schedule_slot(data->mode, data->selected_slot, &slot);
  }
  prv_reload_schedules(data);

  const bool animated = true;
  window_stack_remove(&schedule_window->window, animated);
}

static void prv_time_range_select_window_push(const DoNotDisturbSchedule *schedule,
                                              ScheduleData *data) {
  TimeRangeSelectionWindowData *schedule_window = &data->schedule_window;
  if (data->schedule_window_initialized) {
    time_range_selection_window_deinit(schedule_window);
  }
  time_range_selection_window_init(schedule_window, GColorCobaltBlue, prv_complete_schedule, data);
  data->schedule_window_initialized = true;

  schedule_window->from.hour = schedule->from_hour;
  schedule_window->from.minute = schedule->from_minute;
  schedule_window->to.hour = schedule->to_hour;
  schedule_window->to.minute = schedule->to_minute;
  app_window_stack_push(&schedule_window->window, true);
}

static void prv_dnd_set_schedule(ActionMenu *action_menu, const ActionMenuItem *item,
                                 void *context) {
  ScheduleData *data = context;
  data->adding = false;
  prv_time_range_select_window_push(&data->slots[data->selected_slot].schedule, data);
}

static void prv_change_days_callback(DayPickerResult result, void *context) {
  ScheduleData *data = context;
  DoNotDisturbScheduleSlot slot;
  if (prv_get_selected_slot(data, &slot)) {
    prv_set_slot_days(&slot, &result);
    device_mode_set_schedule_slot(data->mode, data->selected_slot, &slot);
  }
  prv_reload_schedules(data);
}

static void prv_dnd_change_days(ActionMenu *action_menu, const ActionMenuItem *item,
                                void *context) {
  ScheduleData *data = context;
  prv_day_picker_push(prv_get_day_picker_result(&data->slots[data->selected_slot]),
                      prv_change_days_callback, data);
}

static void prv_dnd_delete_schedule(ActionMenu *action_menu, const ActionMenuItem *item,
                                    void *context) {
  ScheduleData *data = context;
  device_mode_delete_schedule_slot(data->mode, data->selected_slot);
  prv_reload_schedules(data);
}

static void prv_scheduled_dnd_menu_cleanup(ActionMenu *action_menu, const ActionMenuItem *item,
                                           void *context) {
  ActionMenuLevel *root_level = action_menu_get_root_level(action_menu);
  ScheduleData *data = context;
  app_free(data->action_menu_text);
  pbl_i18n_free_all(&data->action_menu);
  app_free(root_level);
}

static void prv_scheduled_dnd_menu_push(ScheduleData *data) {
  const DoNotDisturbScheduleSlot *slot = &data->slots[data->selected_slot];
  data->action_menu = (ActionMenuConfig){
    .context = data,
    .colors.background = shell_prefs_get_theme_highlight_color(),
    .did_close = prv_scheduled_dnd_menu_cleanup,
  };

  ActionMenuLevel *level =
      app_malloc_check(sizeof(ActionMenuLevel) + DNDMenuItem_Count * sizeof(ActionMenuItem));
  *level = (ActionMenuLevel){
    .num_items = DNDMenuItem_Count,
    .display_mode = ActionMenuLevelDisplayModeWide,
  };
  const int text_max_size = 30;
  char time_text[24];
  // Label, " (", time and ")"
  const size_t buffer_size = text_max_size + 2 + sizeof(time_text) + 1;
  data->action_menu_text = app_malloc_check(buffer_size);
  if (slot->enabled) {
    snprintf(data->action_menu_text, buffer_size, "%.*s", text_max_size,
             pbl_i18n_get("Disable", &data->action_menu));
  } else {
    prv_get_dnd_time(&slot->schedule, time_text, sizeof(time_text));
    snprintf(data->action_menu_text, buffer_size, "%.*s (%s)", text_max_size,
             pbl_i18n_get("Enable", &data->action_menu), time_text);
  }

  level->items[DNDMenuItemDisable] = (ActionMenuItem){
    .label = data->action_menu_text,
    .perform_action = prv_toggle_scheduled_dnd,
  };

  level->items[DNDMenuItemChangeSchedule] = (ActionMenuItem){
    .label = pbl_i18n_get("Change Schedule", &data->action_menu),
    .perform_action = prv_dnd_set_schedule,
  };

  level->items[DNDMenuItemChangeDays] = (ActionMenuItem){
    .label = pbl_i18n_get("Change Days", &data->action_menu),
    .perform_action = prv_dnd_change_days,
  };

  level->items[DNDMenuItemDelete] = (ActionMenuItem){
    .label = pbl_i18n_get("Delete", &data->action_menu),
    .perform_action = prv_dnd_delete_schedule,
  };

  data->action_menu.root_level = level;
  app_action_menu_open(&data->action_menu);
}

///////////////////////////////
// Schedule sub-menu
///////////////////////////////

static void prv_add_day_picker_callback(DayPickerResult result, void *context) {
  ScheduleData *data = context;
  data->new_slot = (DoNotDisturbScheduleSlot){
    .schedule = {
      .from_hour = 22,
      .to_hour = 7,
    },
  };
  prv_set_slot_days(&data->new_slot, &result);
  data->adding = true;
  prv_time_range_select_window_push(&data->new_slot.schedule, data);
}

static void prv_schedule_deinit_cb(SettingsCallbacks *context) {
  ScheduleData *data = (ScheduleData *)context;
  if (data->schedule_window_initialized) {
    time_range_selection_window_deinit(&data->schedule_window);
  }
  gbitmap_deinit(&data->add_icon);
  pbl_i18n_free_all(data);
  app_free(data);
}

static void prv_draw_add_schedule_row(ScheduleData *data, GContext *ctx, const Layer *cell_layer) {
  GRect box;
  uint32_t new_bitmap_resource = RESOURCE_ID_PLUS_ICON_BLACK;

  if (data->num_slots == DND_NUM_SCHEDULE_SLOTS) {
    if (menu_cell_layer_is_highlighted(cell_layer)) {
      if (data->show_limit_reached_text) {
        const GFont font = system_theme_get_font(TextStyleFont_MenuCellSubtitle);

        box = GRect(0, 0, cell_layer->bounds.size.w, fonts_get_font_height(font));

        const char *text = pbl_i18n_get("Limit reached.", data);
        box.size = graphics_text_layout_get_max_used_size(
            ctx, text, font, box, GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);
        grect_align(&box, &cell_layer->bounds, GAlignCenter, true /* clip */);
        box.origin.y -= fonts_get_font_cap_offset(font);

        graphics_draw_text(ctx, text, font, box, GTextOverflowModeFill, GTextAlignmentCenter,
                           nullptr);
        return;
      }
      new_bitmap_resource = RESOURCE_ID_PLUS_ICON_DOTTED;
    } else {
      graphics_context_set_tint_color(ctx, GColorLightGray);
    }
  }

  if (new_bitmap_resource != data->add_icon_resource_id) {
    data->add_icon_resource_id = new_bitmap_resource;
    gbitmap_deinit(&data->add_icon);
    gbitmap_init_with_resource(&data->add_icon, data->add_icon_resource_id);
  }

  box.origin = GPoint((cell_layer->bounds.size.w - data->add_icon.bounds.size.w) / 2,
                      (cell_layer->bounds.size.h - data->add_icon.bounds.size.h) / 2);
  box.size = data->add_icon.bounds.size;
  graphics_context_set_compositing_mode(ctx, GCompOpTint);
  graphics_draw_bitmap_in_rect(ctx, &data->add_icon, &box);
}

static void prv_schedule_draw_row_cb(SettingsCallbacks *context, GContext *ctx,
                                     const Layer *cell_layer, uint16_t row, bool selected) {
  ScheduleData *data = (ScheduleData *)context;
  if (row == 0) {
    prv_draw_add_schedule_row(data, ctx, cell_layer);
    return;
  }

  const DoNotDisturbScheduleSlot *slot = &data->slots[data->row_slots[row - 1]];
  char time_text[32];
  prv_get_dnd_time(&slot->schedule, time_text, sizeof(time_text));
  char day_text[32] = {};
  MenuCellLayerConfig config = {
    .title = time_text,
    .value = slot->enabled ? pbl_i18n_get("ON", data) : pbl_i18n_get("OFF", data),
    .horizontal_inset = PBL_IF_ROUND_ELSE(-6, 0),
    .overflow_mode = GTextOverflowModeTrailingEllipsis,
  };
  if (slot->kind == DoNotDisturbScheduleKindCustom) {
    DayPickerResult days = prv_get_day_picker_result(slot);
    alarm_get_string_for_custom(days.custom_days, day_text);
    config.subtitle = day_text;
  } else {
    config.subtitle = pbl_i18n_get(day_picker_kind_get_string((DayPickerKind)slot->kind), data);
  }
  menu_cell_layer_draw(ctx, cell_layer, &config);
}

static void prv_schedule_select_click_cb(SettingsCallbacks *context, uint16_t row) {
  ScheduleData *data = (ScheduleData *)context;

  if (row == 0) {
    if (data->num_slots == DND_NUM_SCHEDULE_SLOTS) {
      data->show_limit_reached_text = true;
    } else {
      prv_day_picker_push((DayPickerResult){.kind = DayPickerKindEveryday},
                          prv_add_day_picker_callback, data);
    }
  } else {
    data->selected_slot = data->row_slots[row - 1];
    prv_scheduled_dnd_menu_push(data);
  }
  settings_menu_reload_data(SettingsMenuItemModes);
}

static void prv_schedule_selection_changed_cb(SettingsCallbacks *context, uint16_t new_row,
                                              uint16_t old_row) {
  ScheduleData *data = (ScheduleData *)context;
  if (old_row == 0) {
    data->show_limit_reached_text = false;
  }
}

static uint16_t prv_schedule_num_rows_cb(SettingsCallbacks *context) {
  ScheduleData *data = (ScheduleData *)context;
  // Every reload passes here, including the one for a pref synced by the phone
  prv_load_schedules(data);
  return 1 + data->num_slots;
}

static void prv_schedule_submenu_push(DeviceMode mode) {
  ScheduleData *data = app_zalloc_check(sizeof(*data));
  data->mode = mode;

  data->callbacks = (SettingsCallbacks){
    .deinit = prv_schedule_deinit_cb,
    .draw_row = prv_schedule_draw_row_cb,
    .select_click = prv_schedule_select_click_cb,
    .selection_changed = prv_schedule_selection_changed_cb,
    .num_rows = prv_schedule_num_rows_cb,
  };

  Window *window = settings_window_create_with_title(SettingsMenuItemModes,
                                                     pbl_i18n_noop("Schedule"), &data->callbacks);
  prv_load_schedules(data);
  app_window_stack_push(window, true /* animated */);
}

///////////////////////////////
// The page of a mode
///////////////////////////////

#ifdef CONFIG_SERVICE_ACTIVITY
#define HAS_SLEEP_ITEMS(mode) ((mode) == DeviceModeSleep)
#else
#define HAS_SLEEP_ITEMS(mode) false
#endif
#define NUM_SLEEP_ITEMS (ModeItemScreen - ModeItemAutoSleep)

static ModeItem prv_page_get_item(const SettingsCallbacks *context, uint16_t row) {
  const DeviceMode mode = ((const ModePageData *)context)->mode;
  const bool skip = row >= ModeItemAutoSleep && !HAS_SLEEP_ITEMS(mode);
  return (ModeItem)(skip ? row + NUM_SLEEP_ITEMS : row);
}

//! @return False if the item is not a switch
static bool prv_page_get_switch(DeviceMode mode, ModeItem item, bool *on) {
  switch (item) {
    case ModeItemCalendarAware:
      *on = device_mode_is_calendar_aware(mode);
      return true;
    case ModeItemAutoSleep:
      *on = device_mode_is_auto_sleep_enabled();
      return true;
    case ModeItemAutoWake:
      *on = device_mode_is_auto_wake_enabled();
      return true;
    case ModeItemAutoDismiss:
      *on = device_mode_get_setting(mode, ModeSettingAutoDismiss);
      return true;
    default:
      return false;
  }
}

static void prv_page_deinit_cb(SettingsCallbacks *context) {
  pbl_i18n_free_all(context);
  app_free(context);
}

static void prv_page_draw_row_cb(SettingsCallbacks *context, GContext *ctx, const Layer *cell_layer,
                                 uint16_t row, bool selected) {
  const ModePageData *data = (ModePageData *)context;
  static const char *const s_titles[ModeItemCount] = {
    [ModeItemSchedule] = pbl_i18n_noop("Schedule"),
    [ModeItemCalendarAware] = pbl_i18n_noop("Calendar Aware"),
    [ModeItemAutoSleep] = pbl_i18n_noop("When Asleep"),
    [ModeItemAutoWake] = pbl_i18n_noop("When Awake"),
    [ModeItemScreen] = pbl_i18n_noop("Screen"),
    [ModeItemNoise] = pbl_i18n_noop("Noise"),
    [ModeItemWatchface] = pbl_i18n_noop("Watchface"),
    [ModeItemAutoDismiss] = pbl_i18n_noop("Auto Dismiss"),
  };
  const ModeItem item = prv_page_get_item(context, row);
  const char *subtitle = nullptr;
  AppInstallEntry watchface;
  bool on;
  if (prv_page_get_switch(data->mode, item, &on)) {
    subtitle = on ? pbl_i18n_get("On", data) : pbl_i18n_get("Off", data);
  } else if (item == ModeItemWatchface) {
    const AppInstallId id = watchface_get_for_mode(data->mode);
    if (id == INSTALL_ID_INVALID) {
      subtitle = pbl_i18n_get(MODE_WATCHFACE_SAME, data);
    } else if (app_install_get_entry_for_install_id(id, &watchface)) {
      subtitle = watchface.name;
    }
  }
  menu_cell_basic_draw(ctx, cell_layer, pbl_i18n_get(s_titles[item], data), subtitle, nullptr);
}

static void prv_page_select_click_cb(SettingsCallbacks *context, uint16_t row) {
  const DeviceMode mode = ((ModePageData *)context)->mode;
  switch (prv_page_get_item(context, row)) {
    case ModeItemSchedule:
      prv_schedule_submenu_push(mode);
      break;
    case ModeItemCalendarAware:
      device_mode_set_calendar_aware(mode, !device_mode_is_calendar_aware(mode));
      break;
    case ModeItemAutoSleep:
      device_mode_set_auto_sleep_enabled(!device_mode_is_auto_sleep_enabled());
      break;
    case ModeItemAutoWake:
      device_mode_set_auto_wake_enabled(!device_mode_is_auto_wake_enabled());
      break;
    case ModeItemScreen:
      mode_settings_push_screen(mode, false /* has_advanced */);
      break;
    case ModeItemNoise:
      mode_settings_push_noise(mode, false /* has_advanced */);
      break;
    case ModeItemWatchface:
      mode_watchface_menu_push(mode);
      break;
    case ModeItemAutoDismiss:
      device_mode_set_setting(mode, ModeSettingAutoDismiss,
                              !device_mode_get_setting(mode, ModeSettingAutoDismiss));
      break;
    default:
      pbl_panic();
  }
  settings_menu_reload_data(SettingsMenuItemModes);
}

static const char *prv_page_get_header_cb(SettingsCallbacks *context, uint16_t row) {
  switch (prv_page_get_item(context, row)) {
    case ModeItemSchedule:
      return pbl_i18n_noop("Turn on");
    case ModeItemAutoWake:
      return pbl_i18n_noop("Turn off");
    case ModeItemScreen:
      return pbl_i18n_noop("While it is on");
    default:
      return nullptr;
  }
}

static uint16_t prv_page_num_rows_cb(SettingsCallbacks *context) {
  const DeviceMode mode = ((ModePageData *)context)->mode;
  return HAS_SLEEP_ITEMS(mode) ? ModeItemCount : ModeItemCount - NUM_SLEEP_ITEMS;
}

void settings_modes_push_page(DeviceMode mode) {
  ModePageData *data = app_zalloc_check(sizeof(*data));
  data->mode = mode;
  data->callbacks = (SettingsCallbacks){
    .deinit = prv_page_deinit_cb,
    .draw_row = prv_page_draw_row_cb,
    .select_click = prv_page_select_click_cb,
    .num_rows = prv_page_num_rows_cb,
    .get_header = prv_page_get_header_cb,
  };
  app_window_stack_push(
      settings_window_create_with_title(SettingsMenuItemModes, mode_settings_get_mode_name(mode),
                                        &data->callbacks),
      true /* animated */);
}

///////////////////////////////
// The list of modes
///////////////////////////////

static void prv_draw_row_cb(SettingsCallbacks *context, GContext *ctx, const Layer *cell_layer,
                            uint16_t row, bool selected) {
  const DeviceMode mode = (DeviceMode)row;
  menu_cell_basic_draw(ctx, cell_layer, pbl_i18n_get(mode_settings_get_mode_name(mode), context),
                       (device_mode_get() == mode) ? pbl_i18n_get("On", context) : nullptr,
                       nullptr);
}

static void prv_select_click_cb(SettingsCallbacks *context, uint16_t row) {
  settings_modes_push_page((DeviceMode)row);
}

static uint16_t prv_num_rows_cb(SettingsCallbacks *context) {
  return DeviceModeCount;
}

static Window *prv_init(void) {
  SettingsCallbacks *callbacks = app_zalloc_check(sizeof(*callbacks));
  *callbacks = (SettingsCallbacks){
    .deinit = prv_page_deinit_cb,
    .draw_row = prv_draw_row_cb,
    .select_click = prv_select_click_cb,
    .num_rows = prv_num_rows_cb,
  };
  return settings_window_create(SettingsMenuItemModes, callbacks);
}

const SettingsModuleMetadata *settings_modes_get_info(void) {
  static const SettingsModuleMetadata s_module_info = {
    /// Settings page with the Normal, Quiet, Theater and Sleep modes
    .name = pbl_i18n_noop("Modes"),
    .init = prv_init,
  };

  return &s_module_info;
}
