/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <stdio.h>

#include <pbl/i18n/i18n.h>
#include <pbl/kernel/malloc.h>
#include <pbl/util/math.h>
#include <pbl/util/trig.h>
#include <pbl/util/units.h>

#include <pebble/applib/graphics/fonts.h>
#include <pebble/apps/system/lock_app.h>
#include <pebble/core/event_loop.h>
#include <pebble/graphics/ui/window_stack.h>
#include <pebble/popups/morning_ui.h>
#include <pebble/process_management/app_install_manager.h>
#include <pebble/process_management/app_manager.h>
#include <pebble/services/device_mode.h>
#include <pebble/services/lock.h>
#include <pebble/services/time.h>
#include <pebble/services/timeline/health_layout.h>
#include <pebble/services/timeline/timeline.h>
#include <pebble/services/timeline/timeline_resources.h>
#include <pebble/services/weather/weather_service.h>
#include <pebble/services/weather/weather_types.h>
#include <pebble/shell/prefs.h>
#include <pebble/ui/kino/reel.h>
#include <pebble/ui/kino/reel_tint.h>
#include <pebble/ui/modals/modal_manager.h>
#include <pebble/ui/sleep_chart.h>
#include <pebble/ui/tap_area.h>

#ifdef SLEEP_CHART_LARGE
//! Of the sky, down to the horizon
#define SKY_H       PBL_IF_ROUND_ELSE(52, 42)
#define TITLE_FONT  FONT_KEY_GOTHIC_28_BOLD
#define TITLE_H     30
#define TITLE_DY    4
#define TIMES_DY    4
#define TEXT_FONT   FONT_KEY_GOTHIC_18_BOLD
#define TIMES_FONT  FONT_KEY_GOTHIC_18
#define TEXT_H      20
#define LOCKED_FONT FONT_KEY_GOTHIC_24_BOLD
#define LOCKED_H    28
#define CHART_H     60
#define BUTTON_FONT FONT_KEY_GOTHIC_18_BOLD
#define BUTTON_H    34
#define BUTTON_DY   5
#define GAP         6
#define SUN_R       PBL_IF_ROUND_ELSE(22, 20)
#define SUN_RAY     PBL_IF_ROUND_ELSE(8, 7)
#define MOON_R      PBL_IF_ROUND_ELSE(17, 16)
/// Button for a user who did not get up yet
#define IN_BED_LABEL pbl_i18n_noop("Still in bed")
#else
#define SKY_H        31
#define TITLE_FONT   FONT_KEY_GOTHIC_18_BOLD
#define TITLE_H      20
#define TITLE_DY     2
#define TIMES_DY     2
#define TEXT_FONT    FONT_KEY_GOTHIC_14_BOLD
#define TIMES_FONT   FONT_KEY_GOTHIC_14
#define TEXT_H       16
#define LOCKED_FONT  FONT_KEY_GOTHIC_18_BOLD
#define LOCKED_H     22
#define CHART_H      48
#define BUTTON_FONT  FONT_KEY_GOTHIC_14_BOLD
#define BUTTON_H     26
#define BUTTON_DY    3
#define GAP          4
#define SUN_R        15
#define SUN_RAY      5
#define MOON_R       12
#define IN_BED_LABEL pbl_i18n_noop("In bed")
#endif
#define MARGIN 8
#define CORNER 4
//! From the sun to its rays
#define SUN_GAP 4
//! Below the content, where a round display is too narrow for text
#define BOTTOM_H PBL_IF_ROUND_ELSE(12, 0)

#define DAY_SKY_COLOR   PBL_IF_COLOR_ELSE(GColorPictonBlue, GColorWhite)
#define NIGHT_SKY_COLOR PBL_IF_COLOR_ELSE(GColorCobaltBlue, GColorWhite)

#define MORNING_START_HOUR   4
#define AFTERNOON_START_HOUR 12
#define EVENING_START_HOUR   18
#define NIGHT_START_HOUR     22

typedef enum {
  ButtonInBed,
  ButtonHealth, //!< asks for the passcode while the watch is locked
  ButtonCount,
} Button;

typedef struct {
  Window window;
  Layer layer;
  TapArea tap_area;
  SleepSummary *summary;
  Button focus;
  KinoReel *weather_icon; //!< nullptr if there is no recent forecast
  int temp_low;
  int temp_high;
} MorningData;

// Only used on KernelMain
static MorningData *s_data;

/////////////////////
// Layout

//! @return A row centered on the display, as wide as the display is over its height
static GRect prv_row(const GRect *bounds, int16_t y, int16_t h) {
#if PBL_ROUND
  const int32_t r = bounds->size.w / 2;
  const int32_t far_dy = PBL_MAX(PBL_ABS(y - r), PBL_ABS(y + h - r));
  const int16_t half_w =
      PBL_MIN(integer_sqrt(PBL_MAX(r * r - far_dy * far_dy, 0)) - MARGIN, r - 3 * MARGIN);
  return GRect(r - half_w, y, 2 * half_w, h);
#else
  return GRect(MARGIN, y, bounds->size.w - 2 * MARGIN, h);
#endif
}

typedef struct {
  int16_t title_y;
  int16_t chart_y;
  int16_t times_y;
  int16_t buttons_y;
  int16_t duration_y;
} MorningLayout;

//! Spread the content evenly under the sky
static MorningLayout prv_get_layout(const GRect *bounds) {
  if (lock_service_is_locked()) {
    // Only the duration, over a column of buttons
    const int16_t space =
        (bounds->size.h - (SKY_H + TITLE_H + LOCKED_H + 2 * BUTTON_H + GAP + BOTTOM_H)) / 4;
    MorningLayout layout = {.title_y = SKY_H + space};
    layout.duration_y = layout.title_y + TITLE_H + space;
    layout.buttons_y = layout.duration_y + LOCKED_H + space;
    return layout;
  }
  const int16_t gap =
      (bounds->size.h - (SKY_H + TITLE_H + CHART_H + TEXT_H + BUTTON_H + TEXT_H + BOTTOM_H)) / 5;
  MorningLayout layout;
  layout.title_y = SKY_H + gap / 2;
  layout.chart_y = layout.title_y + TITLE_H + gap;
  layout.times_y = layout.chart_y + CHART_H + gap;
  layout.buttons_y = layout.times_y + TEXT_H + gap;
  layout.duration_y = layout.buttons_y + BUTTON_H + gap;
  return layout;
}

static GRect prv_button_rect(const GRect *bounds, Button button) {
  if (lock_service_is_locked()) {
    const int16_t y = prv_get_layout(bounds).buttons_y;
    return prv_row(bounds, (button == ButtonHealth) ? y : y + BUTTON_H + GAP, BUTTON_H);
  }
  const GRect row = prv_row(bounds, prv_get_layout(bounds).buttons_y, BUTTON_H);
  const int16_t w = (row.size.w - GAP) / ButtonCount;
  return GRect(row.origin.x + button * (w + GAP), row.origin.y, w, BUTTON_H);
}

/////////////////////
// Drawing

static int32_t prv_second_of_day(time_t utc) {
  return time_util_get_minute_of_day(utc) * PBL_SEC_PER_MIN;
}

static int prv_get_hour(void) {
  return time_util_get_minute_of_day(s_data->summary->end_utc) / PBL_MIN_PER_HOUR;
}

static bool prv_is_day(void) {
  const int hour = prv_get_hour();
  return hour >= MORNING_START_HOUR && hour < EVENING_START_HOUR;
}

static const char *prv_get_title(void) {
  const int hour = prv_get_hour();
  if (hour < MORNING_START_HOUR || hour >= NIGHT_START_HOUR) {
    /// Title of the screen shown when a sleep ends during the night
    return pbl_i18n_noop("Good night");
  } else if (hour < AFTERNOON_START_HOUR) {
    /// Title of the screen shown when a sleep ends in the morning
    return pbl_i18n_noop("Good morning");
  } else if (hour < EVENING_START_HOUR) {
    /// Title of the screen shown when a sleep ends in the afternoon
    return pbl_i18n_noop("Good afternoon");
  }
  /// Title of the screen shown when a sleep ends in the evening
  return pbl_i18n_noop("Good evening");
}

static void prv_draw_text(GContext *ctx, const char *text, const char *font, GRect rect) {
  graphics_draw_text(ctx, text, fonts_get_system_font(font), rect,
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr);
}

//! Draw a crescent
static void prv_draw_moon(GContext *ctx, GPoint center) {
  graphics_context_set_fill_color(ctx, PBL_IF_COLOR_ELSE(GColorPastelYellow, GColorBlack));
  graphics_fill_circle(ctx, center, MOON_R);
  graphics_context_set_fill_color(ctx, NIGHT_SKY_COLOR);
  graphics_fill_circle(ctx, GPoint(center.x + MOON_R / 2, center.y - MOON_R / 3), MOON_R - 1);
}

//! Draw a sun, whose lower half gets hidden by the ground
//! @param center Of the sun, on the horizon
static void prv_draw_sun(GContext *ctx, GPoint center) {
  const GColor color = PBL_IF_COLOR_ELSE(GColorChromeYellow, GColorBlack);
  graphics_context_set_fill_color(ctx, color);
  graphics_fill_circle(ctx, center, SUN_R);

  graphics_context_set_stroke_color(ctx, color);
  const int16_t from = SUN_R + SUN_GAP;
  const int16_t to = from + SUN_RAY;
  for (int deg = -60; deg <= 60; deg += 30) {
    const int32_t angle = PBL_DEG_TO_TRIGANGLE(deg);
    const int32_t sin = sin_lookup(angle);
    const int32_t cos = cos_lookup(angle);
    graphics_draw_line(
        ctx, GPoint(center.x + from * sin / TRIG_MAX_RATIO, center.y - from * cos / TRIG_MAX_RATIO),
        GPoint(center.x + to * sin / TRIG_MAX_RATIO, center.y - to * cos / TRIG_MAX_RATIO));
  }
}

//! Draw the weather of the day
//! @param bottom Of the icon
static void prv_draw_weather(GContext *ctx, const GRect *bounds, int16_t bottom) {
  const GSize icon = kino_reel_get_size(s_data->weather_icon);
  char text[24] = "";
  if (s_data->temp_low != WEATHER_SERVICE_LOCATION_FORECAST_UNKNOWN_TEMP &&
      s_data->temp_high != WEATHER_SERVICE_LOCATION_FORECAST_UNKNOWN_TEMP) {
    /// Lowest and highest temperature of the day, e.g. 12° / 21°
    snprintf(text, sizeof(text), pbl_i18n_get("%i° / %i°", s_data), s_data->temp_low,
             s_data->temp_high);
  }
  const GFont font = fonts_get_system_font(TEXT_FONT);
  GRect rect = GRect(0, 0, bounds->size.w, TEXT_H);
  rect.size.w = graphics_text_layout_get_max_used_size(ctx, text, font, rect, GTextOverflowModeFill,
                                                       GTextAlignmentLeft, nullptr)
                    .w;
  const int16_t gap = text[0] ? GAP : 0;
  const int16_t x = (bounds->size.w - icon.w - gap - rect.size.w) / 2;
  const GColor color = prv_is_day() ? GColorBlack : gcolor_legible_over(NIGHT_SKY_COLOR);
  kino_reel_draw_tinted(s_data->weather_icon, ctx, GPoint(x, bottom - icon.h), color);
  // The icon leaves its own width
  graphics_context_set_stroke_width(ctx, 1);
  rect.origin = GPoint(x + icon.w + gap, bottom - (icon.h + TEXT_H) / 2 - 1);
  graphics_context_set_text_color(ctx, color);
  graphics_draw_text(ctx, text, font, rect, GTextOverflowModeFill, GTextAlignmentLeft, nullptr);
}

static void prv_draw_button(GContext *ctx, const GRect *bounds, Button button, const char *label) {
  const bool focused = s_data->focus == button;
  GRect rect = prv_button_rect(bounds, button);
  const GColor fill = focused ? shell_prefs_get_theme_highlight_color() : SLEEP_BG_COLOR;
  graphics_context_set_fill_color(ctx, fill);
  graphics_fill_round_rect(ctx, &rect, CORNER, GCornersAll);
  if (!focused) {
    graphics_context_set_stroke_color(ctx, PBL_IF_COLOR_ELSE(GColorDarkGray, GColorBlack));
    graphics_draw_round_rect(ctx, &rect, CORNER);
  }
  graphics_context_set_text_color(ctx, gcolor_legible_over(fill));
  rect.origin.y += BUTTON_DY;
  rect.size.h -= BUTTON_DY;
  prv_draw_text(ctx, label, BUTTON_FONT, rect);
}

static void prv_draw_sky(GContext *ctx, const GRect *bounds) {
  const bool is_day = prv_is_day();
  graphics_context_set_fill_color(ctx, is_day ? DAY_SKY_COLOR : NIGHT_SKY_COLOR);
  graphics_fill_rect(ctx, &GRect(0, 0, bounds->size.w, SKY_H));
  if (s_data->weather_icon) {
    prv_draw_weather(ctx, bounds, SKY_H - PBL_IF_ROUND_ELSE(4, (SKY_H - 24) / 2));
  } else if (is_day) {
    prv_draw_sun(ctx, GPoint(bounds->size.w / 2, SKY_H));
  } else {
    prv_draw_moon(ctx,
                  GPoint(bounds->size.w / 2, PBL_IF_ROUND_ELSE(SKY_H - MOON_R - 5, SKY_H / 2)));
  }

  graphics_context_set_fill_color(ctx, SLEEP_BG_COLOR);
  graphics_fill_rect(ctx, &GRect(0, SKY_H, bounds->size.w, bounds->size.h - SKY_H));
#if PBL_BW
  graphics_context_set_stroke_color(ctx, GColorBlack);
  graphics_draw_line(ctx, GPoint(0, SKY_H), GPoint(bounds->size.w - 1, SKY_H));
#else
  if (is_day && !s_data->weather_icon) {
    // The sun shines on the horizon
    const int16_t half_w = SUN_R + SUN_GAP + SUN_RAY;
    graphics_context_set_fill_color(ctx, GColorChromeYellow);
    graphics_fill_rect(ctx, &GRect(bounds->size.w / 2 - half_w, SKY_H, 2 * half_w + 1, 2));
  }
#endif
}

static void prv_draw_details(GContext *ctx, const GRect *bounds, const MorningLayout *layout) {
  const SleepSummary *summary = s_data->summary;
  const GRect chart = prv_row(bounds, layout->chart_y, CHART_H);
  sleep_chart_draw(ctx, &chart, summary->sessions, summary->num_sessions, true /* compact */,
                   s_data);

  const GRect times = prv_row(bounds, layout->times_y - TIMES_DY, TEXT_H);
  sleep_chart_draw_times(ctx, &times, prv_second_of_day(summary->start_utc),
                         prv_second_of_day(summary->end_utc), fonts_get_system_font(TIMES_FONT));
}

static void prv_update_proc(Layer *layer, GContext *ctx) {
  const GRect *bounds = &layer->bounds;
  const SleepSummary *summary = s_data->summary;
  const MorningLayout layout = prv_get_layout(bounds);
  prv_draw_sky(ctx, bounds);

  graphics_context_set_text_color(ctx, gcolor_legible_over(SLEEP_BG_COLOR));
  prv_draw_text(ctx, pbl_i18n_get(prv_get_title(), s_data), TITLE_FONT,
                prv_row(bounds, layout.title_y - TITLE_DY, TITLE_H));

  const bool is_locked = lock_service_is_locked();
  if (!is_locked) {
    prv_draw_details(ctx, bounds, &layout);
  }

  char duration[16];
  sleep_chart_format_duration(duration, sizeof(duration), summary->total_min, s_data);
  char text[40];
  /// How long the user slept, e.g. Slept 7h 42m
  snprintf(text, sizeof(text), pbl_i18n_get("Slept %s", s_data), duration);
  graphics_context_set_text_color(ctx, gcolor_legible_over(SLEEP_BG_COLOR));
  prv_draw_text(ctx, text, is_locked ? LOCKED_FONT : TEXT_FONT,
                prv_row(bounds, layout.duration_y, is_locked ? LOCKED_H : TEXT_H));

  prv_draw_button(ctx, bounds, ButtonInBed, pbl_i18n_get(IN_BED_LABEL, s_data));
  /// Button that asks for the passcode, then shows the details of the sleep
  prv_draw_button(
      ctx, bounds, ButtonHealth,
      is_locked ? pbl_i18n_get("Unlock for details", s_data) : pbl_i18n_get("Health", s_data));
}

/////////////////////
// Input

//! The screen hides until the lock screen closes, see app_manager.c
static void prv_unlock(void) {
  if (app_manager_get_current_app_md() != lock_app_get_app_info()) {
    app_manager_put_launch_system_app(lock_app_get_app_info());
  }
  modal_manager_set_hidden(ModalPriorityGeneric, true);
}

static void prv_close(void) {
  window_stack_remove(&s_data->window, true /* animated */);
}

static void prv_press(Button button) {
  if (button == ButtonInBed) {
    if (!device_mode_is_auto_sleep_enabled()) {
      device_mode_set(DeviceModeSleep);
    }
    // Otherwise this turns Sleep mode on
    activity_resume_sleep();
  } else if (lock_service_is_locked()) {
    prv_unlock();
    return;
  } else {
    const HealthLaunchArgs args = {.card_type = HealthCardType_Sleep};
    app_manager_put_launch_app_event(&(AppLaunchEventConfig){
      .id = app_install_get_id_for_uuid(&(Uuid)UUID_HEALTH_DATA_SOURCE),
      .common.args = (void *)(uintptr_t)args.args,
      .common.reason = APP_LAUNCH_TIMELINE_ACTION,
    });
  }
  prv_close();
}

static void prv_click_move([[maybe_unused]] ClickRecognizerRef recognizer,
                           [[maybe_unused]] void *context) {
  s_data->focus = (s_data->focus == ButtonInBed) ? ButtonHealth : ButtonInBed;
  layer_mark_dirty(&s_data->layer);
}

static void prv_click_select([[maybe_unused]] ClickRecognizerRef recognizer,
                             [[maybe_unused]] void *context) {
  prv_press(s_data->focus);
}

static void prv_click_config([[maybe_unused]] void *context) {
  window_single_click_subscribe(BUTTON_ID_UP, prv_click_move);
  window_single_click_subscribe(BUTTON_ID_DOWN, prv_click_move);
  window_single_click_subscribe(BUTTON_ID_SELECT, prv_click_select);
}

static void prv_tap(GPoint point, [[maybe_unused]] void *context) {
  for (Button button = 0; button < ButtonCount; button++) {
    const GRect rect = prv_button_rect(&s_data->layer.bounds, button);
    if (grect_contains_point(&rect, &point)) {
      prv_press(button);
      return;
    }
  }
}

static void prv_swipe(SwipeDirection direction, [[maybe_unused]] void *context) {
  if (direction == SwipeDirection_Right) {
    prv_close();
  }
}

/////////////////////
// Window

static void prv_load_weather(void) {
  kino_reel_destroy(s_data->weather_icon);
  s_data->weather_icon = nullptr;

  WeatherLocationForecast *forecast = weather_service_create_default_forecast();
  if (!forecast) {
    return;
  }
  // Yesterday's forecast for tomorrow is about today
  const bool is_today = forecast->time_updated_utc >= time_start_of_today();
  const WeatherType type =
      is_today ? forecast->today_weather_type : forecast->tomorrow_weather_type;
  s_data->temp_low = is_today ? forecast->today_low : forecast->tomorrow_low;
  s_data->temp_high = is_today ? forecast->today_high : forecast->tomorrow_high;
  weather_service_destroy_default_forecast(forecast);

  AppResourceInfo icon;
  if (type != WeatherType_Unknown &&
      timeline_resources_get_id_system(weather_type_get_timeline_resource_id(type),
                                       TimelineResourceSizeTiny, SYSTEM_APP, &icon)) {
    s_data->weather_icon = kino_reel_create_with_resource(icon.res_id);
  }
}

static void prv_unload([[maybe_unused]] Window *window) {
  tap_area_deinit(&s_data->tap_area);
  layer_deinit(&s_data->layer);
  pbl_i18n_free_all(s_data);
  kino_reel_destroy(s_data->weather_icon);
  pbl_free(s_data->summary);
  pbl_free(s_data);
  s_data = nullptr;
}

static void prv_show(void *context) {
  SleepSummary *summary = context;
  if (s_data) {
    pbl_free(s_data->summary);
    s_data->summary = summary;
    prv_load_weather();
    layer_mark_dirty(&s_data->layer);
    return;
  }
  MorningData *data = nullptr;
  if (!launcher_popups_are_blocked()) {
    data = pbl_zalloc(sizeof(*data));
  }
  if (!data) {
    pbl_free(summary);
    return;
  }

  s_data = data;
  data->summary = summary;
  data->focus = ButtonHealth;
  prv_load_weather();
  Window *window = &data->window;
  window_init(window, WINDOW_NAME("Morning"));
  window_set_window_handlers(window, &(WindowHandlers){.unload = prv_unload});
  window_set_click_config_provider(window, prv_click_config);
  layer_init(&data->layer, &window_get_root_layer(window)->frame);
  layer_set_update_proc(&data->layer, prv_update_proc);
  layer_add_child(window_get_root_layer(window), &data->layer);
  data->tap_area = (TapArea){.tap = prv_tap, .swipe = prv_swipe};
  tap_area_init(&data->tap_area, &data->layer);
  modal_window_push(window, ModalPriorityGeneric, true /* animated */);
}

static void prv_hide([[maybe_unused]] void *context) {
  if (s_data) {
    prv_close();
  }
}

static void prv_handle_lock([[maybe_unused]] void *context) {
  if (s_data) {
    layer_mark_dirty(&s_data->layer);
  }
}

void morning_ui_handle_lock(void) {
  main_work_call(prv_handle_lock, nullptr);
}

void morning_ui_show(SleepSummary *summary) {
  main_work_call(prv_show, summary);
}

void morning_ui_hide(void) {
  main_work_call(prv_hide, nullptr);
}
