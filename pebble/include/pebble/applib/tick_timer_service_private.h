/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <pbl/wire/wire.h>

#include <pebble/applib/tick_timer_service.h>
#include <pebble/core/pebble_tasks.h>

typedef struct TickTimerServiceState {
  TickHandler handler;
  TimeUnits tick_units;
  bool first_tick;
  bool last_is_24h;
  bool is_posed; //!< ignores the ticks, see tick_timer_service_pose()
  struct pbl_tm last_time;

  struct pbl_wire_subscriber subscriber;
} TickTimerServiceState;

void tick_timer_service_state_init(TickTimerServiceState *state);

//! @internal
//! resets the Main task's tick timer handler
void tick_timer_service_init(void);

//! @internal
//! de-register the tick timer handler
void tick_timer_service_reset(void);

//! @internal
//! Tick the app at the time that sys_get_time() gives, and ignore the real ticks or stop doing so.
//! Called on the app task.
//! @param data Not NULL to ignore them
void tick_timer_service_pose(void *data);
