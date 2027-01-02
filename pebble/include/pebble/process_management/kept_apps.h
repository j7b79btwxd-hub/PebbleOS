/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stdbool.h>

#include <pbl/util/uuid.h>

//! Room for every row of the launcher
#define KEPT_APPS_MAX 80

//! The apps that the owner keeps on the watch: they are never removed to make room for others.
//! Kept over restarts and app updates.

//! @return False if there is no room for one more
bool kept_apps_set(const Uuid *uuid, bool keep);

bool kept_apps_contains(const Uuid *uuid);

//! @return False if no app is kept
bool kept_apps_any(void);
