/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include <pbl/kernel/malloc.h>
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

// Each row is a list of packets: a length byte, then one pixel to repeat or that many pixels
#define PACKET_REPEAT 0x80
#define PACKET_MAX    0x7f
//! A shorter run stays in the pixels around it
#define REPEAT_MIN 3
//! Packets of pixels only
#define ROW_MAX_BYTES (W + W / PACKET_MAX + 1)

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

static void prv_get_path(const Uuid *uuid, char *path, size_t size) {
  snprintf(path, size, "/face%08" PRIx32, hash((const uint8_t *)uuid, sizeof(*uuid)));
}

/////////////////////
// Encoding

static size_t prv_run_length(const uint8_t *row, size_t x) {
  size_t end = x + 1;
  while (end < W && end - x < PACKET_MAX && row[end] == row[x]) {
    end++;
  }
  return end - x;
}

//! @param out ROW_MAX_BYTES
static size_t prv_encode_row(const uint8_t *row, uint8_t *out) {
  size_t len = 0;
  size_t x = 0;
  while (x < W) {
    const size_t run = prv_run_length(row, x);
    if (run >= REPEAT_MIN) {
      out[len++] = (uint8_t)(PACKET_REPEAT | run);
      out[len++] = row[x];
      x += run;
      continue;
    }
    const size_t start = x;
    while (x < W && x - start < PACKET_MAX && prv_run_length(row, x) < REPEAT_MIN) {
      x++;
    }
    out[len++] = (uint8_t)(x - start);
    memcpy(&out[len], &row[start], x - start);
    len += x - start;
  }
  return len;
}

//! @param file NULL to only measure
static bool prv_encode(WatchfacePreviewGetRow get_row, struct pbl_fs_file *file, uint8_t *row,
                       uint8_t *buffer, uint32_t *len_out) {
  uint32_t total = 0;
  size_t used = 0;
  for (int16_t y = 0; y < H; y++) {
    if (!get_row(y, row)) {
      return false;
    }
    const size_t len = prv_encode_row(row, &buffer[used]);
    total += len;
    if (!file) {
      continue;
    }
    used += len;
    if (used >= BUFFER_SIZE || y == H - 1) {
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
    .width = W,
    .height = H,
    .uuid = *uuid,
    .taken_at = (uint32_t)info->taken_at,
  };
  // A row, then room for one more after the buffer is nearly full
  uint8_t *row = pbl_malloc(W + BUFFER_SIZE + ROW_MAX_BYTES);
  if (!row) {
    return false;
  }
  uint8_t *buffer = &row[W];
  char path[16];
  prv_get_path(uuid, path, sizeof(path));
  struct pbl_fs_file file;
  bool written = false;
  if (prv_encode(get_row, nullptr, row, buffer, &header.len) &&
      pbl_fs_open(&file, path, PBL_FS_O_REPLACE | PBL_FS_O_CREATE) >= 0) {
    uint32_t len;
    written = pbl_fs_truncate(&file, (off_t)(sizeof(header) + header.len)) >= 0 &&
              pbl_fs_write(&file, &header, sizeof(header)) == (ssize_t)sizeof(header) &&
              prv_encode(get_row, &file, row, buffer, &len) && len == header.len;
    if (written) {
      written = pbl_fs_close(&file) >= 0;
    } else {
      pbl_fs_discard(&file);
    }
  }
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
  size_t x = 0;
  while (x < W) {
    if (!prv_fill(reader)) {
      return false;
    }
    const uint8_t packet = *reader->data++;
    size_t count = packet & PACKET_MAX;
    if (count == 0 || count > W - x || !prv_fill(reader)) {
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

//! Open a picture at its first row
static bool prv_open(const Uuid *uuid, struct pbl_fs_file *file, FileHeader *header) {
  char path[16];
  prv_get_path(uuid, path, sizeof(path));
  if (pbl_fs_open(file, path, PBL_FS_O_READ) < 0) {
    return false;
  }
  if (pbl_fs_read(file, header, sizeof(*header)) != (ssize_t)sizeof(*header) ||
      header->version != FILE_VERSION || header->width != W || header->height != H ||
      !uuid_equal(&header->uuid, uuid) ||
      pbl_fs_size(file) != (off_t)(sizeof(*header) + header->len)) {
    pbl_fs_close(file);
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
  pbl_fs_close(&file);
  *info = (WatchfacePreviewInfo){
    .taken_at = (time_t)header.taken_at,
    .is_early = header.is_early,
  };
  return true;
}

void watchface_preview_delete(const Uuid *uuid) {
  char path[16];
  prv_get_path(uuid, path, sizeof(path));
  pbl_fs_unlink(path);
}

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

bool watchface_preview_read_half(const Uuid *uuid, uint8_t *out) {
  uint8_t *rows = app_malloc(2 * W + BUFFER_SIZE);
  if (!rows) {
    return false;
  }
  struct pbl_fs_file file;
  FileHeader header;
  bool valid = prv_open(uuid, &file, &header);
  if (valid) {
    WatchfacePreviewReader reader = {.file = &file, .buffer = &rows[2 * W]};
    for (int16_t y = 0; y < WATCHFACE_PREVIEW_HALF_H && valid; y++) {
      valid = watchface_preview_read_row(&reader, rows) &&
              watchface_preview_read_row(&reader, &rows[W]);
      for (int16_t x = 0; x < WATCHFACE_PREVIEW_HALF_W && valid; x++) {
        *out++ = prv_average(&rows[2 * x], &rows[W + 2 * x]);
      }
    }
    pbl_fs_close(&file);
  }
  app_free(rows);
  return valid;
}

uint8_t *watchface_preview_load(const Uuid *uuid, size_t *len) {
  struct pbl_fs_file file;
  FileHeader header;
  if (!prv_open(uuid, &file, &header)) {
    return nullptr;
  }
  uint8_t *data = app_malloc(header.len);
  if (data && pbl_fs_read(&file, data, header.len) != (ssize_t)header.len) {
    app_free(data);
    data = nullptr;
  }
  pbl_fs_close(&file);
  *len = header.len;
  return data;
}
