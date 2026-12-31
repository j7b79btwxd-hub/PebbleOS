/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

//! Called on Main when the wrist is quickly turned away and back.
typedef void (*WristFlickHandler)(void);

// Both are called on Main. The accelerometer is only used in between.

#ifdef CONFIG_SERVICE_WRIST_FLICK

//! Listens for flicks, instead of the handler before, unless they are off or low power is on.
void wrist_flick_start(WristFlickHandler handler);

//! Stops listening. Does nothing if another handler took over.
void wrist_flick_stop(WristFlickHandler handler);

#else // !CONFIG_SERVICE_WRIST_FLICK

static inline void wrist_flick_start(WristFlickHandler handler) {
}
static inline void wrist_flick_stop(WristFlickHandler handler) {
}

#endif // CONFIG_SERVICE_WRIST_FLICK
