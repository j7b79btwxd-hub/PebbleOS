/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <pebble/applib/graphics/graphics.h>
#include <pebble/services/activity/activity.h>

//! Drawings of a night, shared by Health and the morning screen

//! Large displays get larger fonts
#if PBL_DISPLAY_HEIGHT > LEGACY_2X_DISP_ROWS
#define SLEEP_CHART_LARGE 1
#endif

#define SLEEP_BG_COLOR PBL_IF_COLOR_ELSE(GColorOxfordBlue, GColorWhite)
//! Of the deep sleep in the chart
#define SLEEP_DEEP_COLOR PBL_IF_COLOR_ELSE(GColorBlueMoon, GColorBlack)

#ifdef SLEEP_CHART_LARGE
#define SLEEP_TIMES_H (34)
//! Shorter on round displays, keeping what is below it clear of the narrowing circle
#define SLEEP_CHART_H PBL_IF_ROUND_ELSE(60, 76)
#else
#define SLEEP_TIMES_H (22)
#define SLEEP_CHART_H (54)
#endif

//! Draw when a sleep started and ended
//! @param start Seconds of the day, as for end. No sleep if they are the same.
//! @param font nullptr for a large one
void sleep_chart_draw_times(GContext *ctx, const GRect *rect, int32_t start, int32_t end,
                            GFont font);

//! Draw the stages over time, a lane per stage: light while in a sleep session, deep while restful
//! within it, awake in the gaps between sessions. Naps are left out.
//! @param show_durations Write the time spent in each stage after its lane
void sleep_chart_draw(GContext *ctx, const GRect *rect, const ActivitySession *sessions,
                      int num_sessions, bool show_durations, void *i18n_owner);
