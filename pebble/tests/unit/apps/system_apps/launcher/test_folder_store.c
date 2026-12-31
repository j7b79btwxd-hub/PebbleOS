/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "apps/normal/system/launcher/default/folder_store.h"

#include <pbl_test.h>

static FolderStore s_store;
static const uint8_t s_a[16] = {1};
static const uint8_t s_b[16] = {2};

PBL_TEST(folder_store, folder_goes_with_its_last_app) {
  folder_store_clear(&s_store);
  const int one = folder_store_create(&s_store, "One");
  const int two = folder_store_create(&s_store, "Two");
  pbl_test_assert(folder_store_move_app(&s_store, s_a, one));
  pbl_test_assert(folder_store_move_app(&s_store, s_b, one));

  // Moved to another folder, then taken out
  pbl_test_assert(folder_store_move_app(&s_store, s_a, two));
  pbl_test_assert(s_store.folders[one].used);
  pbl_test_assert(folder_store_move_app(&s_store, s_b, -1));
  pbl_test_assert(!s_store.folders[one].used);
  pbl_test_assert(s_store.folders[two].used);
  pbl_test_assert_eq(folder_store_app_folder(&s_store, s_a), two);
}

PBL_TEST(folder_store, move_to_the_same_folder_keeps_it) {
  folder_store_clear(&s_store);
  const int one = folder_store_create(&s_store, "One");
  pbl_test_assert(folder_store_move_app(&s_store, s_a, one));
  pbl_test_assert(folder_store_move_app(&s_store, s_a, one));
  pbl_test_assert(s_store.folders[one].used);
}

PBL_TEST(folder_store, delete_frees_the_apps) {
  folder_store_clear(&s_store);
  const int one = folder_store_create(&s_store, "One");
  pbl_test_assert(folder_store_move_app(&s_store, s_a, one));
  pbl_test_assert(folder_store_move_app(&s_store, s_b, one));
  folder_store_delete(&s_store, one);
  pbl_test_assert_eq(s_store.num_apps, 0);
  pbl_test_assert_eq(folder_store_app_folder(&s_store, s_a), -1);
}
