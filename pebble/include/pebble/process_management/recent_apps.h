/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stdbool.h>
#include <stddef.h>

#include <pbl/util/uuid.h>

#include <pebble/applib/graphics/gtypes.h>
#include <pebble/shell/prefs.h>

//! Most entries that the recent list can keep, see shell_prefs_get_recent_apps_count()
#define RECENT_APPS_MAX RECENT_APPS_COUNT_MAX

//! Record a user launch of an installed app, moving it to the front of the list.
//! @param uuid The app's UUID
void recent_apps_record_launch(const Uuid *uuid);

//! Forget an app and its screenshot
void recent_apps_remove(const Uuid *uuid);

typedef struct RecentAppInfo {
  Uuid uuid;
  uint32_t place; //!< Where the app was left, for the arguments of its launch
} RecentAppInfo;

//! @param index 0 is the most recent app
//! @return False if there is no entry at index
bool recent_apps_get(size_t index, RecentAppInfo *info);

//! Remember where the running app is, to open it there from its card. Only for system apps.
//! @param place Up to the app, 0 for its start
void recent_apps_set_place(uint32_t place);

//! The Back button was pressed. If it stays held it closes the app, but its press already left the
//! page that was open, so keep the place.
void recent_apps_hold_place(void);

//! The held Back button closes the running app: go back to the place of its press.
void recent_apps_restore_held_place(void);

//! @return The place to open the running app at, 0 for its start. Only for system apps.
uint32_t recent_apps_get_launch_place(void);

//! @return The number of entries in the recent list
size_t recent_apps_count(void);

//! Size of a stored screenshot. On a round display only the pixels inside its circle are kept.
#define RECENT_APPS_THUMB_W PBL_IF_ROUND_ELSE(140, 104)
#define RECENT_APPS_THUMB_H PBL_IF_ROUND_ELSE(140, 118)

//! Store a downscaled copy of an app's last frame, taken when the app closes.
//! Ignored if the app is not in the recent list or the framebuffer format is unsupported.
//! @param uuid The app's UUID
//! @param framebuffer The app's framebuffer as a bitmap (native 8-bit format)
void recent_apps_capture_thumbnail(const Uuid *uuid, const GBitmap *framebuffer);

//! Reads a stored screenshot row by row, from the top
typedef struct RecentAppsThumbReader {
  const uint8_t *data;
  const uint8_t *end;
  uint8_t run;   //!< pixels left in the current run
  uint8_t value; //!< color of the current run
  uint8_t scale; //!< 1, or 2 for a screenshot kept at half the size
  int16_t row;
} RecentAppsThumbReader;

//! Copy an app's screenshot to the heap of the running app. The older ones are in storage.
//! @param len Filled with its length
//! @return To free with app_free(), or NULL if there is none
uint8_t *recent_apps_thumb_load(const Uuid *uuid, size_t *len);

//! @param thumb From recent_apps_thumb_load(). Not copied.
void recent_apps_thumb_open(const uint8_t *thumb, size_t len, RecentAppsThumbReader *reader);

//! Decode the next row. Pixels outside the circle are clear.
//! @param out RECENT_APPS_THUMB_W bytes
void recent_apps_thumb_read_row(RecentAppsThumbReader *reader, uint8_t *out);

//! @return Half the width of the circle of diameter d at row y, 0 outside of it
int16_t recent_apps_circle_half_width(int16_t d, int16_t y);
