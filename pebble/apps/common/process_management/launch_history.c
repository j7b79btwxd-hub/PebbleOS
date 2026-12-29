/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <string.h>

#include <pbl/fs/fs.h>
#include <pbl/kernel/mutex.h>
#include <pbl/kernel/work.h>
#include <pbl/logging/logging.h>
#include <pbl/util/testing.h>

#include <pebble/process_management/launch_history.h>

#define FILE_NAME "/launches"

//! Last opened or installed first
static Uuid s_apps[LAUNCH_HISTORY_MAX];
static size_t s_count;
PBL_T_STATIC bool s_loaded;
//! Main records, the system work queue stores, and the launcher reads
static PBL_MUTEX_DEFINE(s_lock);

//! Lock before
static void prv_load(void) {
  if (s_loaded) {
    return;
  }
  s_loaded = true;
  s_count = 0;
  struct pbl_fs_file file;
  if (pbl_fs_open(&file, FILE_NAME, PBL_FS_O_READ) < 0) {
    return;
  }
  const ssize_t len = pbl_fs_read(&file, s_apps, sizeof(s_apps));
  pbl_fs_close(&file);
  s_count = (len > 0) ? (size_t)len / sizeof(Uuid) : 0;
}

//! Lock before
static bool prv_store(void) {
  struct pbl_fs_file file;
  if (pbl_fs_open(&file, FILE_NAME, PBL_FS_O_REPLACE | PBL_FS_O_CREATE) < 0) {
    return false;
  }
  const size_t len = s_count * sizeof(Uuid);
  if (pbl_fs_truncate(&file, (off_t)len) < 0 || pbl_fs_write(&file, s_apps, len) != (ssize_t)len) {
    pbl_fs_discard(&file);
    return false;
  }
  return pbl_fs_close(&file) >= 0;
}

static void prv_store_work([[maybe_unused]] struct pbl_work *work) {
  pbl_mutex_lock(&s_lock, PBL_FOREVER);
  if (!prv_store()) {
    PBL_LOG_WRN("Could not store the launch history");
  }
  pbl_mutex_unlock(&s_lock);
}
static PBL_WORK_DEFINE(s_store_work, prv_store_work);

//! Lock before. @return The index of the app, or s_count
static size_t prv_find(const Uuid *uuid) {
  size_t i = 0;
  while (i < s_count && !uuid_equal(&s_apps[i], uuid)) {
    i++;
  }
  return i;
}

void launch_history_record(const Uuid *uuid) {
  pbl_mutex_lock(&s_lock, PBL_FOREVER);
  prv_load();
  size_t index = prv_find(uuid);
  const bool changed = (index != 0 || s_count == 0);
  if (index == s_count) {
    // A new app, which pushes out the oldest one if there is no room
    if (s_count < LAUNCH_HISTORY_MAX) {
      s_count++;
    } else {
      index--;
    }
  }
  memmove(&s_apps[1], &s_apps[0], index * sizeof(s_apps[0]));
  s_apps[0] = *uuid;
  pbl_mutex_unlock(&s_lock);
  if (changed) {
    pbl_work_submit(&pbl_sys_workq, &s_store_work);
  }
}

void launch_history_record_install(const Uuid *uuid) {
  if (launch_history_rank(uuid) < 0) {
    launch_history_record(uuid);
  }
}

void launch_history_forget(const Uuid *uuid) {
  pbl_mutex_lock(&s_lock, PBL_FOREVER);
  prv_load();
  const size_t index = prv_find(uuid);
  const bool found = index < s_count;
  if (found) {
    s_count--;
    memmove(&s_apps[index], &s_apps[index + 1], (s_count - index) * sizeof(s_apps[0]));
  }
  pbl_mutex_unlock(&s_lock);
  if (found) {
    pbl_work_submit(&pbl_sys_workq, &s_store_work);
  }
}

int launch_history_rank(const Uuid *uuid) {
  pbl_mutex_lock(&s_lock, PBL_FOREVER);
  prv_load();
  const size_t index = prv_find(uuid);
  const int rank = (index < s_count) ? (int)index : -1;
  pbl_mutex_unlock(&s_lock);
  return rank;
}
