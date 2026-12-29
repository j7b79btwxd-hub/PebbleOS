/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "apps/normal/system/launcher/default/folder_store.h"

#include <pbl/util/size.h>

#include <pbl_test.h>

static FolderStore s_store;

static FolderStoreKey prv_key(uint8_t id) {
  return (FolderStoreKey){.bytes = {id}};
}

static int prv_rank(uint8_t id) {
  const FolderStoreKey key = prv_key(id);
  return folder_store_rank(&s_store, &key);
}

static void prv_order(const uint8_t *ids, size_t count) {
  FolderStoreKey keys[FOLDER_STORE_MAX_ORDER];
  for (size_t i = 0; i < count; i++) {
    keys[i] = prv_key(ids[i]);
  }
  folder_store_set_order(&s_store, keys, count);
}

PBL_TEST(menu_order, default_order) {
  const MenuFolder folders[] = {{"Work", true, 0, -1}, {"Fun", true, 0, -1}};
  const MenuApp apps[] = {
    {"Music", -1, false, -1},
    {"Notifications", -1, true, -1},
    {"Alarms", -1, false, -1},
    {"Golf", 0, false, -1},
  };
  MenuRow rows[MENU_MAX_ROWS];
  pbl_test_assert_eq(menu_build_rows(MenuOrderCustom, apps, 4, folders, 2, rows, MENU_MAX_ROWS), 6);
  pbl_test_assert_eq(rows[0].kind, MenuRowWatchface);
  pbl_test_assert(rows[1].kind == MenuRowApp && rows[1].index == 1);
  pbl_test_assert(rows[2].kind == MenuRowFolder && rows[2].index == 1);
  pbl_test_assert(rows[3].kind == MenuRowFolder && rows[3].index == 0);
  pbl_test_assert(rows[4].kind == MenuRowApp && rows[4].index == 2);
  pbl_test_assert(rows[5].kind == MenuRowApp && rows[5].index == 0);
}

PBL_TEST(menu_order, ranked_rows_come_first) {
  const MenuFolder folders[] = {{"Work", true, 0, 5}};
  const MenuApp apps[] = {
    {"Music", -1, false, 2},
    {"Notifications", -1, true, 7},
    {"Zoo", -1, false, -1},
    {"New", -1, false, -1},
  };
  MenuRow rows[MENU_MAX_ROWS];
  pbl_test_assert_eq(menu_build_rows(MenuOrderCustom, apps, 4, folders, 1, rows, MENU_MAX_ROWS), 6);
  pbl_test_assert_eq(rows[0].kind, MenuRowWatchface);
  pbl_test_assert(rows[1].kind == MenuRowApp && rows[1].index == 0);
  pbl_test_assert(rows[2].kind == MenuRowFolder && rows[2].index == 0);
  pbl_test_assert(rows[3].kind == MenuRowApp && rows[3].index == 1);
  pbl_test_assert(rows[4].kind == MenuRowApp && rows[4].index == 3);
  pbl_test_assert(rows[5].kind == MenuRowApp && rows[5].index == 2);
}

PBL_TEST(menu_order, alphabetical_mixes_folders_and_apps) {
  const MenuFolder folders[] = {{"Work", true, 0, 0}, {"Gone", false, 0, -1}};
  const MenuApp apps[] = {
    {"Zoo", -1, false, 1},
    {"Notifications", -1, true, 3},
    {"alarms", -1, false, 2},
    {"Golf", 0, false, -1},
  };
  MenuRow rows[MENU_MAX_ROWS];
  pbl_test_assert_eq(
      menu_build_rows(MenuOrderAlphabetical, apps, 4, folders, 2, rows, MENU_MAX_ROWS), 5);
  pbl_test_assert_eq(rows[0].kind, MenuRowWatchface);
  pbl_test_assert(rows[1].kind == MenuRowApp && rows[1].index == 2);
  pbl_test_assert(rows[2].kind == MenuRowApp && rows[2].index == 1);
  pbl_test_assert(rows[3].kind == MenuRowFolder && rows[3].index == 0);
  pbl_test_assert(rows[4].kind == MenuRowApp && rows[4].index == 0);
}

PBL_TEST(menu_order, recent_then_alphabetical) {
  const MenuFolder folders[] = {{"Work", true, 0, 1}, {"Fun", true, 0, -1}};
  const MenuApp apps[] = {
    {"Notifications", -1, true, -1},
    {"Zoo", -1, false, 0},
    {"Alarms", -1, false, -1},
  };
  MenuRow rows[MENU_MAX_ROWS];
  pbl_test_assert_eq(menu_build_rows(MenuOrderRecent, apps, 3, folders, 2, rows, MENU_MAX_ROWS), 6);
  pbl_test_assert(rows[1].kind == MenuRowApp && rows[1].index == 1);
  pbl_test_assert(rows[2].kind == MenuRowFolder && rows[2].index == 0);
  pbl_test_assert(rows[3].kind == MenuRowApp && rows[3].index == 2);
  pbl_test_assert(rows[4].kind == MenuRowFolder && rows[4].index == 1);
  pbl_test_assert(rows[5].kind == MenuRowApp && rows[5].index == 0);
}

PBL_TEST(menu_order, others_keep_their_places) {
  folder_store_clear(&s_store);
  prv_order((const uint8_t[]){1, 2, 3, 4}, 4);
  // 2 is not on show, 5 is new
  prv_order((const uint8_t[]){4, 5, 3, 1}, 4);
  pbl_test_assert_eq(prv_rank(4), 0);
  pbl_test_assert_eq(prv_rank(2), 1);
  pbl_test_assert_eq(prv_rank(5), 2);
  pbl_test_assert_eq(prv_rank(3), 3);
  pbl_test_assert_eq(prv_rank(1), 4);
}

PBL_TEST(menu_order, full_order_drops_others) {
  folder_store_clear(&s_store);
  uint8_t ids[FOLDER_STORE_MAX_ORDER];
  for (size_t i = 0; i < PBL_ARRAY_SIZE(ids); i++) {
    ids[i] = (uint8_t)(i + 1);
  }
  prv_order(ids, PBL_ARRAY_SIZE(ids));
  prv_order((const uint8_t[]){200, 1, 201}, 3);
  pbl_test_assert_eq(s_store.num_order, FOLDER_STORE_MAX_ORDER);
  pbl_test_assert_eq(prv_rank(200), 0);
  pbl_test_assert(prv_rank(200) < prv_rank(1) && prv_rank(1) < prv_rank(201));
  pbl_test_assert_eq(prv_rank(2), -1);
  pbl_test_assert_eq(prv_rank(3), -1);
  pbl_test_assert_eq(prv_rank(4), 1);
}

PBL_TEST(menu_order, new_folder_takes_the_place_of_its_app) {
  folder_store_clear(&s_store);
  prv_order((const uint8_t[]){1, 2, 3}, 3);
  const int folder = folder_store_create(&s_store, "One");
  const FolderStoreKey folder_key = folder_store_folder_key(folder);
  const FolderStoreKey two = prv_key(2);
  const FolderStoreKey three = prv_key(3);
  pbl_test_assert(folder_store_move_app(&s_store, two.bytes, folder));
  pbl_test_assert_eq(folder_store_rank(&s_store, &folder_key), 1);
  pbl_test_assert_eq(prv_rank(2), -1);

  // The next one just leaves
  pbl_test_assert(folder_store_move_app(&s_store, three.bytes, folder));
  pbl_test_assert_eq(folder_store_rank(&s_store, &folder_key), 1);
  pbl_test_assert_eq(s_store.num_order, 2);

  // The place goes with the folder
  folder_store_move_app(&s_store, two.bytes, -1);
  folder_store_move_app(&s_store, three.bytes, -1);
  pbl_test_assert_eq(s_store.num_order, 1);
}
