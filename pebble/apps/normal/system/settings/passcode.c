/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "passcode.h"

#include "window.h"

#ifdef CONFIG_SERVICE_LOCK

#include <pbl/i18n/i18n.h>
#include <pbl/kernel/fatal.h>
#include <pbl/util/size.h>

#include <pebble/applib/app_malloc.h>
#include <pebble/apps/system/lock_app.h>
#include <pebble/apps/system/settings/menu.h>
#include <pebble/apps/system/settings/option_menu.h>
#include <pebble/graphics/ui/menu_layer.h>
#include <pebble/process_management/app_manager.h>
#include <pebble/services/lock.h>
#include <pebble/shell/prefs.h>
#include <pebble/ui/app_window_stack.h>
#include <pebble/ui/option_menu_window.h>

typedef enum {
  PasscodeItemSet,   //!< Set the passcode, or show that it is set
  PasscodeItemDelay, //!< Minutes without movement before it locks
  PasscodeItemSleep, //!< The same in Sleep mode
  PasscodeItemLock,  //!< Lock the watch now
  PasscodeItem_Count,
} PasscodeItem;

typedef struct {
  SettingsCallbacks callbacks;
} SettingsPasscodeData;

static const uint8_t s_delay_values[] = {5, 10, 15, 30, 0};
static const char *s_delay_labels[] = {
  pbl_i18n_noop("5 Minutes"),  pbl_i18n_noop("10 Minutes"), pbl_i18n_noop("15 Minutes"),
  pbl_i18n_noop("30 Minutes"), pbl_i18n_noop("Off"),
};

static int prv_delay_get_index(void) {
  for (size_t i = 0; i < PBL_ARRAY_SIZE(s_delay_values); i++) {
    if (s_delay_values[i] == shell_prefs_get_auto_lock_mins()) {
      return i;
    }
  }
  return 0;
}

static void prv_delay_select(OptionMenu *option_menu, int selection, void *context) {
  shell_prefs_set_auto_lock_mins(s_delay_values[selection]);
  app_window_stack_remove(&option_menu->window, true /* animated */);
}

static void prv_delay_menu_push(SettingsPasscodeData *data) {
  const OptionMenuCallbacks callbacks = {
    .select = prv_delay_select,
  };
  settings_option_menu_push(pbl_i18n_noop("Auto Lock"), OptionMenuContentType_SingleLine,
                            prv_delay_get_index(), &callbacks, PBL_ARRAY_SIZE(s_delay_labels),
                            true /* icons_enabled */, s_delay_labels, data);
}

static const char *s_sleep_labels[SleepAutoLockCount] = {
  [SleepAutoLockNormal] = pbl_i18n_noop("Normal"),
  [SleepAutoLockLessLikely] = pbl_i18n_noop("Less Likely"),
  [SleepAutoLockNever] = pbl_i18n_noop("Never"),
};

static void prv_sleep_select(OptionMenu *option_menu, int selection, void *context) {
  shell_prefs_set_sleep_auto_lock((SleepAutoLock)selection);
  app_window_stack_remove(&option_menu->window, true /* animated */);
}

static void prv_sleep_menu_push(SettingsPasscodeData *data) {
  const OptionMenuCallbacks callbacks = {
    .select = prv_sleep_select,
  };
  settings_option_menu_push(pbl_i18n_noop("Sleep Auto Lock"), OptionMenuContentType_SingleLine,
                            shell_prefs_get_sleep_auto_lock(), &callbacks,
                            PBL_ARRAY_SIZE(s_sleep_labels), true /* icons_enabled */,
                            s_sleep_labels, data);
}

static void prv_deinit_cb(SettingsCallbacks *context) {
  SettingsPasscodeData *data = (SettingsPasscodeData *)context;
  pbl_i18n_free_all(data);
  app_free(data);
}

static void prv_draw_row_cb(SettingsCallbacks *context, GContext *ctx, const Layer *cell_layer,
                            uint16_t row, bool selected) {
  SettingsPasscodeData *data = (SettingsPasscodeData *)context;
  const bool set = lock_service_is_pin_set();
  const char *title = nullptr;
  const char *subtitle = nullptr;

  switch (row) {
    case PasscodeItemSet:
      title = pbl_i18n_get("Passcode", data);
      subtitle = set ? pbl_i18n_get("Set", data) : pbl_i18n_get("Not set", data);
      break;
    case PasscodeItemDelay:
      title = pbl_i18n_get("Auto Lock", data);
      subtitle = pbl_i18n_get(s_delay_labels[prv_delay_get_index()], data);
      break;
    case PasscodeItemSleep:
      title = pbl_i18n_get("Sleep Auto Lock", data);
      subtitle = (shell_prefs_get_auto_lock_mins() == 0)
                     ? pbl_i18n_get("Off", data)
                     : pbl_i18n_get(s_sleep_labels[shell_prefs_get_sleep_auto_lock()], data);
      break;
    case PasscodeItemLock:
      title = pbl_i18n_get("Lock now", data);
      subtitle = set ? nullptr : pbl_i18n_get("Set a passcode first", data);
      break;
    default:
      pbl_panic();
  }
  menu_cell_basic_draw(ctx, cell_layer, title, subtitle, nullptr);
}

static void prv_select_click_cb(SettingsCallbacks *context, uint16_t row) {
  const bool set = lock_service_is_pin_set();
  switch (row) {
    case PasscodeItemSet:
      if (!set) {
        app_manager_put_launch_system_app(lock_app_get_setup_info());
      }
      break;
    case PasscodeItemDelay:
      prv_delay_menu_push((SettingsPasscodeData *)context);
      break;
    case PasscodeItemSleep:
      // Nothing to choose while Auto Lock is off
      if (shell_prefs_get_auto_lock_mins() != 0) {
        prv_sleep_menu_push((SettingsPasscodeData *)context);
      }
      break;
    case PasscodeItemLock:
      if (set) {
        lock_service_lock();
        app_manager_put_launch_system_app(lock_app_get_app_info());
      }
      break;
    default:
      pbl_panic();
  }
}

static uint16_t prv_num_rows_cb(SettingsCallbacks *context) {
  return PasscodeItem_Count;
}

static Window *prv_init(void) {
  SettingsPasscodeData *data = app_zalloc_check(sizeof(*data));

  data->callbacks = (SettingsCallbacks){
    .deinit = prv_deinit_cb,
    .draw_row = prv_draw_row_cb,
    .select_click = prv_select_click_cb,
    .num_rows = prv_num_rows_cb,
  };

  return settings_window_create(SettingsMenuItemPasscode, &data->callbacks);
}

const SettingsModuleMetadata *settings_passcode_get_info(void) {
  static const SettingsModuleMetadata s_module_info = {
    .name = pbl_i18n_noop("Passcode"),
    .init = prv_init,
  };
  return &s_module_info;
}

#endif // CONFIG_SERVICE_LOCK
