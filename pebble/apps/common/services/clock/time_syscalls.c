/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <time.h>

#include <pbl/kernel/syscall.h>
#include <pbl/kernel/time.h>
#include <pbl/kernel/timezone.h>

#include <pebble/core/pebble_tasks.h>
#include <pebble/process_management/process_manager.h>
#include <pebble/services/clock.h>
#include <pebble/syscalls.h>

#ifdef CONFIG_WATCHFACE_PREVIEWS
static time_t s_app_pose;

void clock_set_app_pose(time_t time) {
  s_app_pose = time;
}

static bool prv_is_posed(void) {
  return s_app_pose != 0 && pebble_task_get_current() == PebbleTask_App;
}
#endif

PBL_SYSCALL(time_t, sys_get_time) {
#ifdef CONFIG_WATCHFACE_PREVIEWS
  if (prv_is_posed()) {
    return s_app_pose;
  }
#endif
  return pbl_realtime();
}

PBL_SYSCALL(void, sys_get_time_ms, (OUT, time_t *, t), (OUT, uint16_t *, out_ms)) {
#ifdef CONFIG_WATCHFACE_PREVIEWS
  if (prv_is_posed()) {
    *t = s_app_pose;
    *out_ms = 0;
    return;
  }
#endif
  uint64_t now_ms = pbl_realtime_ms();

  *t = (time_t)(now_ms / 1000U);
  *out_ms = (uint16_t)(now_ms % 1000U);
}

PBL_SYSCALL(uint64_t, sys_get_ticks) {
  return pbl_uptime_ticks();
}

PBL_SYSCALL(void, sys_copy_timezone_abbr, (OUT_BUF, char *, timezone_abbr, PBL_TZ_LEN),
            (VAL, time_t, time)) {
  pbl_tz_abbr(timezone_abbr, time);
}

PBL_SYSCALL(struct pbl_tm *, sys_gmtime_r, (IN, const time_t *, timep),
            (OUT_BUF, struct pbl_tm *, result, sizeof(*result))) {
  return pbl_gmtime_r(timep, result);
}

PBL_SYSCALL(struct pbl_tm *, sys_localtime_r, (IN, const time_t *, timep),
            (OUT_BUF, struct pbl_tm *, result, sizeof(*result))) {
  pbl_localtime_r(timep, result);
  if (result->tm_isdst > 0 && process_manager_expects_legacy_tm_gmtoff()) {
    result->tm_gmtoff -= pbl_tz_dst_offset();
  }
  return result;
}
