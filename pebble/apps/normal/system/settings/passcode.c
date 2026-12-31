/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "passcode.h"

#include "window.h"

#ifdef CONFIG_SERVICE_LOCK

#include <pbl/i18n/i18n.h>
#include <pbl/kernel/fatal.h>

#include <pebble/applib/app_malloc.h>
#include <pebble/apps/system/lock_app.h>
#include <pebble/apps/system/settings/menu.h>
#include <pebble/graphics/ui/menu_layer.h>
#include <pebble/process_management/app_manager.h>
#include <pebble/services/lock.h>

typedef enum {
  PasscodeItemSet,  //!< Set the passcode, or show that it is set
  PasscodeItemLock, //!< Lock the watch now
  PasscodeItem_Count,
} PasscodeItem;

typedef struct {
  SettingsCallbacks callbacks;
} SettingsPasscodeData;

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
