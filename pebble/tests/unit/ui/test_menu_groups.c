/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl_test.h>
#include <pebble/ui/menu_groups.h>

// Two items, a line, one item, a title, two items
static const char *const s_headers[] = {nullptr, nullptr, "", "Title", nullptr};

static const char *prv_get_header(uint16_t item, void *context) {
  const char *const *headers = context;
  return headers[item];
}

static MenuGroups s_groups;

PBL_TEST_SETUP(menu_groups) {
  s_groups = (MenuGroups){
    .num_items = 5,
    .get_header = prv_get_header,
    .context = (void *)s_headers,
  };
}

PBL_TEST(menu_groups, items_are_split_into_sections) {
  pbl_test_assert_eq(menu_groups_get_num_sections(&s_groups), 3);
  pbl_test_assert_eq(menu_groups_get_num_rows(&s_groups, 0), 2);
  pbl_test_assert_eq(menu_groups_get_num_rows(&s_groups, 1), 1);
  pbl_test_assert_eq(menu_groups_get_num_rows(&s_groups, 2), 2);
  pbl_test_assert_eq(menu_groups_get_header_height(&s_groups, 0), 0);
  pbl_test_assert_eq(menu_groups_get_header_height(&s_groups, 1), MENU_GROUPS_LINE_H);
  pbl_test_assert_eq(menu_groups_get_header_height(&s_groups, 2), MENU_GROUPS_TITLE_H);
}

PBL_TEST(menu_groups, every_item_has_an_index) {
  for (uint16_t item = 0; item < s_groups.num_items; item++) {
    const MenuIndex index = menu_groups_get_index(&s_groups, item);
    pbl_test_assert_eq(menu_groups_get_item(&s_groups, index), item);
  }
  pbl_test_assert_eq(menu_groups_get_index(&s_groups, 4).section, 2);
  pbl_test_assert_eq(menu_groups_get_index(&s_groups, 4).row, 1);
}

PBL_TEST(menu_groups, title_above_the_first_item) {
  static const char *const s_titled[] = {"Title", nullptr};
  s_groups.context = (void *)s_titled;
  s_groups.num_items = 2;
  pbl_test_assert_eq(menu_groups_get_num_sections(&s_groups), 1);
  pbl_test_assert_eq(menu_groups_get_num_rows(&s_groups, 0), 2);
  pbl_test_assert_eq(menu_groups_get_header_height(&s_groups, 0), MENU_GROUPS_TITLE_H);
}

PBL_TEST(menu_groups, plain_and_empty_lists) {
  s_groups.get_header = nullptr;
  pbl_test_assert_eq(menu_groups_get_num_sections(&s_groups), 1);
  pbl_test_assert_eq(menu_groups_get_num_rows(&s_groups, 0), 5);
  pbl_test_assert_eq(menu_groups_get_header_height(&s_groups, 0), 0);

  s_groups.num_items = 0;
  pbl_test_assert_eq(menu_groups_get_num_sections(&s_groups), 1);
  pbl_test_assert_eq(menu_groups_get_num_rows(&s_groups, 0), 0);
}
