/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <string.h>

#include <pbl/kernel/malloc.h>
#include <pbl/kernel/mutex.h>
#include <pbl/kernel/syscall.h>
#include <pbl/util/math.h>
#include <pbl/util/utf8_string.h>

#include <pebble/core/event_loop.h>
#include <pebble/process_management/app_install_types.h>
#include <pebble/process_management/app_manager.h>
#include <pebble/process_management/pebble_process_md.h>
#include <pebble/services/mic_manager.h>
#include <pebble/shell/prefs.h>
#include <pebble/syscalls.h>
#include <pebble/ui/app_keyboard.h>
#include <pebble/ui/modals/modal_manager.h>
#include <pebble/ui/text_entry.h>

PBL_WIRE_USER_CHANNEL_DEFINE(app_keyboard_chan);

static PBL_MUTEX_DEFINE(s_lock);

// Under the lock
static uint32_t s_last_id;
static uint32_t s_id; //!< what the app waits for, or 0
static size_t s_size;
static char *s_text;

// Main only
static TextEntry *s_entry;
static uint32_t s_entry_id;
static char s_title[PROCESS_NAME_BYTES];

static bool prv_is_current(uint32_t id) {
  pbl_mutex_lock(&s_lock, PBL_FOREVER);
  const bool current = (s_id == id);
  pbl_mutex_unlock(&s_lock);
  return current;
}

static bool prv_done(const char *text, void *context) {
  char *copy = pbl_strdup(text);
  if (!copy) {
    return false;
  }
  pbl_mutex_lock(&s_lock, PBL_FOREVER);
  if (s_id == (uint32_t)(uintptr_t)context) {
    pbl_free(s_text);
    s_text = copy;
    copy = nullptr;
  }
  pbl_mutex_unlock(&s_lock);
  pbl_free(copy);
  return true;
}

static void prv_closed(void *context) {
  const uint32_t id = (uint32_t)(uintptr_t)context;
  if (s_entry_id == id) {
    s_entry = nullptr;
  }
  if (prv_is_current(id)) {
    pbl_wire_publish(&app_keyboard_chan, context);
  }
}

//! Bring the keyboard in line with what the app asked for last
static void prv_sync([[maybe_unused]] void *data) {
  pbl_mutex_lock(&s_lock, PBL_FOREVER);
  const uint32_t id = s_id;
  const size_t size = s_size;
  pbl_mutex_unlock(&s_lock);

  if (s_entry_id == id) {
    return;
  }
  if (s_entry) {
    text_entry_close(s_entry);
    s_entry = nullptr;
  }
  s_entry_id = id;
  if (id == 0) {
    return;
  }

  const PebbleProcessMd *md = app_manager_get_current_app_md();
  strncpy(s_title, md ? process_metadata_get_name(md) : "", sizeof(s_title) - 1);
  void *context = (void *)(uintptr_t)id;
  s_entry = text_entry_push_message(modal_manager_get_window_stack(ModalPriorityVoice), s_title,
                                    size, prv_done, prv_closed, context);
  if (!s_entry) {
    pbl_wire_publish(&app_keyboard_chan, context);
  }
}

static void prv_forget(void) {
  s_id = 0;
  pbl_free(s_text);
  s_text = nullptr;
}

void app_keyboard_process_cleanup(PebbleTask task) {
  if (task != PebbleTask_App) {
    return;
  }
  pbl_mutex_lock(&s_lock, PBL_FOREVER);
  const bool open = (s_id != 0);
  prv_forget();
  pbl_mutex_unlock(&s_lock);
  if (open) {
    main_work_call(prv_sync, nullptr);
  }
}

static bool prv_is_offered(void) {
  // Apps of the system have their own ways, and the keyboard itself uses dictation
  return TEXT_ENTRY_HAS_KEYBOARD && shell_prefs_get_keyboard_in_apps() &&
         pebble_task_get_current() == PebbleTask_App &&
         !app_install_id_from_system(app_manager_get_current_app_id());
}

PBL_SYSCALL(bool, sys_app_keyboard_is_offered) {
  return prv_is_offered();
}

PBL_SYSCALL(uint32_t, sys_app_keyboard_open, (VAL, size_t, size)) {
  // One character and the end. Like the microphone, only for the app on the screen.
  if (size < 2 || !prv_is_offered() || mic_manager_check_app(PebbleTask_App) != MicManagerAppOk) {
    return 0;
  }
  pbl_mutex_lock(&s_lock, PBL_FOREVER);
  prv_forget();
  s_last_id = PBL_MAX(s_last_id + 1, 1);
  s_id = s_last_id;
  s_size = PBL_MIN(size, APP_KEYBOARD_MAX_SIZE);
  const uint32_t id = s_id;
  pbl_mutex_unlock(&s_lock);
  // Not under the lock, as it may wait for Main
  main_work_call(prv_sync, nullptr);
  return id;
}

PBL_SYSCALL(void, sys_app_keyboard_close, (VAL, uint32_t, id)) {
  pbl_mutex_lock(&s_lock, PBL_FOREVER);
  const bool open = (id != 0 && s_id == id && pebble_task_get_current() == PebbleTask_App);
  if (open) {
    prv_forget();
  }
  pbl_mutex_unlock(&s_lock);
  if (open) {
    main_work_call(prv_sync, nullptr);
  }
}

PBL_SYSCALL(size_t, sys_app_keyboard_get_text, (VAL, char *, buffer), (VAL, size_t, size)) {
  const bool copy = (buffer != nullptr) && (size > 0);
  if (from_user && copy) {
    pbl_syscall_verify_user(buffer, size);
  }
  size_t len = 0;
  pbl_mutex_lock(&s_lock, PBL_FOREVER);
  const char *text = (s_text && pebble_task_get_current() == PebbleTask_App) ? s_text : "";
  if (copy) {
    len = pbl_utf8_get_size_truncate(text, size);
    memcpy(buffer, text, len);
    buffer[len] = '\0';
  } else {
    len = strlen(text);
  }
  pbl_mutex_unlock(&s_lock);
  return len;
}
