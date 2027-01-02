/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/fs/fs.h>
#include <pbl/kernel/mutex.h>
#include <pbl/kernel/work.h>
#include <pbl/logging/logging.h>
#include <pbl/util/testing.h>

#include <pebble/process_management/kept_apps.h>

#define FILE_NAME "/keptapps"

static Uuid s_apps[KEPT_APPS_MAX];
static size_t s_count;
PBL_T_STATIC bool s_loaded;
//! The launcher reads and changes, the system work queue reads and stores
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
  if (s_count == 0) {
    // An empty file does not replace the one before
    return pbl_fs_unlink(FILE_NAME) >= 0;
  }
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
    PBL_LOG_WRN("Could not store the kept apps");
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

bool kept_apps_set(const Uuid *uuid, bool keep) {
  pbl_mutex_lock(&s_lock, PBL_FOREVER);
  prv_load();
  const size_t index = prv_find(uuid);
  const bool change = (index < s_count) != keep;
  const bool fits = !change || !keep || s_count < KEPT_APPS_MAX;
  if (change && fits) {
    if (keep) {
      s_apps[s_count++] = *uuid;
    } else {
      s_apps[index] = s_apps[--s_count];
    }
  }
  pbl_mutex_unlock(&s_lock);
  if (change && fits) {
    pbl_work_submit(&pbl_sys_workq, &s_store_work);
  }
  return fits;
}

bool kept_apps_contains(const Uuid *uuid) {
  pbl_mutex_lock(&s_lock, PBL_FOREVER);
  prv_load();
  const bool found = prv_find(uuid) < s_count;
  pbl_mutex_unlock(&s_lock);
  return found;
}

bool kept_apps_any(void) {
  pbl_mutex_lock(&s_lock, PBL_FOREVER);
  prv_load();
  const bool any = s_count > 0;
  pbl_mutex_unlock(&s_lock);
  return any;
}
