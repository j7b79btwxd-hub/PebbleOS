/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include <pbl/fs/fs.h>
#include <pbl/util/uuid.h>

#include <pebble/applib/graphics/gtypes.h>
#include <pebble/process_management/app_install_types.h>

//! Pictures of the watchfaces, for the menu that changes them. The watch takes one a moment after a
//! watchface starts, while its clock is posed at 10:10:30.

#define WATCHFACE_PREVIEW_W      PBL_DISPLAY_WIDTH
#define WATCHFACE_PREVIEW_H      PBL_DISPLAY_HEIGHT
#define WATCHFACE_PREVIEW_HALF_W (WATCHFACE_PREVIEW_W / 2)
#define WATCHFACE_PREVIEW_HALF_H (WATCHFACE_PREVIEW_H / 2)

/////////////////////
// Taking them, on the main task

#ifdef CONFIG_WATCHFACE_PREVIEWS
//! @param crashed The app before was killed, and this one is there in place of the next one
void watchface_previews_app_started(AppInstallId id, bool crashed);
void watchface_previews_app_closing(void);
//! Take the missing pictures: start one watchface after the other, behind a window that asks to
//! wait, then open the Watchfaces app again. Does nothing if there are none. From any task.
void watchface_previews_generate(void);
//! Watchfaces start only for their picture: they are not a choice of the user
bool watchface_previews_is_generating(void);
//! The watchface that was to start cannot run on this watch
void watchface_previews_start_refused(void);
//! A transition needs the framebuffer
void watchface_previews_hold_lost(void);
//! The posed clock must not make a watchface vibrate, e.g. for a new hour
bool watchface_previews_mute_app(void);
//! The watchface was uninstalled
void watchface_previews_forget(const Uuid *uuid);
#else
static inline void watchface_previews_app_started(AppInstallId id, bool crashed) {
}
static inline void watchface_previews_app_closing(void) {
}
static inline bool watchface_previews_is_generating(void) {
  return false;
}
static inline void watchface_previews_start_refused(void) {
}
static inline void watchface_previews_hold_lost(void) {
}
static inline bool watchface_previews_mute_app(void) {
  return false;
}
static inline void watchface_previews_forget(const Uuid *uuid) {
}
#endif

/////////////////////
// Storage

typedef struct WatchfacePreviewInfo {
  time_t taken_at;
  bool is_early; //!< taken right after the start, maybe before all of the data was there
} WatchfacePreviewInfo;

//! @return False if there is no picture
bool watchface_preview_get_info(const Uuid *uuid, WatchfacePreviewInfo *info);

//! Copy a row of the picture, or return false to give up
typedef bool (*WatchfacePreviewGetRow)(int16_t y, uint8_t *row);

//! The rows are read twice, and have to be the same both times
bool watchface_preview_write(const Uuid *uuid, const WatchfacePreviewInfo *info,
                             WatchfacePreviewGetRow get_row);

void watchface_preview_delete(const Uuid *uuid);

//! Read a picture at half the size, smoothed
//! @param out WATCHFACE_PREVIEW_HALF_W * WATCHFACE_PREVIEW_HALF_H pixels
bool watchface_preview_read_half(const Uuid *uuid, uint8_t *out);

//! Copy a picture, still compressed, to the heap of the running app
//! @param len Filled with its length
//! @return To free with app_free(), or NULL if there is none or no room for it
uint8_t *watchface_preview_load(const Uuid *uuid, size_t *len);

//! Reads a compressed picture row by row, from the top
typedef struct WatchfacePreviewReader {
  const uint8_t *data;
  const uint8_t *end;
  struct pbl_fs_file *file; //!< where more data comes from, may be NULL
  uint8_t *buffer;          //!< for the data of the file
} WatchfacePreviewReader;

//! @param row WATCHFACE_PREVIEW_W pixels
//! @return False if the data is not valid
bool watchface_preview_read_row(WatchfacePreviewReader *reader, uint8_t *row);
