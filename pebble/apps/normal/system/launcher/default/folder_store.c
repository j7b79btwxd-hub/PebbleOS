/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "folder_store.h"

#include <string.h>

void folder_store_clear(FolderStore *store) {
  memset(store, 0, sizeof(*store));
}

//! @param except Folder that may have the name, or -1
static bool prv_name_taken(const FolderStore *store, const char *name, int except) {
  for (size_t i = 0; i < MENU_MAX_FOLDERS; i++) {
    if ((int)i != except && store->folders[i].used &&
        menu_name_compare(store->folders[i].name, name) == 0) {
      return true;
    }
  }
  return false;
}

int folder_store_create(FolderStore *store, const char *name) {
  if (!name || name[0] == '\0' || prv_name_taken(store, name, -1)) {
    return -1;
  }
  for (size_t i = 0; i < MENU_MAX_FOLDERS; i++) {
    if (!store->folders[i].used) {
      strncpy(store->folders[i].name, name, MENU_FOLDER_NAME_LEN - 1);
      store->folders[i].name[MENU_FOLDER_NAME_LEN - 1] = '\0';
      store->folders[i].used = true;
      return (int)i;
    }
  }
  return -1;
}

bool folder_store_rename(FolderStore *store, int folder, const char *name) {
  if (folder < 0 || folder >= MENU_MAX_FOLDERS || !store->folders[folder].used || !name ||
      name[0] == '\0') {
    return false;
  }
  char cut[MENU_FOLDER_NAME_LEN] = {0};
  strncpy(cut, name, sizeof(cut) - 1);
  if (prv_name_taken(store, cut, folder)) {
    return false;
  }
  memcpy(store->folders[folder].name, cut, sizeof(cut));
  return true;
}

static int prv_find_app(const FolderStore *store, const uint8_t uuid[16]) {
  for (size_t i = 0; i < store->num_apps; i++) {
    if (memcmp(store->apps[i].uuid, uuid, 16) == 0) {
      return (int)i;
    }
  }
  return -1;
}

int folder_store_app_folder(const FolderStore *store, const uint8_t uuid[16]) {
  const int slot = prv_find_app(store, uuid);
  return slot < 0 ? -1 : store->apps[slot].folder;
}

static void prv_remove_entry(FolderStore *store, size_t slot) {
  store->apps[slot] = store->apps[store->num_apps - 1];
  store->num_apps--;
}

void folder_store_delete(FolderStore *store, int folder) {
  if (folder < 0 || folder >= MENU_MAX_FOLDERS) {
    return;
  }
  for (size_t i = store->num_apps; i > 0; i--) {
    if (store->apps[i - 1].folder == folder) {
      prv_remove_entry(store, i - 1);
    }
  }
  memset(&store->folders[folder], 0, sizeof(store->folders[folder]));
}

static void prv_delete_if_empty(FolderStore *store, int folder) {
  for (size_t i = 0; i < store->num_apps; i++) {
    if (store->apps[i].folder == folder) {
      return;
    }
  }
  folder_store_delete(store, folder);
}

bool folder_store_move_app(FolderStore *store, const uint8_t uuid[16], int folder) {
  if (folder >= 0 && (folder >= MENU_MAX_FOLDERS || !store->folders[folder].used)) {
    return false;
  }

  const int slot = prv_find_app(store, uuid);
  if (folder < 0) {
    // Take the app out of its folder by removing its entry
    if (slot >= 0) {
      const int left = store->apps[slot].folder;
      prv_remove_entry(store, (size_t)slot);
      prv_delete_if_empty(store, left);
    }
    return true;
  }

  if (slot >= 0) {
    const int left = store->apps[slot].folder;
    store->apps[slot].folder = (int8_t)folder;
    prv_delete_if_empty(store, left);
    return true;
  }
  if (store->num_apps >= FOLDER_STORE_MAX_APPS) {
    return false;
  }
  FolderStoreApp *entry = &store->apps[store->num_apps++];
  memcpy(entry->uuid, uuid, 16);
  entry->folder = (int8_t)folder;
  return true;
}
