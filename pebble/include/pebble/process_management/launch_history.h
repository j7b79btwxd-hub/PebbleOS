/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <pbl/util/uuid.h>

//! Number of apps whose last opening is remembered
#define LAUNCH_HISTORY_MAX 80

//! The owner opened an app. Kept over restarts.
void launch_history_record(const Uuid *uuid);

//! @return 0 for the app that was opened last, 1 for the one before, or -1 if it is not known
int launch_history_rank(const Uuid *uuid);
