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

//! Pictures of the watchfaces, for the menu that changes them. The menu takes the
//! missing ones when it opens, while the clock of each watchface is posed at 10:10:30.

#define WATCHFACE_PREVIEW_W      PBL_DISPLAY_WIDTH
#define WATCHFACE_PREVIEW_H      PBL_DISPLAY_HEIGHT
#define WATCHFACE_PREVIEW_HALF_W (WATCHFACE_PREVIEW_W / 2)
#define WATCHFACE_PREVIEW_HALF_H (WATCHFACE_PREVIEW_H / 2)
//! Of a compressed picture where no two pixels in a row are the same
#define WATCHFACE_PREVIEW_MAX_LEN \
  (WATCHFACE_PREVIEW_H * (WATCHFACE_PREVIEW_W + WATCHFACE_PREVIEW_W / 127 + 1))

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
//! The phone sent a message to the running app. From any task.
void watchface_previews_message_received(void);
//! @return True if the picture of the running app is out of date once its saved data changes
bool watchface_previews_watches_data(void);
void watchface_previews_data_changed(const Uuid *uuid);
//! The menu needs pictures of another size, or none: delete the ones there are
void watchface_previews_style_changed(void);
//! The watchface was uninstalled, or has a new version
void watchface_previews_forget(const Uuid *uuid);
//! Delete pictures as an app needs the space, but not while the missing ones are taken
//! @return The number of bytes that are free now
uint32_t watchface_previews_free_up_space(uint32_t bytes);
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
static inline void watchface_previews_message_received(void) {
}
static inline bool watchface_previews_watches_data(void) {
  return false;
}
static inline void watchface_previews_data_changed(const Uuid *uuid) {
}
static inline void watchface_previews_style_changed(void) {
}
static inline void watchface_previews_forget(const Uuid *uuid) {
}
static inline uint32_t watchface_previews_free_up_space(uint32_t bytes) {
  return 0;
}
#endif

/////////////////////
// Storage

typedef struct WatchfacePreviewInfo {
  time_t taken_at;
  bool is_half; //!< kept at half the size, to use less space
} WatchfacePreviewInfo;

//! @return False if there is no picture
bool watchface_preview_get_info(const Uuid *uuid, WatchfacePreviewInfo *info);

//! Copy a row of the picture, or return false to give up
typedef bool (*WatchfacePreviewGetRow)(int16_t y, uint8_t *row);

//! The rows are of a full picture, whatever the size to keep. They are read twice, and have to be
//! the same both times
bool watchface_preview_write(const Uuid *uuid, const WatchfacePreviewInfo *info,
                             WatchfacePreviewGetRow get_row);

void watchface_preview_delete(const Uuid *uuid);

//! Delete the oldest pictures, until this many bytes are free or there are none
//! @return The number of bytes that were freed
uint32_t watchface_preview_delete_oldest(uint32_t bytes);

//! Read a picture at half the size, smoothed
//! @param out WATCHFACE_PREVIEW_HALF_W * WATCHFACE_PREVIEW_HALF_H pixels
bool watchface_preview_read_half(const Uuid *uuid, uint8_t *out);

//! Copy a picture of the full size, still compressed, to the heap of the running app
//! @param max_len Longer ones are not read
//! @param len Filled with its length
//! @return To free with app_free(), or NULL if there is none or no room for it
uint8_t *watchface_preview_load(const Uuid *uuid, size_t max_len, size_t *len);

//! Reads a compressed picture row by row, from the top
typedef struct WatchfacePreviewReader {
  const uint8_t *data;
  const uint8_t *end;
  struct pbl_fs_file *file; //!< where more data comes from, may be NULL
  uint8_t *buffer;          //!< for the data of the file
  bool is_half;
} WatchfacePreviewReader;

//! @param row WATCHFACE_PREVIEW_W pixels, or half of that
//! @return False if the data is not valid
bool watchface_preview_read_row(WatchfacePreviewReader *reader, uint8_t *row);
