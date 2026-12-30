/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "dark_mode_menu.h"

#include <string.h>

#include <pebble/services/clock.h>
#include <pebble/shell/prefs.h>
#include <pebble/ui/ui.h>

static void prv_refresh_parent(DarkModeMenu *menu) {
  settings_menu_reload_data(menu->menu_item);
  settings_menu_mark_dirty(menu->menu_item);
}

static void prv_complete_schedule(TimeRangeSelectionWindowData *schedule_window, void *context) {
  DarkModeMenu *menu = context;
  DarkModeSchedule schedule = {
    .from_hour = schedule_window->from.hour,
    .from_minute = schedule_window->from.minute,
    .to_hour = schedule_window->to.hour,
    .to_minute = schedule_window->to.minute,
  };
  if (schedule.from_hour == schedule.to_hour && schedule.from_minute == schedule.to_minute) {
    if ((schedule.to_minute = (schedule.to_minute + 1) % 60) == 0) {
      schedule.to_hour = (schedule.to_hour + 1) % 24;
    }
  }
  shell_prefs_set_dark_mode_schedule(&schedule);
  prv_refresh_parent(menu);
  const bool animated = true;
  app_window_stack_remove(&schedule_window->window, animated);
}

void dark_mode_menu_init(DarkModeMenu *menu, SettingsMenuItem menu_item,
                         GColor (*get_highlight_color)(void)) {
  *menu = (DarkModeMenu){
    .menu_item = menu_item,
    .get_highlight_color = get_highlight_color,
  };
}

void dark_mode_menu_deinit(DarkModeMenu *menu) {
  time_range_selection_window_deinit(&menu->schedule_window);
}

void dark_mode_menu_schedule_push(DarkModeMenu *menu) {
  DarkModeSchedule schedule;
  shell_prefs_get_dark_mode_schedule(&schedule);
  TimeRangeSelectionWindowData *schedule_window = &menu->schedule_window;
  time_range_selection_window_init(schedule_window, menu->get_highlight_color(),
                                   prv_complete_schedule, menu);
  schedule_window->from.hour = schedule.from_hour;
  schedule_window->from.minute = schedule.from_minute;
  schedule_window->to.hour = schedule.to_hour;
  schedule_window->to.minute = schedule.to_minute;
  app_window_stack_push(&schedule_window->window, true);
}

void dark_mode_menu_format_schedule(char *buf, size_t buf_size) {
  DarkModeSchedule schedule;
  shell_prefs_get_dark_mode_schedule(&schedule);
  clock_format_time(buf, buf_size, schedule.from_hour, schedule.from_minute, true);
  strcat(buf, " - ");
  const size_t len = strlen(buf);
  clock_format_time(buf + len, buf_size - len, schedule.to_hour, schedule.to_minute, true);
}
