/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include "folder_store.h"

//! Load the launcher folders into the store. Kept apart from phone-synced data.
void folder_store_service_load(FolderStore *store);

//! Save the launcher folders from the store.
void folder_store_service_save(const FolderStore *store);
