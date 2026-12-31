/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include <pbl/kernel/malloc.h>
#include <pbl/kernel/mutex.h>
#include <pbl/util/hash.h>
#include <pbl/util/math.h>

#include <pebble/applib/app_malloc.h>
#include <pebble/graphics/draw/gcolor_definitions.h>
#include <pebble/process_management/watchface_previews.h>

#define W WATCHFACE_PREVIEW_W
#define H WATCHFACE_PREVIEW_H

//! Goes up when the pictures have to be taken again
#define FILE_VERSION 2
#define BUFFER_SIZE  512

#define PATH_PREFIX "/face"
//! Pictures to look at when some have to go
#define MAX_LISTED 64

// Each row is a list of packets: a length byte, then one pixel to repeat or that many pixels
#define PACKET_REPEAT 0x80
#define PACKET_MAX    0x7f
//! A shorter run stays in the pixels around it
#define REPEAT_MIN 3
//! Packets of pixels only
#define ROW_MAX_BYTES (W + W / PACKET_MAX + 1)
static_assert(H * ROW_MAX_BYTES == WATCHFACE_PREVIEW_MAX_LEN);

typedef struct {
  uint8_t version;
  bool is_early;
  uint16_t width;
  uint16_t height;
  uint16_t reserved;
  Uuid uuid; //!< as the name of the file is only a hash
  uint32_t taken_at;
  uint32_t len;
} FileHeader;

//! PFS panics when a file that is open is removed
static PBL_MUTEX_DEFINE(s_files_lock);

static void prv_get_path(const Uuid *uuid, char *path, size_t size) {
  snprintf(path, size, PATH_PREFIX "%08" PRIx32, hash((const uint8_t *)uuid, sizeof(*uuid)));
}

/////////////////////
// Encoding

//! Average of four pixels, for each of the three colors
static uint8_t prv_average(const uint8_t *a, const uint8_t *b) {
  uint8_t result = GColorBlackARGB8;
  for (int shift = 0; shift < 6; shift += 2) {
    const int sum = ((a[0] >> shift) & 3) + ((a[1] >> shift) & 3) + ((b[0] >> shift) & 3) +
                    ((b[1] >> shift) & 3);
    result |= (uint8_t)(((sum + 2) / 4) << shift);
  }
  return result;
}

//! Make a row at half the size from two rows, in place
static void prv_halve(uint8_t *rows) {
  for (int16_t x = 0; x < WATCHFACE_PREVIEW_HALF_W; x++) {
    rows[x] = prv_average(&rows[2 * x], &rows[W + 2 * x]);
  }
}

static size_t prv_run_length(const uint8_t *row, size_t width, size_t x) {
  size_t end = x + 1;
  while (end < width && end - x < PACKET_MAX && row[end] == row[x]) {
    end++;
  }
  return end - x;
}

//! @param out ROW_MAX_BYTES
static size_t prv_encode_row(const uint8_t *row, size_t width, uint8_t *out) {
  size_t len = 0;
  size_t x = 0;
  while (x < width) {
    const size_t run = prv_run_length(row, width, x);
    if (run >= REPEAT_MIN) {
      out[len++] = (uint8_t)(PACKET_REPEAT | run);
      out[len++] = row[x];
      x += run;
      continue;
    }
    const size_t start = x;
    while (x < width && x - start < PACKET_MAX && prv_run_length(row, width, x) < REPEAT_MIN) {
      x++;
    }
    out[len++] = (uint8_t)(x - start);
    memcpy(&out[len], &row[start], x - start);
    len += x - start;
  }
  return len;
}

//! @param row Room for two full rows
static bool prv_get_row(WatchfacePreviewGetRow get_row, bool is_half, int16_t y, uint8_t *row) {
  if (!is_half) {
    return get_row(y, row);
  }
  if (!get_row(2 * y, row) || !get_row(2 * y + 1, &row[W])) {
    return false;
  }
  prv_halve(row);
  return true;
}

//! @param file NULL to only measure
static bool prv_encode(WatchfacePreviewGetRow get_row, bool is_half, struct pbl_fs_file *file,
                       uint8_t *row, uint8_t *buffer, uint32_t *len_out) {
  uint32_t total = 0;
  size_t used = 0;
  const int16_t width = is_half ? WATCHFACE_PREVIEW_HALF_W : W;
  const int16_t height = is_half ? WATCHFACE_PREVIEW_HALF_H : H;
  for (int16_t y = 0; y < height; y++) {
    if (!prv_get_row(get_row, is_half, y, row)) {
      return false;
    }
    const size_t len = prv_encode_row(row, (size_t)width, &buffer[used]);
    total += len;
    if (!file) {
      continue;
    }
    used += len;
    if (used >= BUFFER_SIZE || y == height - 1) {
      if (pbl_fs_write(file, buffer, used) != (ssize_t)used) {
        return false;
      }
      used = 0;
    }
  }
  *len_out = total;
  return true;
}

bool watchface_preview_write(const Uuid *uuid, const WatchfacePreviewInfo *info,
                             WatchfacePreviewGetRow get_row) {
  FileHeader header = {
    .version = FILE_VERSION,
    .is_early = info->is_early,
    .width = info->is_half ? WATCHFACE_PREVIEW_HALF_W : W,
    .height = info->is_half ? WATCHFACE_PREVIEW_HALF_H : H,
    .uuid = *uuid,
    .taken_at = (uint32_t)info->taken_at,
  };
  // Two rows, then room for one more after the buffer is nearly full
  uint8_t *row = pbl_malloc(2 * W + BUFFER_SIZE + ROW_MAX_BYTES);
  if (!row) {
    return false;
  }
  uint8_t *buffer = &row[2 * W];
  char path[16];
  prv_get_path(uuid, path, sizeof(path));
  struct pbl_fs_file file;
  bool written = false;
  pbl_mutex_lock(&s_files_lock, PBL_FOREVER);
  if (prv_encode(get_row, info->is_half, nullptr, row, buffer, &header.len) &&
      pbl_fs_open(&file, path, PBL_FS_O_REPLACE | PBL_FS_O_CREATE) >= 0) {
    uint32_t len;
    written = pbl_fs_truncate(&file, (off_t)(sizeof(header) + header.len)) >= 0 &&
              pbl_fs_write(&file, &header, sizeof(header)) == (ssize_t)sizeof(header) &&
              prv_encode(get_row, info->is_half, &file, row, buffer, &len) && len == header.len;
    if (written) {
      written = pbl_fs_close(&file) >= 0;
    } else {
      pbl_fs_discard(&file);
    }
  }
  pbl_mutex_unlock(&s_files_lock);
  pbl_free(row);
  return written;
}

/////////////////////
// Decoding

static bool prv_fill(WatchfacePreviewReader *reader) {
  if (reader->data < reader->end) {
    return true;
  }
  if (!reader->file) {
    return false;
  }
  const ssize_t len = pbl_fs_read(reader->file, reader->buffer, BUFFER_SIZE);
  if (len <= 0) {
    return false;
  }
  reader->data = reader->buffer;
  reader->end = reader->buffer + len;
  return true;
}

bool watchface_preview_read_row(WatchfacePreviewReader *reader, uint8_t *row) {
  const size_t width = reader->is_half ? WATCHFACE_PREVIEW_HALF_W : W;
  size_t x = 0;
  while (x < width) {
    if (!prv_fill(reader)) {
      return false;
    }
    const uint8_t packet = *reader->data++;
    size_t count = packet & PACKET_MAX;
    if (count == 0 || count > width - x || !prv_fill(reader)) {
      return false;
    }
    if (packet & PACKET_REPEAT) {
      memset(&row[x], *reader->data++, count);
      x += count;
      continue;
    }
    while (count > 0) {
      if (!prv_fill(reader)) {
        return false;
      }
      const size_t part = PBL_MIN(count, (size_t)(reader->end - reader->data));
      memcpy(&row[x], reader->data, part);
      reader->data += part;
      x += part;
      count -= part;
    }
  }
  return true;
}

static void prv_close(struct pbl_fs_file *file) {
  pbl_fs_close(file);
  pbl_mutex_unlock(&s_files_lock);
}

static bool prv_is_half(const FileHeader *header) {
  return header->width == WATCHFACE_PREVIEW_HALF_W && header->height == WATCHFACE_PREVIEW_HALF_H;
}

//! Open a picture at its first row. Nothing else has one open until prv_close().
static bool prv_open(const Uuid *uuid, struct pbl_fs_file *file, FileHeader *header) {
  char path[16];
  prv_get_path(uuid, path, sizeof(path));
  pbl_mutex_lock(&s_files_lock, PBL_FOREVER);
  if (pbl_fs_open(file, path, PBL_FS_O_READ) < 0) {
    pbl_mutex_unlock(&s_files_lock);
    return false;
  }
  if (pbl_fs_read(file, header, sizeof(*header)) != (ssize_t)sizeof(*header) ||
      header->version != FILE_VERSION ||
      !(prv_is_half(header) || (header->width == W && header->height == H)) ||
      !uuid_equal(&header->uuid, uuid) ||
      pbl_fs_size(file) != (off_t)(sizeof(*header) + header->len)) {
    prv_close(file);
    return false;
  }
  return true;
}

bool watchface_preview_get_info(const Uuid *uuid, WatchfacePreviewInfo *info) {
  struct pbl_fs_file file;
  FileHeader header;
  if (!prv_open(uuid, &file, &header)) {
    return false;
  }
  prv_close(&file);
  *info = (WatchfacePreviewInfo){
    .taken_at = (time_t)header.taken_at,
    .is_early = header.is_early,
    .is_half = prv_is_half(&header),
  };
  return true;
}

void watchface_preview_delete(const Uuid *uuid) {
  char path[16];
  prv_get_path(uuid, path, sizeof(path));
  pbl_mutex_lock(&s_files_lock, PBL_FOREVER);
  pbl_fs_unlink(path);
  pbl_mutex_unlock(&s_files_lock);
}

typedef struct {
  char path[16];
  uint32_t taken_at;
  uint32_t size;
} ListedFile;

static size_t prv_list_files(ListedFile *files) {
  struct pbl_fs_dir dir;
  struct pbl_fs_dirent *entry = pbl_malloc(sizeof(*entry));
  if (!entry || pbl_fs_opendir(&dir, "/") < 0) {
    pbl_free(entry);
    return 0;
  }
  const char *prefix = &PATH_PREFIX[1];
  size_t count = 0;
  while (count < MAX_LISTED && pbl_fs_readdir(&dir, entry) == 0 && entry->name[0] != '\0') {
    if (strncmp(entry->name, prefix, strlen(prefix)) == 0 &&
        strlen(entry->name) == strlen(prefix) + 8) {
      snprintf(files[count++].path, sizeof(files->path), "/%.12s", entry->name);
    }
  }
  pbl_fs_closedir(&dir);
  pbl_free(entry);
  return count;
}

//! Files that are not valid stay at 0, to go first
static void prv_read_age(ListedFile *listed) {
  struct pbl_fs_file file;
  FileHeader header;
  if (pbl_fs_open(&file, listed->path, PBL_FS_O_READ) < 0) {
    return;
  }
  listed->size = (uint32_t)PBL_MAX(pbl_fs_size(&file), 0);
  if (pbl_fs_read(&file, &header, sizeof(header)) == (ssize_t)sizeof(header) &&
      header.version == FILE_VERSION) {
    listed->taken_at = header.taken_at;
  }
  pbl_fs_close(&file);
}

uint32_t watchface_preview_delete_oldest(uint32_t bytes) {
  ListedFile *files = pbl_zalloc(MAX_LISTED * sizeof(*files));
  if (!files) {
    return 0;
  }
  pbl_mutex_lock(&s_files_lock, PBL_FOREVER);
  size_t count = prv_list_files(files);
  for (size_t i = 0; i < count; i++) {
    prv_read_age(&files[i]);
  }
  uint32_t freed = 0;
  while (count > 0 && freed < bytes) {
    size_t oldest = 0;
    for (size_t i = 1; i < count; i++) {
      if (files[i].taken_at < files[oldest].taken_at) {
        oldest = i;
      }
    }
    if (pbl_fs_unlink(files[oldest].path) >= 0) {
      freed += files[oldest].size;
    }
    files[oldest] = files[--count];
  }
  pbl_mutex_unlock(&s_files_lock);
  pbl_free(files);
  return freed;
}

bool watchface_preview_read_half(const Uuid *uuid, uint8_t *out) {
  uint8_t *rows = app_malloc(2 * W + BUFFER_SIZE);
  if (!rows) {
    return false;
  }
  struct pbl_fs_file file;
  FileHeader header;
  bool valid = prv_open(uuid, &file, &header);
  if (valid) {
    WatchfacePreviewReader reader = {
      .file = &file,
      .buffer = &rows[2 * W],
      .is_half = prv_is_half(&header)
    };
    for (int16_t y = 0; y < WATCHFACE_PREVIEW_HALF_H && valid; y++) {
      valid = watchface_preview_read_row(&reader, rows);
      if (valid && !reader.is_half) {
        valid = watchface_preview_read_row(&reader, &rows[W]);
        prv_halve(rows);
      }
      memcpy(out, rows, WATCHFACE_PREVIEW_HALF_W);
      out += WATCHFACE_PREVIEW_HALF_W;
    }
    prv_close(&file);
  }
  app_free(rows);
  return valid;
}

uint8_t *watchface_preview_load(const Uuid *uuid, size_t max_len, size_t *len) {
  struct pbl_fs_file file;
  FileHeader header;
  if (!prv_open(uuid, &file, &header)) {
    return nullptr;
  }
  uint8_t *data =
      (!prv_is_half(&header) && header.len <= max_len) ? app_malloc(header.len) : nullptr;
  if (data && pbl_fs_read(&file, data, header.len) != (ssize_t)header.len) {
    app_free(data);
    data = nullptr;
  }
  prv_close(&file);
  *len = header.len;
  return data;
}
