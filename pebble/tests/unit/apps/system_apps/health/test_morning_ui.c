/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "apps/common/popups/morning_ui.c"
#include "fake_pfs.h"
#include "test_health_app_includes.h"

#include <pbl/util/units.h>

#include <pebble/applib/graphics/context.h>
#include <pebble/applib/graphics/framebuffer.h>

// Setup and Teardown
////////////////////////////////////

static GTextContext s_ctx;
static FrameBuffer s_fb;

GContext *graphics_context_get_current_context(void) {
  return &s_ctx.gcontext;
}

PBL_TEST_SETUP(morning_ui) {
  // Setup graphics context
  framebuffer_init(&s_fb, &(GSize){PBL_DISPLAY_WIDTH, PBL_DISPLAY_HEIGHT});
  framebuffer_clear(&s_fb);
  graphics_text_context_init(&s_ctx, &s_fb, GContextInitializationMode_App);
  s_app_state_get_graphics_context = &s_ctx.gcontext;

  // Setup resources
  fake_spi_flash_init(0 /* offset */, 0x1000000 /* length */);
  fake_pfs_mount();
  pbl_fs_format("/");
  load_resource_fixture_in_flash(RESOURCES_FIXTURE_PATH, SYSTEM_RESOURCES_FIXTURE_NAME,
                                 false /* is_next */);
  resource_init();

  // Setup content indicator
  ContentIndicatorsBuffer *buffer = content_indicator_get_current_buffer();
  content_indicator_init_buffer(buffer);
}

PBL_TEST_TEARDOWN(morning_ui) {
}

// Tests
//////////////////////

static AppLaunchEventConfig s_launch;
static bool s_resumed;
static bool s_auto_sleep = true;
static DeviceMode s_mode;

bool device_mode_is_auto_sleep_enabled(void) {
  return s_auto_sleep;
}

void device_mode_set(DeviceMode mode) {
  s_mode = mode;
}

bool launcher_popups_are_blocked(void) {
  return false;
}

void modal_window_push(Window *window, ModalPriority priority, bool animated) {
  window_set_on_screen(window, true, true);
}

void app_manager_put_launch_app_event(const AppLaunchEventConfig *config) {
  s_launch = *config;
}

static bool s_locked;
static const PebbleProcessMd *s_launched_md;
static bool s_hidden;

bool lock_service_is_locked(void) {
  return s_locked;
}

const PebbleProcessMd *app_manager_get_current_app_md(void) {
  return nullptr;
}

void app_manager_put_launch_system_app(const PebbleProcessMd *md) {
  s_launched_md = md;
}

void modal_manager_set_hidden(ModalPriority priority, bool hidden) {
  s_hidden = hidden;
}

static WeatherLocationForecast *s_forecast;

WeatherLocationForecast *weather_service_create_default_forecast(void) {
  return s_forecast;
}

void activity_resume_sleep(void) {
  s_resumed = true;
}

bool window_stack_remove(Window *window, bool animated) {
  prv_unload(window);
  return true;
}

// Two sleep sessions with a spell awake between them, each with a restful stretch
static void prv_show_night(int start_hour) {
  const time_t start = 1700006400 + (start_hour * PBL_SEC_PER_HOUR);
  const struct {
    ActivitySessionType type;
    int start_min;
    int length_min;
  } sessions[] = {
    {ActivitySessionType_Sleep, 0, 247},
    {ActivitySessionType_RestfulSleep, 37, 55},
    {ActivitySessionType_Sleep, 259, 203},
    {ActivitySessionType_RestfulSleep, 307, 45},
  };
  SleepSummary *summary = pbl_zalloc_check(sizeof(*summary));
  *summary = (SleepSummary){
    .start_utc = start,
    .end_utc = start + 462 * PBL_SEC_PER_MIN,
    .total_min = 450,
    .num_sessions = PBL_ARRAY_SIZE(sessions),
  };
  for (size_t i = 0; i < PBL_ARRAY_SIZE(sessions); i++) {
    summary->sessions[i] = (ActivitySession){
      .type = sessions[i].type,
      .start_utc = start + sessions[i].start_min * PBL_SEC_PER_MIN,
      .length_min = sessions[i].length_min,
    };
  }
  prv_show(summary);
}

PBL_TEST(morning_ui, render) {
  prv_show_night(23);
  window_render(&s_data->window, &s_ctx.gcontext);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
  prv_hide(nullptr);
  pbl_test_assert(!s_data);
}

PBL_TEST(morning_ui, render_evening) {
  prv_show_night(12);
  window_render(&s_data->window, &s_ctx.gcontext);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
  prv_hide(nullptr);
}

PBL_TEST(morning_ui, title) {
  static const struct {
    int start_hour;
    const char *title;
  } cases[] = {
    // The night lasts 7 h 42 min
    {23, "Good morning"}, {5, "Good afternoon"}, {12, "Good evening"},
    {15, "Good night"},   {18, "Good night"},
  };
  for (size_t i = 0; i < PBL_ARRAY_SIZE(cases); i++) {
    prv_show_night(cases[i].start_hour);
    pbl_test_assert_str_eq(prv_get_title(), cases[i].title);
    prv_hide(nullptr);
  }
}

PBL_TEST(morning_ui, weather) {
  const time_t today = 1700006400 + PBL_SEC_PER_DAY;
  fake_rtc_init(0, today + 7 * PBL_SEC_PER_HOUR);
  WeatherLocationForecast forecast = {
    .time_updated_utc = today,
    .today_weather_type = WeatherType_PartlyCloudy,
    .today_low = -12,
    .today_high = 21,
    .tomorrow_weather_type = WeatherType_Unknown,
  };
  s_forecast = &forecast;
  prv_show_night(23);
  window_render(&s_data->window, &s_ctx.gcontext);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
  prv_hide(nullptr);

  // Updated yesterday, so today is its tomorrow, which has no known weather
  forecast.time_updated_utc = today - 1;
  prv_show_night(23);
  pbl_test_assert(!s_data->weather_icon);
  prv_hide(nullptr);

  forecast.tomorrow_weather_type = WeatherType_LightRain;
  forecast.tomorrow_low = 5;
  forecast.tomorrow_high = 9;
  prv_show_night(23);
  pbl_test_assert(s_data->weather_icon);
  pbl_test_assert_eq(s_data->temp_low, 5);
  pbl_test_assert_eq(s_data->temp_high, 9);
  prv_hide(nullptr);
  s_forecast = nullptr;
}

PBL_TEST(morning_ui, weather_evening) {
  const time_t today = 1700006400;
  fake_rtc_init(0, today + 20 * PBL_SEC_PER_HOUR);
  WeatherLocationForecast forecast = {
    .time_updated_utc = today,
    .today_weather_type = WeatherType_LightRain,
    .today_low = 5,
    .today_high = 9,
  };
  s_forecast = &forecast;
  prv_show_night(12);
  window_render(&s_data->window, &s_ctx.gcontext);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
  prv_hide(nullptr);
  s_forecast = nullptr;
}

PBL_TEST(morning_ui, locked) {
  s_locked = true;
  prv_show_night(23);
  window_render(&s_data->window, &s_ctx.gcontext);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));

  // Health asks for the passcode, and the screen stays for later
  s_launch = (AppLaunchEventConfig){};
  const GRect rect = prv_button_rect(&s_data->layer.bounds, ButtonHealth);
  prv_tap(grect_center_point(&rect), nullptr);
  pbl_test_assert(s_launched_md == lock_app_get_app_info());
  pbl_test_assert(s_hidden);
  pbl_test_assert(s_data);
  pbl_test_assert_eq((uintptr_t)s_launch.common.args, 0);

  // Now it opens Health
  s_locked = false;
  prv_click_select(nullptr, nullptr);
  pbl_test_assert_eq((uintptr_t)s_launch.common.args, HealthCardType_Sleep);
  pbl_test_assert(!s_data);
}

PBL_TEST(morning_ui, buttons) {
  prv_show_night(23);
  prv_click_select(nullptr, nullptr);
  pbl_test_assert_eq((uintptr_t)s_launch.common.args, HealthCardType_Sleep);
  pbl_test_assert(!s_resumed);
  pbl_test_assert(!s_data);

  prv_show_night(23);
  prv_click_move(nullptr, nullptr);
  prv_click_select(nullptr, nullptr);
  pbl_test_assert(s_resumed);
  pbl_test_assert(!s_data);
  pbl_test_assert_eq(s_mode, DeviceModeNormal);

  // Sleep mode comes back even if it does not follow the sleep
  s_auto_sleep = false;
  prv_show_night(23);
  prv_press(ButtonInBed);
  pbl_test_assert_eq(s_mode, DeviceModeSleep);
}
