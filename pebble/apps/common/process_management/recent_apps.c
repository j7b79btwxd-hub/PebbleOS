/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <string.h>

#include <pbl/kernel/malloc.h>
#include <pbl/kernel/mutex.h>
#include <pbl/util/math.h>

#include <pebble/graphics/draw/gcolor_definitions.h>
#include <pebble/process_management/recent_apps.h>

static Uuid s_recent[RECENT_APPS_MAX];

//! Most bytes a screenshot may use. The heap is small, so a busier one is kept at half the size.
#define THUMB_MAX_BYTES 7168

//! Run-length encoded screenshot: a scale byte, then (run, color) pairs
static uint8_t *s_thumbs[RECENT_APPS_MAX];
static size_t s_count;
//! The launcher removes entries while the kernel can add some
static PBL_MUTEX_DEFINE(s_mutex);

void recent_apps_record_launch(const Uuid *uuid) {
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  // Slot that gets overwritten: the app's old entry, the oldest entry, or a new slot
  size_t slot = s_count;
  for (size_t i = 0; i < s_count; i++) {
    if (uuid_equal(&s_recent[i], uuid)) {
      slot = i;
      break;
    }
  }
  if (slot == s_count) {
    if (s_count < RECENT_APPS_MAX) {
      s_count++;
    } else {
      slot = RECENT_APPS_MAX - 1;
    }
  }

  // The overwritten slot's thumbnail goes with it
  if (s_thumbs[slot]) {
    pbl_free(s_thumbs[slot]);
    s_thumbs[slot] = nullptr;
  }
  for (size_t i = slot; i > 0; i--) {
    s_recent[i] = s_recent[i - 1];
    s_thumbs[i] = s_thumbs[i - 1];
  }
  s_recent[0] = *uuid;
  s_thumbs[0] = nullptr;
  pbl_mutex_unlock(&s_mutex);
}

void recent_apps_remove(const Uuid *uuid) {
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  for (size_t i = 0; i < s_count; i++) {
    if (!uuid_equal(&s_recent[i], uuid)) {
      continue;
    }
    pbl_free(s_thumbs[i]);
    s_count--;
    for (; i < s_count; i++) {
      s_recent[i] = s_recent[i + 1];
      s_thumbs[i] = s_thumbs[i + 1];
    }
    s_thumbs[s_count] = nullptr;
    break;
  }
  pbl_mutex_unlock(&s_mutex);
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

static void prv_capture(const Uuid *uuid, const GBitmap *framebuffer) {
  const GBitmapFormat format = gbitmap_get_format_raw(framebuffer);
  if ((format != GBitmapFormat8Bit && format != GBitmapFormat8BitCircular) || !framebuffer->addr ||
      grect_is_empty(&framebuffer->bounds)) {
    return;
  }
  size_t index = 0;
  while (index < s_count && !uuid_equal(&s_recent[index], uuid)) {
    index++;
  }
  if (index == s_count) {
    return;
  }

  pbl_free(s_thumbs[index]);
  s_thumbs[index] = nullptr;

  uint8_t scale = 1;
  size_t len = prv_encode(framebuffer, scale, nullptr);
  if (len > THUMB_MAX_BYTES) {
    scale = 2;
    len = prv_encode(framebuffer, scale, nullptr);
  }
  if (len > THUMB_MAX_BYTES) {
    return;
  }
  uint8_t *thumb = pbl_malloc(1 + len);
  if (!thumb) {
    return;
  }
  thumb[0] = scale;
  prv_encode(framebuffer, scale, &thumb[1]);
  s_thumbs[index] = thumb;
}

void recent_apps_capture_thumbnail(const Uuid *uuid, const GBitmap *framebuffer) {
  pbl_mutex_lock(&s_mutex, PBL_FOREVER);
  prv_capture(uuid, framebuffer);
  pbl_mutex_unlock(&s_mutex);
}

bool recent_apps_thumb_open(size_t index, RecentAppsThumbReader *reader) {
  if (index >= s_count || !s_thumbs[index]) {
    return false;
  }
  *reader = (RecentAppsThumbReader){
    .data = &s_thumbs[index][1],
    .scale = s_thumbs[index][0],
  };
  return true;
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
      reader->run = reader->data[0];
      reader->value = reader->data[1];
      reader->data += 2;
    }
    reader->run--;
    memset(&out[x * scale], reader->value, scale);
  }
  reader->row++;
}

bool recent_apps_get(size_t index, Uuid *uuid_out) {
  if (index >= s_count) {
    return false;
  }
  *uuid_out = s_recent[index];
  return true;
}

size_t recent_apps_count(void) {
  return s_count;
}
