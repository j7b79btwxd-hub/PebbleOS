/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "folder_store_service.h"

#include <string.h>

#include <pbl/util/math.h>

#include <pebble/services/persist.h>

//! Persist store for launcher folders, not synced with the phone
static const Uuid s_folder_store_uuid = {
  0x5e, 0x91, 0x2a, 0x47, 0x0b, 0xc3, 0x4d, 0x8e, 0x9a, 0x14, 0x6f, 0x25, 0xd7, 0x83, 0xe0, 0x6b,
};

#define KEY_HEADER   1
#define KEY_COLORS   2
#define KEY_APP_BASE 100

typedef struct {
  char name[MENU_FOLDER_NAME_LEN];
  bool used;
} FolderRecord;

typedef struct {
  FolderRecord folders[MENU_MAX_FOLDERS];
  uint8_t num_apps;
} FolderStoreHeader;

static void prv_load(FolderStore *store) {
  FolderStoreHeader header;
  if (persist_service_get(&s_folder_store_uuid, KEY_HEADER, &header, sizeof(header)) != 0) {
    return;
  }
  // Folders from before they had colors have none stored
  uint8_t colors[MENU_MAX_FOLDERS];
  if (persist_service_get(&s_folder_store_uuid, KEY_COLORS, colors, sizeof(colors)) != 0) {
    memset(colors, 0, sizeof(colors));
  }
  for (size_t i = 0; i < MENU_MAX_FOLDERS; i++) {
    MenuFolder *folder = &store->folders[i];
    memcpy(folder->name, header.folders[i].name, sizeof(folder->name));
    folder->used = header.folders[i].used;
    folder->color = colors[i];
  }
  const uint8_t count = PBL_MIN(header.num_apps, FOLDER_STORE_MAX_APPS);
  for (uint8_t i = 0; i < count; i++) {
    if (persist_service_get(&s_folder_store_uuid, KEY_APP_BASE + i, &store->apps[i],
                            sizeof(store->apps[i])) != 0) {
      break;
    }
    store->num_apps = (uint8_t)(i + 1);
  }
}

void folder_store_service_load(FolderStore *store) {
  folder_store_clear(store);
  persist_service_client_open(&s_folder_store_uuid);
  prv_load(store);
  persist_service_client_close(&s_folder_store_uuid);
}

void folder_store_service_save(const FolderStore *store) {
  persist_service_client_open(&s_folder_store_uuid);
  FolderStoreHeader header;
  uint8_t colors[MENU_MAX_FOLDERS];
  for (size_t i = 0; i < MENU_MAX_FOLDERS; i++) {
    const MenuFolder *folder = &store->folders[i];
    memcpy(header.folders[i].name, folder->name, sizeof(folder->name));
    header.folders[i].used = folder->used;
    colors[i] = folder->color;
  }
  header.num_apps = store->num_apps;
  persist_service_set(&s_folder_store_uuid, KEY_HEADER, &header, sizeof(header));
  persist_service_set(&s_folder_store_uuid, KEY_COLORS, colors, sizeof(colors));
  for (uint8_t i = 0; i < store->num_apps; i++) {
    persist_service_set(&s_folder_store_uuid, KEY_APP_BASE + i, &store->apps[i],
                        sizeof(store->apps[i]));
  }
  // Entries after the last app are left from when there were more
  for (uint32_t i = store->num_apps; i < FOLDER_STORE_MAX_APPS; i++) {
    if (persist_service_delete(&s_folder_store_uuid, KEY_APP_BASE + i) != 0) {
      break;
    }
  }
  persist_service_client_close(&s_folder_store_uuid);
}
