/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <stdio.h>
#include <string.h>

#include <pbl/fs/fs.h>
#include <pbl/kernel/malloc.h>
#include <pbl/kernel/mutex.h>
#include <pbl/kernel/work.h>
#include <pbl/logging/logging.h>
#include <pbl/util/math.h>

#include <pebble/applib/app_malloc.h>
#include <pebble/graphics/draw/gcolor_definitions.h>
#include <pebble/process_management/app_manager.h>
#include <pebble/process_management/process_manager.h>
#include <pebble/process_management/recent_apps.h>

//! Most bytes a screenshot may use. A busier one is kept at half the size.
#define THUMB_MAX_BYTES 7168

typedef struct {
  Uuid uuid;
  //! Run-length encoded screenshot: a scale byte, then (run, color) pairs. NULL if in storage.
  uint8_t *thumb;
  size_t thumb_len; //!< 0 without a screenshot
  uint32_t place;   //!< Where the app was left, 0 for its start
  uint8_t file;     //!< Number of the entry's file, which no other entry has
} RecentApp;

//! Most recent first. Entries past s_count only have their file number.
static RecentApp s_recent[RECENT_APPS_MAX] = {
  {.file = 0}, {.file = 1}, {.file = 2}, {.file = 3}, {.file = 4},
};
static_assert(RECENT_APPS_MAX == 5, "Every entry needs a file number");
static size_t s_count;
//! Place of the running app when Back was pressed
static uint32_t s_held_place;
//! Main records, the system work queue stores, and the launcher reads and removes
static PBL_MUTEX_DEFINE(s_lock);

static void prv_get_path(const RecentApp *app, char *path, size_t size) {
  snprintf(path, size, "/recent%u", (unsigned)app->file);
}

static bool prv_write_thumb(const RecentApp *app) {
  char path[16];
  prv_get_path(app, path, sizeof(path));
  struct pbl_fs_file file;
  if (pbl_fs_open(&file, path, PBL_FS_O_REPLACE | PBL_FS_O_CREATE) < 0) {
    return false;
  }
  if (pbl_fs_truncate(&file, (off_t)app->thumb_len) < 0 ||
      pbl_fs_write(&file, app->thumb, app->thumb_len) != (ssize_t)app->thumb_len) {
    pbl_fs_discard(&file);
    return false;
  }
  return pbl_fs_close(&file) >= 0;
}

static bool prv_read_thumb(const RecentApp *app, uint8_t *out) {
  char path[16];
  prv_get_path(app, path, sizeof(path));
  struct pbl_fs_file file;
  if (pbl_fs_open(&file, path, PBL_FS_O_READ) < 0) {
    return false;
  }
  const ssize_t len = pbl_fs_read(&file, out, app->thumb_len);
  pbl_fs_close(&file);
  return len == (ssize_t)app->thumb_len;
}

//! Only the newest screenshot stays in RAM
static void prv_store_work(struct pbl_work *work) {
  pbl_mutex_lock(&s_lock, PBL_FOREVER);
  for (size_t i = 1; i < s_count; i++) {
    RecentApp *app = &s_recent[i];
    if (!app->thumb) {
      continue;
    }
    if (!prv_write_thumb(app)) {
      PBL_LOG_WRN("Could not store a recent app's screenshot");
      app->thumb_len = 0;
    }
    pbl_free(app->thumb);
    app->thumb = nullptr;
  }
  pbl_mutex_unlock(&s_lock);
}
static PBL_WORK_DEFINE(s_store_work, prv_store_work);

static void prv_drop_thumb(RecentApp *app) {
  pbl_free(app->thumb);
  app->thumb = nullptr;
  app->thumb_len = 0;
}

//! @return The index of the app, or s_count
static size_t prv_find(const Uuid *uuid) {
  size_t i = 0;
  while (i < s_count && !uuid_equal(&s_recent[i].uuid, uuid)) {
    i++;
  }
  return i;
}

void recent_apps_record_launch(const Uuid *uuid) {
  pbl_mutex_lock(&s_lock, PBL_FOREVER);
  // Slot that gets overwritten: the app's old entry, a new slot, or the oldest entry
  size_t slot = prv_find(uuid);
  if (slot == s_count) {
    if (s_count < RECENT_APPS_MAX) {
      s_count++;
    } else {
      slot = RECENT_APPS_MAX - 1;
    }
  }
  RecentApp app = s_recent[slot];
  prv_drop_thumb(&app);
  app.uuid = *uuid;
  app.place = 0;
  memmove(&s_recent[1], &s_recent[0], slot * sizeof(s_recent[0]));
  s_recent[0] = app;
  pbl_mutex_unlock(&s_lock);
  pbl_work_submit(&pbl_sys_workq, &s_store_work);
}

void recent_apps_remove(const Uuid *uuid) {
  pbl_mutex_lock(&s_lock, PBL_FOREVER);
  const size_t index = prv_find(uuid);
  if (index < s_count) {
    RecentApp app = s_recent[index];
    prv_drop_thumb(&app);
    s_count--;
    memmove(&s_recent[index], &s_recent[index + 1], (s_count - index) * sizeof(s_recent[0]));
    // Its file number is for the next new entry
    s_recent[s_count] = app;
  }
  pbl_mutex_unlock(&s_lock);
}

//! Lock before. @return The entry of the running app, or NULL
static RecentApp *prv_find_running(void) {
  const PebbleProcessMd *md = app_manager_get_current_app_md();
  const size_t index = md ? prv_find(&md->uuid) : s_count;
  return (index < s_count) ? &s_recent[index] : nullptr;
}

void recent_apps_set_place(uint32_t place) {
  pbl_mutex_lock(&s_lock, PBL_FOREVER);
  RecentApp *app = prv_find_running();
  if (app) {
    app->place = place;
  }
  pbl_mutex_unlock(&s_lock);
}

void recent_apps_hold_place(void) {
  pbl_mutex_lock(&s_lock, PBL_FOREVER);
  const RecentApp *app = prv_find_running();
  s_held_place = app ? app->place : 0;
  pbl_mutex_unlock(&s_lock);
}

void recent_apps_restore_held_place(void) {
  recent_apps_set_place(s_held_place);
}

uint32_t recent_apps_get_launch_place(void) {
  if (process_manager_get_current_process_launch_reason() != APP_LAUNCH_USER) {
    return 0;
  }
  // From a card, the arguments of the launch are the place
  return (uint32_t)(uintptr_t)process_manager_get_current_process_args();
}

int16_t recent_apps_circle_half_width(int16_t d, int16_t y) {
  // In half pixels, so the circle is centered between the two middle rows
  const int32_t dy = 2 * y + 1 - d;
  const int32_t sq = (int32_t)d * d - dy * dy;
  if (y < 0 || y >= d) {
    return 0;
  }
  int32_t w = 0;
  while ((w + 1) * (w + 1) <= sq) {
    w++;
  }
  return (int16_t)(w / 2);
}

//! @return Half the width of the kept part of row y, of a screenshot made scale times smaller
static int16_t prv_row_half_width(int16_t scale, int16_t y) {
#if PBL_ROUND
  return recent_apps_circle_half_width(RECENT_APPS_THUMB_W / scale, y);
#else
  return RECENT_APPS_THUMB_W / scale / 2;
#endif
}

//! Encode into out, scale times smaller, or only measure if out is NULL.
//! @return Encoded length
static size_t prv_encode(const GBitmap *src, int16_t scale, uint8_t *out) {
  const int16_t w = RECENT_APPS_THUMB_W / scale;
  const int16_t h = RECENT_APPS_THUMB_H / scale;
  const GSize size = src->bounds.size;
  size_t len = 0;
  uint8_t run = 0;
  uint8_t value = 0;
  for (int16_t y = 0; y < h; y++) {
    // A round display has no memory for the corners, so rows start and end where it does
    const GBitmapDataRowInfo row = gbitmap_get_data_row_info(src, (uint16_t)(y * size.h / h));
    const int16_t half = prv_row_half_width(scale, y);
    for (int16_t x = w / 2 - half; x < w / 2 + half; x++) {
      const int16_t src_x = PBL_CLAMP(x * size.w / w, row.min_x, row.max_x);
      const uint8_t pixel = row.data[src_x];
      if (run > 0 && (pixel != value || run == UINT8_MAX)) {
        if (out) {
          out[len] = run;
          out[len + 1] = value;
        }
        len += 2;
        run = 0;
      }
      value = pixel;
      run++;
    }
  }
  if (out) {
    out[len] = run;
    out[len + 1] = value;
  }
  return len + 2;
}

void recent_apps_capture_thumbnail(const Uuid *uuid, const GBitmap *framebuffer) {
  const GBitmapFormat format = gbitmap_get_format_raw(framebuffer);
  if ((format != GBitmapFormat8Bit && format != GBitmapFormat8BitCircular) || !framebuffer->addr ||
      grect_is_empty(&framebuffer->bounds)) {
    return;
  }
  uint8_t scale = 1;
  size_t len = prv_encode(framebuffer, scale, nullptr);
  if (len > THUMB_MAX_BYTES) {
    scale = 2;
    len = prv_encode(framebuffer, scale, nullptr);
  }

  pbl_mutex_lock(&s_lock, PBL_FOREVER);
  const size_t index = prv_find(uuid);
  if (index < s_count) {
    RecentApp *app = &s_recent[index];
    prv_drop_thumb(app);
    app->thumb = (len <= THUMB_MAX_BYTES) ? pbl_malloc(1 + len) : nullptr;
    if (app->thumb) {
      app->thumb[0] = scale;
      prv_encode(framebuffer, scale, &app->thumb[1]);
      app->thumb_len = 1 + len;
    }
  }
  pbl_mutex_unlock(&s_lock);
  if (index > 0) {
    pbl_work_submit(&pbl_sys_workq, &s_store_work);
  }
}

bool recent_apps_get(size_t index, RecentAppInfo *info) {
  pbl_mutex_lock(&s_lock, PBL_FOREVER);
  const bool found = index < s_count;
  if (found) {
    *info = (RecentAppInfo){.uuid = s_recent[index].uuid, .place = s_recent[index].place};
  }
  pbl_mutex_unlock(&s_lock);
  return found;
}

uint8_t *recent_apps_thumb_load(const Uuid *uuid, size_t *len) {
  uint8_t *thumb = nullptr;
  pbl_mutex_lock(&s_lock, PBL_FOREVER);
  const size_t index = prv_find(uuid);
  if (index < s_count && s_recent[index].thumb_len > 0) {
    const RecentApp *app = &s_recent[index];
    *len = app->thumb_len;
    thumb = app_malloc(app->thumb_len);
    if (thumb && app->thumb) {
      memcpy(thumb, app->thumb, app->thumb_len);
    } else if (thumb && !prv_read_thumb(app, thumb)) {
      app_free(thumb);
      thumb = nullptr;
    }
  }
  pbl_mutex_unlock(&s_lock);
  return thumb;
}

void recent_apps_thumb_open(const uint8_t *thumb, size_t len, RecentAppsThumbReader *reader) {
  *reader = (RecentAppsThumbReader){
    .data = &thumb[1],
    .end = &thumb[len],
    .scale = (thumb[0] == 2) ? 2 : 1,
  };
}

void recent_apps_thumb_read_row(RecentAppsThumbReader *reader, uint8_t *out) {
  const int16_t scale = reader->scale;
  const int16_t w = RECENT_APPS_THUMB_W / scale;
  if (reader->row % scale != 0) {
    // The second of two equal rows: out still holds the first
    reader->row++;
    return;
  }
  const int16_t half = prv_row_half_width(scale, reader->row / scale);
  memset(out, GColorClearARGB8, RECENT_APPS_THUMB_W);
  for (int16_t x = w / 2 - half; x < w / 2 + half; x++) {
    if (reader->run == 0) {
      // Storage can fail, so do not trust the length of the runs
      if (reader->end - reader->data < 2 || reader->data[0] == 0) {
        return;
      }
      reader->run = reader->data[0];
      reader->value = reader->data[1];
      reader->data += 2;
    }
    reader->run--;
    memset(&out[x * scale], reader->value, scale);
  }
  reader->row++;
}

size_t recent_apps_count(void) {
  return s_count;
}
