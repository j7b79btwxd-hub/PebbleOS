/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <errno.h>

#include <pbl/drivers/input/touch/driver.h>
#include <pbl/input/input.h>

#include <pbl_test.h>

#define MAX_EVENTS 4

static int s_init_ret;
static int s_enable_ret;
static int s_enable_count;
static int s_disable_count;
static struct pbl_input_event s_events[MAX_EVENTS];
static int s_num_events;

static void prv_record(const struct pbl_input_event *evt, void *user_data) {
  pbl_test_assert(s_num_events < MAX_EVENTS);
  s_events[s_num_events++] = *evt;
}

PBL_INPUT_CALLBACK_DEFINE(prv_record, nullptr);

static int prv_init(const struct pbl_touch *touch) {
  return s_init_ret;
}

static int prv_enable(const struct pbl_touch *touch) {
  s_enable_count++;
  return s_enable_ret;
}

static int prv_disable(const struct pbl_touch *touch) {
  s_disable_count++;
  return 0;
}

static bool s_resting;

static int prv_check_awake(const struct pbl_touch *touch) {
  return s_resting ? -EAGAIN : 0;
}

static int prv_read_regs(const struct pbl_touch *touch, uint8_t reg, uint8_t *buf, uint32_t len) {
  for (uint32_t i = 0; i < len; i++) {
    buf[i] = reg + i;
  }
  return s_resting ? -EAGAIN : 0;
}

static int prv_enable_all_gestures(const struct pbl_touch *touch) {
  return s_resting ? -EAGAIN : 0;
}

static const struct pbl_touch_ops s_rest_ops = {
  .init = prv_init,
  .enable = prv_enable,
  .disable = prv_disable,
  .check_awake = prv_check_awake,
  .read_regs = prv_read_regs,
  .enable_all_gestures = prv_enable_all_gestures,
};

PBL_TOUCH_STATE_DEFINE(s_rest);
static const struct pbl_touch s_rest = PBL_TOUCH_INIT(s_rest, "rest", nullptr, &s_rest_ops);

static const struct pbl_touch_ops s_ops = {
  .init = prv_init,
  .enable = prv_enable,
  .disable = prv_disable,
};

PBL_TOUCH_STATE_DEFINE(s_plain);
static const struct pbl_touch s_plain =
    PBL_TOUCH_INIT(s_plain, "plain", nullptr, &s_ops, .size_x = 200, .size_y = 228);

PBL_TOUCH_STATE_DEFINE(s_inverted);
static const struct pbl_touch s_inverted =
    PBL_TOUCH_INIT(s_inverted, "inverted", nullptr, &s_ops, .size_x = 200, .size_y = 228,
                   .inverted_x = true, .inverted_y = true);

PBL_TOUCH_STATE_DEFINE(s_swapped);
static const struct pbl_touch s_swapped =
    PBL_TOUCH_INIT(s_swapped, "swapped", nullptr, &s_ops, .size_x = 228, .size_y = 200,
                   .inverted_x = true, .swapped_x_y = true);

PBL_TOUCH_STATE_DEFINE(s_absent);
static const struct pbl_touch s_absent = PBL_TOUCH_INIT(s_absent, "absent", nullptr, &s_ops);

const struct pbl_touch *const TOUCH = &s_plain;

PBL_TEST_SETUP(touch_class) {
  s_init_ret = 0;
  s_enable_ret = 0;
  s_enable_count = 0;
  s_disable_count = 0;
  s_num_events = 0;
  pbl_test_assert_eq(pbl_device_init(&s_plain.dev), 0);
  pbl_test_assert_eq(pbl_device_init(&s_inverted.dev), 0);
  pbl_test_assert_eq(pbl_device_init(&s_swapped.dev), 0);
}

static void prv_assert_event(int idx, enum pbl_input_type type, uint16_t code, int32_t value,
                             bool sync) {
  pbl_test_assert_eq(s_events[idx].type, type);
  pbl_test_assert_eq(s_events[idx].code, code);
  pbl_test_assert_eq(s_events[idx].value, value);
  pbl_test_assert_eq((bool)(s_events[idx].sync), (bool)(sync));
}

PBL_TEST(touch_class, users_power_the_touchscreen) {
  pbl_test_assert(!pbl_touch_is_enabled(&s_plain));

  pbl_test_assert_eq(pbl_touch_enable(&s_plain), 0);
  pbl_test_assert_eq(pbl_touch_enable(&s_plain), 0);
  pbl_test_assert_eq(s_enable_count, 1);
  pbl_test_assert(pbl_touch_is_enabled(&s_plain));

  pbl_test_assert_eq(pbl_touch_disable(&s_plain), 0);
  pbl_test_assert_eq(s_disable_count, 0);
  pbl_test_assert_eq(pbl_touch_disable(&s_plain), 0);
  pbl_test_assert_eq(s_disable_count, 1);
  pbl_test_assert(!pbl_touch_is_enabled(&s_plain));

  pbl_test_assert_eq(pbl_touch_disable(&s_plain), -EALREADY);
  pbl_test_assert_eq(s_disable_count, 1);
}

PBL_TEST(touch_class, failed_enable_takes_no_reference) {
  s_enable_ret = -EIO;
  pbl_test_assert_eq(pbl_touch_enable(&s_plain), -EIO);
  pbl_test_assert(!pbl_touch_is_enabled(&s_plain));
  pbl_test_assert_eq(pbl_touch_disable(&s_plain), -EALREADY);
}

PBL_TEST(touch_class, not_ready) {
  s_init_ret = -ENODEV;
  pbl_test_assert_eq(pbl_device_init(&s_absent.dev), -ENODEV);
  pbl_test_assert_eq(pbl_touch_enable(&s_absent), -ENODEV);
  pbl_test_assert_eq(pbl_touch_disable(&s_absent), -ENODEV);
  pbl_test_assert_eq(s_enable_count, 0);
}

PBL_TEST(touch_class, check_awake) {
  pbl_test_assert_eq(pbl_device_init(&s_rest.dev), 0);
  pbl_test_assert_eq(pbl_touch_check_awake(&s_rest), -ENODEV);

  pbl_test_assert_eq(pbl_touch_enable(&s_rest), 0);
  pbl_test_assert_eq(pbl_touch_check_awake(&s_rest), 0);
  s_resting = true;
  pbl_test_assert_eq(pbl_touch_check_awake(&s_rest), -EAGAIN);
  s_resting = false;
  pbl_test_assert_eq(pbl_touch_disable(&s_rest), 0);
}

PBL_TEST(touch_class, check_awake_is_optional) {
  pbl_test_assert_eq(pbl_touch_check_awake(&s_plain), -ENOTSUP);
}

PBL_TEST(touch_class, diagnostics) {
  uint8_t regs[2];

  pbl_test_assert_eq(pbl_device_init(&s_rest.dev), 0);
  pbl_test_assert_eq(pbl_touch_read_regs(&s_rest, 4, regs, sizeof(regs)), -ENODEV);
  pbl_test_assert_eq(pbl_touch_enable_all_gestures(&s_rest), -ENODEV);

  pbl_test_assert_eq(pbl_touch_enable(&s_rest), 0);
  pbl_test_assert_eq(pbl_touch_read_regs(&s_rest, 4, regs, sizeof(regs)), 0);
  pbl_test_assert_eq(regs[0], 4);
  pbl_test_assert_eq(regs[1], 5);
  pbl_test_assert_eq(pbl_touch_enable_all_gestures(&s_rest), 0);
  s_resting = true;
  pbl_test_assert_eq(pbl_touch_read_regs(&s_rest, 4, regs, sizeof(regs)), -EAGAIN);
  s_resting = false;
  pbl_test_assert_eq(pbl_touch_disable(&s_rest), 0);
}

PBL_TEST(touch_class, diagnostics_are_optional) {
  uint8_t reg;

  pbl_test_assert_eq(pbl_touch_read_regs(&s_plain, 0, &reg, sizeof(reg)), -ENOTSUP);
  pbl_test_assert_eq(pbl_touch_enable_all_gestures(&s_plain), -ENOTSUP);
}

PBL_TEST(touch_class, report) {
  struct pbl_touch_sample sample;

  pbl_test_assert_eq(pbl_touch_enable(&s_plain), 0);
  pbl_touch_report(&s_plain, true, 10, 20);

  pbl_test_assert_eq(s_num_events, 3);
  prv_assert_event(0, PBL_INPUT_EV_KEY, PBL_INPUT_BTN_TOUCH, 1, false);
  prv_assert_event(1, PBL_INPUT_EV_ABS, PBL_INPUT_ABS_X, 10, false);
  prv_assert_event(2, PBL_INPUT_EV_ABS, PBL_INPUT_ABS_Y, 20, true);

  pbl_touch_get_last(&s_plain, &sample);
  pbl_test_assert(sample.down);
  pbl_test_assert_eq(sample.x, 10);
  pbl_test_assert_eq(sample.y, 20);

  pbl_test_assert_eq(pbl_touch_disable(&s_plain), 0);
}

PBL_TEST(touch_class, disabled_drops_samples) {
  struct pbl_touch_sample sample;

  pbl_touch_report(&s_plain, true, 10, 20);

  pbl_test_assert_eq(s_num_events, 0);
  pbl_touch_get_last(&s_plain, &sample);
  pbl_test_assert(!sample.down);
}

PBL_TEST(touch_class, report_gesture) {
  pbl_touch_report_gesture(&s_plain, PBL_INPUT_GES_DOUBLE_TAP, 5, 6);

  pbl_test_assert_eq(s_num_events, 3);
  prv_assert_event(0, PBL_INPUT_EV_ABS, PBL_INPUT_ABS_X, 5, false);
  prv_assert_event(1, PBL_INPUT_EV_ABS, PBL_INPUT_ABS_Y, 6, false);
  prv_assert_event(2, PBL_INPUT_EV_GES, PBL_INPUT_GES_DOUBLE_TAP, 0, true);
}

PBL_TEST(touch_class, inverted) {
  pbl_test_assert_eq(pbl_touch_enable(&s_inverted), 0);
  pbl_touch_report(&s_inverted, true, 10, 20);
  pbl_test_assert_eq(pbl_touch_disable(&s_inverted), 0);

  prv_assert_event(1, PBL_INPUT_EV_ABS, PBL_INPUT_ABS_X, 189, false);
  prv_assert_event(2, PBL_INPUT_EV_ABS, PBL_INPUT_ABS_Y, 207, true);
}

PBL_TEST(touch_class, inverted_out_of_range) {
  pbl_test_assert_eq(pbl_touch_enable(&s_inverted), 0);
  pbl_touch_report(&s_inverted, true, 300, 228);
  pbl_test_assert_eq(pbl_touch_disable(&s_inverted), 0);

  prv_assert_event(1, PBL_INPUT_EV_ABS, PBL_INPUT_ABS_X, 0, false);
  prv_assert_event(2, PBL_INPUT_EV_ABS, PBL_INPUT_ABS_Y, 0, true);
}

PBL_TEST(touch_class, swapped_after_inversion) {
  pbl_test_assert_eq(pbl_touch_enable(&s_swapped), 0);
  pbl_touch_report(&s_swapped, true, 10, 20);
  pbl_test_assert_eq(pbl_touch_disable(&s_swapped), 0);

  prv_assert_event(1, PBL_INPUT_EV_ABS, PBL_INPUT_ABS_X, 20, false);
  prv_assert_event(2, PBL_INPUT_EV_ABS, PBL_INPUT_ABS_Y, 217, true);
}

PBL_TEST(touch_class, disable_lifts_last_sample) {
  struct pbl_touch_sample sample;

  pbl_test_assert_eq(pbl_touch_enable(&s_plain), 0);
  pbl_touch_report(&s_plain, true, 1, 2);
  pbl_test_assert_eq(pbl_touch_disable(&s_plain), 0);

  pbl_touch_get_last(&s_plain, &sample);
  pbl_test_assert(!sample.down);
}
