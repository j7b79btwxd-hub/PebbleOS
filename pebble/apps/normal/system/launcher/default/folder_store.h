/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include "menu_model.h"

#include <stdbool.h>
#include <stdint.h>

#define FOLDER_STORE_MAX_APPS 64
//! Room for every row of the launcher
#define FOLDER_STORE_MAX_ORDER 90

static_assert(FOLDER_STORE_MAX_ORDER >= MENU_MAX_ROWS + MENU_MAX_FOLDERS);

//! Which folder an app is in. Kept apart from anything synced with the phone.
typedef struct {
  uint8_t uuid[16];
  int8_t folder; //!< index into folders
} FolderStoreApp;

//! An app or a folder in the owner's order
typedef struct {
  uint8_t bytes[16]; //!< the UUID of an app, see folder_store_folder_key() for a folder
} FolderStoreKey;

//! The folders, and how the launcher shows its rows
typedef struct {
  uint8_t menu_order; //!< a MenuOrder
  bool hide_recent_apps;
  MenuFolder folders[MENU_MAX_FOLDERS];
  uint8_t num_apps;
  FolderStoreApp apps[FOLDER_STORE_MAX_APPS];
  uint8_t num_order;
  FolderStoreKey order[FOLDER_STORE_MAX_ORDER]; //!< the custom order, one list for the launcher and
                                                //!< the folders
} FolderStore;

//! Empty store: no folders, no assignments
void folder_store_clear(FolderStore *store);

//! Create a folder in the first free slot. Names are trimmed to MENU_FOLDER_NAME_LEN - 1.
//! @return The folder index, or -1 if the name is empty, a duplicate (case-insensitive) or
//!         there is no free slot
int folder_store_create(FolderStore *store, const char *name);

//! Rename a folder. Names are cut to MENU_FOLDER_NAME_LEN - 1.
//! @return False if the folder is not in use, or the name is empty or another folder's
bool folder_store_rename(FolderStore *store, int folder, const char *name);

//! @return The folder index the app is in, or -1 for no folder
int folder_store_app_folder(const FolderStore *store, const uint8_t uuid[16]);

//! Delete a folder. Its apps are in no folder after.
void folder_store_delete(FolderStore *store, int folder);

//! Put an app in a folder, or take it out with folder -1. The folder it leaves is deleted if that
//! was its last app. A new folder takes the app's place in the order.
//! @return False if the folder is not in use, or the store has no room for another assignment
bool folder_store_move_app(FolderStore *store, const uint8_t uuid[16], int folder);

FolderStoreKey folder_store_folder_key(int folder);

//! @return The place in the owner's order, or -1 if it was never ordered
int folder_store_rank(const FolderStore *store, const FolderStoreKey *key);

//! Put these apps and folders in this order. The others keep their places.
void folder_store_set_order(FolderStore *store, const FolderStoreKey *keys, size_t count);
