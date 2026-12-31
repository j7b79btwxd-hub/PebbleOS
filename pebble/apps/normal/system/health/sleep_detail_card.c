/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "sleep_detail_card.h"

#include "detail_card.h"

#include <stdio.h>

#include <pbl/i18n/i18n.h>
#include <pbl/util/math.h>
#include <pbl/util/units.h>

#include <pebble/applib/app_malloc.h>
#include <pebble/applib/graphics/fonts.h>
#include <pebble/applib/pbl_std/pbl_std.h>
#include <pebble/services/activity/health_util.h>
#include <pebble/ui/sleep_chart.h>

typedef struct HealthSleepDetailCard {
  HealthData *health_data;
  int32_t daily_avg;
  int32_t weekly_max;

  int16_t num_zones;
  HealthDetailZone zones[MAX_NUM_ZONES];
} HealthSleepDetailCardData;

#define CORNER_RADIUS (3)

#ifdef HEALTH_DETAIL_LARGE
#define CAPTION_FONT     FONT_KEY_GOTHIC_18_BOLD
#define CAPTION_H        (20)
#define BLOCK_H          (56)
#define BLOCK_LABEL_DY   (5)
#define BLOCK_VALUE_DY   (22)
#define BLOCK_VALUE_FONT FONT_KEY_GOTHIC_24_BOLD
#define HERO_GAP         (8)
#define HERO_BLOCK_GAP   (8)
#else
#define CAPTION_FONT     FONT_KEY_GOTHIC_14_BOLD
#define CAPTION_H        (16)
#define BLOCK_H          (40)
#define BLOCK_LABEL_DY   (1)
#define BLOCK_VALUE_DY   (14)
#define BLOCK_VALUE_FONT FONT_KEY_GOTHIC_18_BOLD
#define HERO_GAP         (4)
#define HERO_BLOCK_GAP   (6)
#endif

#ifdef HEALTH_DETAIL_LARGE
#define DEEP_SLEEP_LABEL "DEEP SLEEP"
#else
//! The block is too narrow for "DEEP SLEEP"; its color matches the deep lane
#define DEEP_SLEEP_LABEL "DEEP"
#endif

//! The time it took to fall asleep, when the user told that they went to bed
static void prv_format_caption(char *buffer, size_t buffer_size, int32_t latency,
                               void *i18n_owner) {
  if (latency <= 0) {
    strncpy(buffer, pbl_i18n_get("SLEEP SESSION", i18n_owner), buffer_size - 1);
    buffer[buffer_size - 1] = '\0';
    return;
  }
  char duration[16];
  health_util_format_hours_and_minutes(duration, sizeof(duration), latency, i18n_owner);
  /// How long it took to fall asleep, e.g. ASLEEP IN 12M
  snprintf(buffer, buffer_size, pbl_i18n_get("ASLEEP IN %s", i18n_owner), duration);
}

// Hero page
//////////////

static void prv_draw_stat_block(GContext *ctx, const GRect *block, GColor fill_color,
                                const char *label, int32_t value_seconds, void *i18n_owner) {
  graphics_context_set_fill_color(ctx, fill_color);
  graphics_fill_round_rect(ctx, block, CORNER_RADIUS, GCornersAll);
#if PBL_BW
  graphics_context_set_stroke_color(ctx, GColorBlack);
  graphics_draw_round_rect(ctx, block, CORNER_RADIUS);
#endif

  graphics_context_set_text_color(ctx, gcolor_legible_over(fill_color));
  const GRect label_rect =
      GRect(block->origin.x, block->origin.y + BLOCK_LABEL_DY, block->size.w, 16);
  graphics_draw_text(ctx, label, fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD), label_rect,
                     GTextOverflowModeFill, GTextAlignmentCenter, nullptr);

  char value[32];
  if (value_seconds > 0) {
    health_util_format_hours_and_minutes(value, sizeof(value), value_seconds, i18n_owner);
  } else {
    strncpy(value, EN_DASH, sizeof(value));
  }
  const GRect value_rect = GRect(block->origin.x, block->origin.y + BLOCK_VALUE_DY, block->size.w,
                                 block->size.h - BLOCK_VALUE_DY);
  graphics_draw_text(ctx, value, fonts_get_system_font(BLOCK_VALUE_FONT), value_rect,
                     GTextOverflowModeFill, GTextAlignmentCenter, nullptr);
}

//! Last night's session: its time range, its stages over time, then deep sleep and the 30 day
//! average. The day by day list follows on the next page.
static void prv_draw_hero(GContext *ctx, const GRect *page, void *context) {
  HealthSleepDetailCardData *card_data = context;
  HealthData *health_data = card_data->health_data;
  const GColor fg = gcolor_legible_over(SLEEP_BG_COLOR);

  const int16_t total_h =
      CAPTION_H + SLEEP_TIMES_H + HERO_GAP + SLEEP_CHART_H + HERO_BLOCK_GAP + HERO_GAP + BLOCK_H;
  int16_t y = (page->size.h - total_h) / 2;

  graphics_context_set_text_color(ctx, fg);
  const GRect caption_rect = health_detail_card_page_column(page, y, CAPTION_H);
  char caption[40];
  prv_format_caption(caption, sizeof(caption), health_data_sleep_get_latency(health_data),
                     card_data);
  graphics_draw_text(ctx, caption, fonts_get_system_font(CAPTION_FONT), caption_rect,
                     GTextOverflowModeFill, GTextAlignmentCenter, nullptr);
  y += CAPTION_H;

  const GRect time_rect = health_detail_card_page_column(page, y, SLEEP_TIMES_H);
  sleep_chart_draw_times(ctx, &time_rect, health_data_sleep_get_start_time(health_data),
                         health_data_sleep_get_end_time(health_data), nullptr);
  y += SLEEP_TIMES_H + HERO_GAP;

  const GRect hypnogram_rect = health_detail_card_page_column(page, y, SLEEP_CHART_H);
  sleep_chart_draw(ctx, &hypnogram_rect, health_data_sleep_get_sessions(health_data),
                   health_data_sleep_get_num_sessions(health_data), false /* show_durations */,
                   card_data);
  y += SLEEP_CHART_H + HERO_BLOCK_GAP + HERO_GAP;

  const GRect blocks = health_detail_card_page_column(page, y, BLOCK_H);
  const int16_t block_w = (blocks.size.w - HERO_BLOCK_GAP) / 2;
  const GRect left_block = GRect(blocks.origin.x, blocks.origin.y, block_w, BLOCK_H);
  const GRect right_block =
      GRect(grect_get_max_x(&blocks) - block_w, blocks.origin.y, block_w, BLOCK_H);
  prv_draw_stat_block(ctx, &left_block, PBL_IF_COLOR_ELSE(SLEEP_DEEP_COLOR, GColorWhite),
                      pbl_i18n_get(DEEP_SLEEP_LABEL, card_data),
                      health_data_current_deep_sleep_get(health_data), card_data);
  prv_draw_stat_block(ctx, &right_block, PBL_IF_COLOR_ELSE(GColorYellow, GColorWhite),
                      pbl_i18n_get("30 DAY", card_data), card_data->daily_avg, card_data);
}

Window *health_sleep_detail_card_create(HealthData *health_data) {
  HealthSleepDetailCardData *card_data = app_zalloc_check(sizeof(HealthSleepDetailCardData));

  card_data->health_data = health_data;
  card_data->daily_avg = health_data_sleep_get_monthly_average(health_data);

  const GColor fill_color = PBL_IF_COLOR_ELSE(GColorVividCerulean, GColorDarkGray);
  const GColor today_fill_color = PBL_IF_COLOR_ELSE(GColorElectricBlue, GColorDarkGray);

  health_detail_card_set_render_day_zones(
      card_data->zones, &card_data->num_zones, &card_data->weekly_max,
      true /* format hours and minutes */, false /* show crown */, fill_color, today_fill_color,
      health_data_sleep_get(health_data), card_data);

  const HealthDetailCardConfig config = {
    .daily_avg = card_data->daily_avg,
    .weekly_max = card_data->weekly_max,
    .bg_color = SLEEP_BG_COLOR,
    .num_zones = card_data->num_zones,
    .zones = card_data->zones,
    .header =
        &(HealthDetailHeader){
          .height = PBL_DISPLAY_HEIGHT,
          .draw = prv_draw_hero,
          .context = card_data,
        },
    .data = card_data,
  };

  return (Window *)health_detail_card_create(&config);
}

void health_sleep_detail_card_destroy(Window *window) {
  HealthDetailCard *card = (HealthDetailCard *)window;
  HealthSleepDetailCardData *card_data = card->data;
  health_detail_card_free_zones(card_data->zones, card_data->num_zones);
  pbl_i18n_free_all(card_data);
  app_free(card_data);
  health_detail_card_destroy(card);
}
