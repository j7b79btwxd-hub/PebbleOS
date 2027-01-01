/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <string.h>

#include <fake_mutex.h>
#include <fake_pebble_tasks.h>
#include <fff.h>
#include <pbl_test.h>
#include <pebble/applib/voice/dictation_session.h>
#include <pebble/applib/voice/voice_window_private.h>
#include <pebble/process_management/app_manager.h>
#include <pebble/process_management/pebble_process_md.h>
#include <pebble/services/mic_manager.h>
#include <pebble/shell/prefs.h>
#include <pebble/syscalls.h>
#include <pebble/ui/app_keyboard.h>
#include <pebble/ui/text_entry.h>
#include <stubs_logging.h>

// The app and the system around it
////////////////////////////////////////////////////////////////

static AppInstallId s_app_id;
static bool s_enabled;
static bool s_phone;
static MicManagerAppCheck s_app_check;

AppInstallId app_manager_get_current_app_id(void) {
  return s_app_id;
}

AppInstallId sys_process_manager_get_current_process_id(void) {
  return s_app_id;
}

const PebbleProcessMd *app_manager_get_current_app_md(void) {
  static const PebbleProcessMd s_md;
  return &s_md;
}

const char *process_metadata_get_name(const PebbleProcessMd *md) {
  return "Notes";
}

MicManagerAppCheck mic_manager_check_app(PebbleTask task) {
  return s_app_check;
}

bool shell_prefs_get_keyboard_in_apps(void) {
  return s_enabled;
}

bool sys_system_pp_has_capability(enum pbl_pp_capability capability) {
  return s_phone;
}

// The voice window
////////////////////////////////////////////////////////////////

static VoiceUiData s_voice_window;

FAKE_VALUE_FUNC(DictationSessionStatus, voice_window_push, VoiceWindow *);
FAKE_VOID_FUNC(voice_window_pop, VoiceWindow *);
FAKE_VOID_FUNC(voice_window_destroy, VoiceWindow *);
FAKE_VOID_FUNC(voice_window_reset, VoiceWindow *);
FAKE_VOID_FUNC(voice_window_lose_focus, VoiceWindow *);
FAKE_VOID_FUNC(voice_window_regain_focus, VoiceWindow *);
FAKE_VOID_FUNC(voice_window_set_confirmation_enabled, VoiceWindow *, bool);
FAKE_VOID_FUNC(voice_window_set_error_enabled, VoiceWindow *, bool);
FAKE_VOID_FUNC(voice_window_set_result_handler, VoiceWindow *, VoiceWindowResultHandler, void *);

VoiceWindow *voice_window_create(char *buffer, size_t buffer_size, VoiceEndpointSessionType type) {
  s_voice_window.buffer_size = buffer_size;
  free(buffer);
  return &s_voice_window;
}

// The keyboard
////////////////////////////////////////////////////////////////

static struct {
  bool open;
  int num_opened;
  size_t max_len;
  char title[32];
  TextEntryDone done;
  TextEntryClosed closed;
  void *context;
} s_keyboard;

TextEntry *text_entry_push_message(WindowStack *stack, const char *title, size_t max_len,
                                   TextEntryDone done, TextEntryClosed closed, void *context) {
  pbl_test_assert(!s_keyboard.open);
  s_keyboard.open = true;
  s_keyboard.num_opened++;
  s_keyboard.max_len = max_len;
  strcpy(s_keyboard.title, title);
  s_keyboard.done = done;
  s_keyboard.closed = closed;
  s_keyboard.context = context;
  return (TextEntry *)&s_keyboard;
}

void text_entry_close(TextEntry *entry) {
  pbl_test_assert(s_keyboard.open);
  s_keyboard.open = false;
  s_keyboard.closed(s_keyboard.context);
}

static void prv_type(const char *text) {
  pbl_test_assert(s_keyboard.done(text, s_keyboard.context));
  text_entry_close((TextEntry *)&s_keyboard);
}

// The app's callback
////////////////////////////////////////////////////////////////

static int s_num_results;
static DictationSessionStatus s_status;
static char s_text[64];
static bool s_destroy_in_callback;

static void prv_result(DictationSession *session, DictationSessionStatus status, char *text,
                       void *context) {
  s_num_results++;
  s_status = status;
  strcpy(s_text, text ? text : "");
  if (s_destroy_in_callback) {
    dictation_session_destroy(session);
  }
}

PBL_TEST_SETUP(app_keyboard) {
  fake_mutex_reset(false);
  stub_pebble_tasks_set_current(PebbleTask_App);
  s_app_id = 1;
  s_enabled = true;
  s_phone = true;
  s_app_check = MicManagerAppOk;
  memset(&s_keyboard, 0, sizeof(s_keyboard));
  s_num_results = 0;
  s_destroy_in_callback = false;
  RESET_FAKE(voice_window_push);
  RESET_FAKE(voice_window_pop);
  RESET_FAKE(voice_window_destroy);
}

PBL_TEST(app_keyboard, gives_the_text_to_the_app) {
  DictationSession *session = dictation_session_create(40, prv_result, nullptr);
  pbl_test_assert_eq(dictation_session_start(session), DictationSessionStatusSuccess);
  pbl_test_assert_eq(voice_window_push_fake.call_count, 0);
  pbl_test_assert_eq(s_keyboard.max_len, 40);
  pbl_test_assert_str_eq(s_keyboard.title, "Notes");
  pbl_test_assert_ne(dictation_session_start(session), DictationSessionStatusSuccess);

  prv_type("hello");
  pbl_test_assert_eq(s_num_results, 1);
  pbl_test_assert_eq(s_status, DictationSessionStatusSuccess);
  pbl_test_assert_str_eq(s_text, "hello");

  // Again, without a text
  pbl_test_assert_eq(dictation_session_start(session), DictationSessionStatusSuccess);
  text_entry_close((TextEntry *)&s_keyboard);
  pbl_test_assert_eq(s_num_results, 2);
  pbl_test_assert_eq(s_status, DictationSessionStatusFailureTranscriptionRejected);
  pbl_test_assert_str_eq(s_text, "");
  dictation_session_destroy(session);
}

PBL_TEST(app_keyboard, stops_without_a_result) {
  DictationSession *session = dictation_session_create(0, prv_result, nullptr);
  dictation_session_start(session);
  pbl_test_assert_eq(s_keyboard.max_len, APP_KEYBOARD_MAX_SIZE);
  pbl_test_assert_eq(dictation_session_stop(session), DictationSessionStatusSuccess);
  pbl_test_assert(!s_keyboard.open);
  pbl_test_assert_eq(voice_window_pop_fake.call_count, 0);

  dictation_session_start(session);
  pbl_test_assert(s_keyboard.open);
  dictation_session_destroy(session);
  pbl_test_assert(!s_keyboard.open);
  pbl_test_assert_eq(voice_window_destroy_fake.call_count, 1);
  pbl_test_assert_eq(s_num_results, 0);
}

PBL_TEST(app_keyboard, session_destroyed_by_its_callback) {
  s_destroy_in_callback = true;
  DictationSession *session = dictation_session_create(40, prv_result, nullptr);
  dictation_session_start(session);
  prv_type("bye");
  pbl_test_assert_eq(s_num_results, 1);
  pbl_test_assert_eq(voice_window_destroy_fake.call_count, 1);
}

PBL_TEST(app_keyboard, closes_when_the_app_exits) {
  DictationSession *session = dictation_session_create(40, prv_result, nullptr);
  dictation_session_start(session);
  app_keyboard_process_cleanup(PebbleTask_Worker);
  pbl_test_assert(s_keyboard.open);
  app_keyboard_process_cleanup(PebbleTask_App);
  pbl_test_assert(!s_keyboard.open);
  pbl_test_assert_eq(s_num_results, 0);
  dictation_session_destroy(session);
}

static void prv_assert_voice_window(void) {
  RESET_FAKE(voice_window_push);
  DictationSession *session = dictation_session_create(40, prv_result, nullptr);
  pbl_test_assert(session);
  dictation_session_start(session);
  pbl_test_assert_eq(voice_window_push_fake.call_count, 1);
  pbl_test_assert_eq(s_keyboard.num_opened, 0);
  dictation_session_stop(session);
  dictation_session_destroy(session);
}

PBL_TEST(app_keyboard, not_offered) {
  s_enabled = false;
  prv_assert_voice_window();

  // An app of the system, e.g. from the keyboard itself
  s_enabled = true;
  s_app_id = -1;
  prv_assert_voice_window();

  // An app that is not on the screen
  s_app_id = 1;
  s_app_check = MicManagerAppNotForeground;
  prv_assert_voice_window();
}

PBL_TEST(app_keyboard, needs_no_phone) {
  s_phone = false;
  DictationSession *session = dictation_session_create(40, prv_result, nullptr);
  pbl_test_assert(session);
  dictation_session_destroy(session);

  s_enabled = false;
  pbl_test_assert(!dictation_session_create(40, prv_result, nullptr));
}
