/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <string.h>

#include <pebble/applib/app_malloc.h>
#include <pebble/apps/system/dark_mode_hours.h>
#include <pebble/services/clock.h>
#include <pebble/shell/prefs.h>
#include <pebble/ui/app_window_stack.h>
#include <pebble/ui/time_range_selection_window.h>

typedef struct {
  TimeRangeSelectionWindowData window;
  DeviceMode mode;
} DarkModeHours;

static void prv_complete(TimeRangeSelectionWindowData *window, void *context) {
  const DarkModeHours *hours = context;
  DarkModeSchedule schedule = {
    .from_hour = window->from.hour,
    .from_minute = window->from.minute,
    .to_hour = window->to.hour,
    .to_minute = window->to.minute,
  };
  if (schedule.from_hour == schedule.to_hour && schedule.from_minute == schedule.to_minute) {
    // At least a minute
    if ((schedule.to_minute = (schedule.to_minute + 1) % 60) == 0) {
      schedule.to_hour = (schedule.to_hour + 1) % 24;
    }
  }
  device_mode_set_dark_mode_schedule(hours->mode, &schedule);
  app_window_stack_remove(&window->window, true /* animated */);
}

static void prv_unload(Window *window) {
  DarkModeHours *hours = window_get_user_data(window);
  time_range_selection_window_deinit(&hours->window);
  app_free(hours);
}

void dark_mode_hours_push(DeviceMode mode) {
  DarkModeHours *hours = app_zalloc_check(sizeof(*hours));
  hours->mode = mode;
  TimeRangeSelectionWindowData *data = &hours->window;
  time_range_selection_window_init(data, shell_prefs_get_theme_highlight_color(), prv_complete,
                                   hours);
  window_set_user_data(&data->window, hours);
  window_set_window_handlers(&data->window, &(WindowHandlers){.unload = prv_unload});

  DarkModeSchedule schedule;
  device_mode_get_dark_mode_schedule(mode, &schedule);
  data->from.hour = schedule.from_hour;
  data->from.minute = schedule.from_minute;
  data->to.hour = schedule.to_hour;
  data->to.minute = schedule.to_minute;
  app_window_stack_push(&data->window, true /* animated */);
}

void dark_mode_hours_format(DeviceMode mode, char *buf, size_t buf_size) {
  DarkModeSchedule schedule;
  device_mode_get_dark_mode_schedule(mode, &schedule);
  clock_format_time(buf, buf_size, schedule.from_hour, schedule.from_minute, true);
  strcat(buf, " - ");
  const size_t len = strlen(buf);
  clock_format_time(buf + len, buf_size - len, schedule.to_hour, schedule.to_minute, true);
}
