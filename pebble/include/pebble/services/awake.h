/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stdbool.h>

#include <pbl/wire/wire.h>

/**
 * @defgroup services_awake Awake state
 * @ingroup services
 * @brief Whether the user is probably looking at the watch.
 *
 * The watch is awake while its light is on, and for as long as the light would be on when
 * something keeps it off, such as a bright room or a mode. Buttons, touches, alerts, shakes and
 * raises wake it. This has nothing to do with the Sleep mode.
 * @{
 */

#ifdef CONFIG_SERVICE_AWAKE

/** @brief Published when the watch wakes or falls asleep, with the new state as a bool datum. */
PBL_WIRE_CHANNEL_DECLARE(awake_chan);

/** @return True if the watch is awake. */
bool awake_is_awake(void);

/**
 * @return True if the watch is awake, for long enough that the user may have seen it. Something
 * they do right as the watch wakes by itself was not meant for what it shows.
 */
bool awake_is_seen(void);

/** @brief The user pressed a button or touched the display. */
void awake_note_use(void);

/** @brief Something asked for the user's attention, e.g. an alert or a shake. */
void awake_note_attention(void);

/** @brief The watch was raised to be read, or lowered. */
void awake_set_raised(bool raised);

/** @brief The user is done, e.g. covered the display. A light that is on keeps it awake. */
void awake_end(void);

#else

static inline bool awake_is_awake(void) {
  return true;
}

static inline bool awake_is_seen(void) {
  return true;
}

static inline void awake_note_use(void) {
}

static inline void awake_note_attention(void) {
}

static inline void awake_set_raised(bool raised) {
  (void)raised;
}

static inline void awake_end(void) {
}

#endif

/** @} */
