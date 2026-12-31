/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <stdio.h>
#include <string.h>

#include <pbl/i18n/i18n.h>
#include <pbl/util/math.h>
#include <pbl/util/units.h>

#include <pebble/applib/graphics/fonts.h>
#include <pebble/services/clock.h>
#include <pebble/ui/sleep_chart.h>

#define AWAKE_COLOR PBL_IF_COLOR_ELSE(GColorSunsetOrange, GColorWhite)
#define LIGHT_COLOR PBL_IF_COLOR_ELSE(GColorVividCerulean, GColorDarkGray)

#ifdef SLEEP_CHART_LARGE
#define TIME_DY      (4)
#define LANE_LABEL_W (42)
#else
#define TIME_DY      (3)
#define LANE_LABEL_W (40)
#endif

typedef enum SleepStage {
  SleepStage_Awake,
  SleepStage_Light,
  SleepStage_Deep,
  SleepStageCount,
} SleepStage;

//! Last night: from falling asleep in the first sleep session to waking from the last one
typedef struct SleepNight {
  time_t start;
  time_t end;
} SleepNight;

static bool prv_get_night(const ActivitySession *sessions, int num_sessions, SleepNight *night) {
  *night = (SleepNight){};
  for (int i = 0; i < num_sessions; i++) {
    const ActivitySession *session = &sessions[i];
    if (session->type != ActivitySessionType_Sleep || session->length_min == 0) {
      continue;
    }
    const time_t end = session->start_utc + (session->length_min * PBL_SEC_PER_MIN);
    if (night->end == 0 || session->start_utc < night->start) {
      night->start = session->start_utc;
    }
    night->end = PBL_MAX(night->end, end);
  }
  return night->end > night->start;
}

//! LECO number fonts have no letters, so a 12h time with AM/PM falls back to Gothic
static GFont prv_time_font(const char *text) {
#ifdef SLEEP_CHART_LARGE
  for (const char *c = text; *c; c++) {
    const char ch = *c;
    if (!((ch >= '0' && ch <= '9') || ch == ':' || ch == '-')) {
      return fonts_get_system_font(FONT_KEY_GOTHIC_28_BOLD);
    }
  }
  return fonts_get_system_font(FONT_KEY_LECO_32_BOLD_NUMBERS);
#else
  return fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
#endif
}

static void prv_format_session(char *buffer, size_t buffer_size, int32_t sleep_start,
                               int32_t sleep_end) {
  // There's no session when either time is unset; a night without sleep can also come back as
  // the same start and end time
  if (sleep_start <= 0 || sleep_end <= 0 || sleep_start == sleep_end) {
    strncpy(buffer, EN_DASH, buffer_size);
    return;
  }
  int pos = clock_format_time(buffer, buffer_size, sleep_start / PBL_SEC_PER_HOUR,
                              (sleep_start % PBL_SEC_PER_HOUR) / PBL_SEC_PER_MIN, false);
  pos += snprintf(buffer + pos, buffer_size - pos, "-");
  clock_format_time(buffer + pos, buffer_size - pos, sleep_end / PBL_SEC_PER_HOUR,
                    (sleep_end % PBL_SEC_PER_HOUR) / PBL_SEC_PER_MIN, false);
}

typedef struct Hypnogram {
  GRect plot;
  int16_t lane_h;
  SleepNight night;
} Hypnogram;

static int16_t prv_time_to_x(const Hypnogram *hypnogram, time_t time) {
  const time_t clamped = PBL_CLAMP(time, hypnogram->night.start, hypnogram->night.end);
  const int32_t span = hypnogram->night.end - hypnogram->night.start;
  return hypnogram->plot.origin.x +
         (int16_t)((int64_t)(clamped - hypnogram->night.start) * hypnogram->plot.size.w / span);
}

static void prv_fill_stage(GContext *ctx, const Hypnogram *hypnogram, SleepStage stage,
                           time_t start, time_t end, GColor color) {
  const int16_t x0 = prv_time_to_x(hypnogram, start);
  const int16_t x1 = PBL_MAX(prv_time_to_x(hypnogram, end), x0 + 1);
  const GRect rect = GRect(x0, hypnogram->plot.origin.y + (stage * hypnogram->lane_h) + 1, x1 - x0,
                           hypnogram->lane_h - 2);
  graphics_context_set_fill_color(ctx, color);
  graphics_fill_rect(ctx, &rect);
#if PBL_BW
  if (stage == SleepStage_Awake) {
    graphics_context_set_stroke_color(ctx, GColorBlack);
    graphics_draw_rect(ctx, &rect);
  }
#endif
}

//! A dotted guide along the middle of a lane
static void prv_draw_guide(GContext *ctx, const Hypnogram *hypnogram, SleepStage stage, int16_t x0,
                           int16_t x1) {
  const int16_t y =
      hypnogram->plot.origin.y + (stage * hypnogram->lane_h) + (hypnogram->lane_h / 2);
  graphics_context_set_stroke_color(ctx, PBL_IF_COLOR_ELSE(GColorDarkGray, GColorBlack));
  // Aligned to the plot, so redrawn stretches line up with the rest
  const int16_t first_x = x0 + ((3 - ((x0 - hypnogram->plot.origin.x) % 3)) % 3);
  for (int16_t x = first_x; x < x1; x += 3) {
    graphics_draw_pixel(ctx, GPoint(x, y));
  }
}

void sleep_chart_draw(GContext *ctx, const GRect *rect, const ActivitySession *sessions,
                      int num_sessions, void *i18n_owner) {
  const GColor fg = gcolor_legible_over(SLEEP_BG_COLOR);
  Hypnogram hypnogram = {
    .plot = GRect(rect->origin.x + LANE_LABEL_W, rect->origin.y, rect->size.w - LANE_LABEL_W,
                  rect->size.h),
    .lane_h = rect->size.h / SleepStageCount,
  };

  const char *labels[SleepStageCount] = {
    [SleepStage_Awake] = pbl_i18n_get("Awake", i18n_owner),
    [SleepStage_Light] = pbl_i18n_get("Light", i18n_owner),
    [SleepStage_Deep] = pbl_i18n_get("Deep", i18n_owner),
  };
  GFont label_font = fonts_get_system_font(FONT_KEY_GOTHIC_14);
  graphics_context_set_text_color(ctx, fg);
  for (int stage = 0; stage < SleepStageCount; stage++) {
    const int16_t lane_y = rect->origin.y + (stage * hypnogram.lane_h);
    const GRect label_rect =
        GRect(rect->origin.x, lane_y + ((hypnogram.lane_h - 18) / 2), LANE_LABEL_W - 4, 18);
    graphics_draw_text(ctx, labels[stage], label_font, label_rect, GTextOverflowModeFill,
                       GTextAlignmentLeft, nullptr);

    prv_draw_guide(ctx, &hypnogram, stage, hypnogram.plot.origin.x,
                   grect_get_max_x(&hypnogram.plot));
  }

  if (!prv_get_night(sessions, num_sessions, &hypnogram.night)) {
    return;
  }

  // Light through each sleep session, awake in the gaps between them
  time_t previous_end = 0;
  for (int i = 0; i < num_sessions; i++) {
    const ActivitySession *session = &sessions[i];
    if (session->type != ActivitySessionType_Sleep || session->length_min == 0) {
      continue;
    }
    const time_t end = session->start_utc + (session->length_min * PBL_SEC_PER_MIN);
    if (previous_end && session->start_utc > previous_end) {
      prv_fill_stage(ctx, &hypnogram, SleepStage_Awake, previous_end, session->start_utc,
                     AWAKE_COLOR);
    }
    prv_fill_stage(ctx, &hypnogram, SleepStage_Light, session->start_utc, end, LIGHT_COLOR);
    previous_end = PBL_MAX(previous_end, end);
  }

  // Deep while restful, taking that stretch out of the light lane
  for (int i = 0; i < num_sessions; i++) {
    const ActivitySession *session = &sessions[i];
    if (session->type != ActivitySessionType_RestfulSleep || session->length_min == 0) {
      continue;
    }
    const time_t end = session->start_utc + (session->length_min * PBL_SEC_PER_MIN);
    prv_fill_stage(ctx, &hypnogram, SleepStage_Light, session->start_utc, end, SLEEP_BG_COLOR);
    prv_draw_guide(
        ctx, &hypnogram, SleepStage_Light, prv_time_to_x(&hypnogram, session->start_utc),
        PBL_MAX(prv_time_to_x(&hypnogram, end), prv_time_to_x(&hypnogram, session->start_utc) + 1));
    prv_fill_stage(ctx, &hypnogram, SleepStage_Deep, session->start_utc, end, SLEEP_DEEP_COLOR);
  }
}

void sleep_chart_draw_times(GContext *ctx, const GRect *rect, int32_t start, int32_t end) {
  char text[24];
  prv_format_session(text, sizeof(text), start, end);
  graphics_context_set_text_color(ctx, gcolor_legible_over(SLEEP_BG_COLOR));
  graphics_draw_text(ctx, text, prv_time_font(text),
                     GRect(rect->origin.x, rect->origin.y - TIME_DY, rect->size.w, rect->size.h),
                     GTextOverflowModeFill, GTextAlignmentCenter, nullptr);
}
