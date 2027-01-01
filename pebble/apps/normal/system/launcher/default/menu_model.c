/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "menu_model.h"

static int prv_lower(int c) {
  return (c >= 'A' && c <= 'Z') ? c + ('a' - 'A') : c;
}

int menu_name_compare(const char *a, const char *b) {
  while (*a && prv_lower((unsigned char)*a) == prv_lower((unsigned char)*b)) {
    a++;
    b++;
  }
  return prv_lower((unsigned char)*a) - prv_lower((unsigned char)*b);
}

//! What the rows are sorted by: the rank, then the group, then the name
typedef struct {
  int32_t rank;
  int32_t group;
  const char *name;
} SortKey;

static SortKey prv_sort_key(MenuOrder order, const MenuRow *row, const MenuApp *apps,
                            const MenuFolder *folders) {
  const bool is_folder = (row->kind == MenuRowFolder);
  const MenuFolder *folder = is_folder ? &folders[row->index] : nullptr;
  const MenuApp *app = is_folder ? nullptr : &apps[row->index];
  const int16_t rank = is_folder ? folder->rank : app->rank;
  SortKey key = {
    .rank = (rank < 0 || order == MenuOrderAlphabetical) ? INT32_MAX : rank,
    .name = is_folder ? folder->name : app->name,
  };
  if (order == MenuOrderCustom && (is_folder || !app->leads)) {
    key.group = is_folder ? 1 : 2;
  }
  return key;
}

static bool prv_is_after(const SortKey *a, const SortKey *b) {
  if (a->rank != b->rank) {
    return a->rank > b->rank;
  }
  if (a->group != b->group) {
    return a->group > b->group;
  }
  return menu_name_compare(a->name, b->name) > 0;
}

//! Insertion sort; the lists are small
static void prv_sort_rows(MenuOrder order, MenuRow *rows, size_t n, const MenuApp *apps,
                          const MenuFolder *folders) {
  for (size_t i = 1; i < n; i++) {
    const MenuRow cur = rows[i];
    const SortKey key = prv_sort_key(order, &cur, apps, folders);
    size_t j = i;
    for (; j > 0; j--) {
      const SortKey before = prv_sort_key(order, &rows[j - 1], apps, folders);
      if (!prv_is_after(&before, &key)) {
        break;
      }
      rows[j] = rows[j - 1];
    }
    rows[j] = cur;
  }
}

size_t menu_build_rows(MenuOrder order, const MenuApp *apps, size_t n_apps,
                       const MenuFolder *folders, size_t n_folders, MenuRow *out, size_t max) {
  size_t n = 0;
  if (n == max) {
    return n;
  }
  out[n++] = (MenuRow){.kind = MenuRowWatchface, .index = -1};
  for (size_t i = 0; i < n_folders && n < max; i++) {
    if (folders[i].used) {
      out[n++] = (MenuRow){.kind = MenuRowFolder, .index = (int16_t)i};
    }
  }
  for (size_t i = 0; i < n_apps && n < max; i++) {
    if (apps[i].folder < 0) {
      out[n++] = (MenuRow){.kind = MenuRowApp, .index = (int16_t)i};
    }
  }
  prv_sort_rows(order, &out[1], n - 1, apps, folders);
  return n;
}
