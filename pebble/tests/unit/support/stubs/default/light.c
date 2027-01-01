/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <stdbool.h>
#include <stdint.h>

#include <pbl/kernel/compiler.h>

void PBL_WEAK light_enable_alert(void) {
}

void PBL_WEAK light_enable_interaction(bool user_initiated) {
}

void PBL_WEAK light_system_color_request(void) {
}

void PBL_WEAK light_system_color_release(void) {
}

void PBL_WEAK light_set_dark_threshold(uint32_t threshold) {
}

void PBL_WEAK light_set_fine_levels(bool enable) {
}

void PBL_WEAK light_set_low_levels(bool enable) {
}

void PBL_WEAK light_set_smooth(bool enable) {
}

void PBL_WEAK light_handle_motion(void) {
}

void PBL_WEAK light_handle_movement(void) {
}

void PBL_WEAK light_update_wake_gesture(void) {
}
