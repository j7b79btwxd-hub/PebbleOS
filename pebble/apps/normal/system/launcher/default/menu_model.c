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

//! Insertion sort of indices by a name chosen per index; the lists are small.
static void prv_sort_indices(size_t *idx, size_t n, const char *(*name_of)(size_t, const void *),
                             const void *ctx) {
  for (size_t i = 1; i < n; i++) {
    size_t cur = idx[i];
    size_t j = i;
    while (j > 0 && menu_name_compare(name_of(idx[j - 1], ctx), name_of(cur, ctx)) > 0) {
      idx[j] = idx[j - 1];
      j--;
    }
    idx[j] = cur;
  }
}

static const char *prv_folder_name(size_t i, const void *ctx) {
  return ((const MenuFolder *)ctx)[i].name;
}

static const char *prv_app_name(size_t i, const void *ctx) {
  return ((const MenuApp *)ctx)[i].name;
}

static int32_t prv_rank(const MenuRow *row, const MenuApp *apps, const MenuFolder *folders) {
  const int16_t rank =
      (row->kind == MenuRowFolder) ? folders[row->index].rank : apps[row->index].rank;
  return (rank < 0) ? INT32_MAX : rank;
}

//! Stable, so rows without a rank stay in the default order
static void prv_sort_rows(MenuRow *rows, size_t n, const MenuApp *apps, const MenuFolder *folders) {
  for (size_t i = 1; i < n; i++) {
    const MenuRow cur = rows[i];
    const int32_t rank = prv_rank(&cur, apps, folders);
    size_t j = i;
    while (j > 0 && prv_rank(&rows[j - 1], apps, folders) > rank) {
      rows[j] = rows[j - 1];
      j--;
    }
    rows[j] = cur;
  }
}

size_t menu_build_rows(const MenuApp *apps, size_t n_apps, const MenuFolder *folders,
                       size_t n_folders, MenuRow *out, size_t max) {
  size_t n = 0;
  if (n == max) {
    return n;
  }
  out[n++] = (MenuRow){.kind = MenuRowWatchface, .index = -1};

  for (size_t i = 0; i < n_apps && n < max; i++) {
    if (apps[i].folder < 0 && apps[i].leads) {
      out[n++] = (MenuRow){.kind = MenuRowApp, .index = (int16_t)i};
    }
  }

  size_t folder_idx[MENU_MAX_FOLDERS];
  size_t nf = 0;
  for (size_t i = 0; i < n_folders && i < MENU_MAX_FOLDERS; i++) {
    if (folders[i].used) {
      folder_idx[nf++] = i;
    }
  }
  prv_sort_indices(folder_idx, nf, prv_folder_name, folders);
  for (size_t i = 0; i < nf && n < max; i++) {
    out[n++] = (MenuRow){.kind = MenuRowFolder, .index = (int16_t)folder_idx[i]};
  }

  size_t app_idx[MENU_MAX_ROWS];
  size_t na = 0;
  for (size_t i = 0; i < n_apps && na < MENU_MAX_ROWS; i++) {
    if (apps[i].folder < 0 && !apps[i].leads) {
      app_idx[na++] = i;
    }
  }
  prv_sort_indices(app_idx, na, prv_app_name, apps);
  for (size_t i = 0; i < na && n < max; i++) {
    out[n++] = (MenuRow){.kind = MenuRowApp, .index = (int16_t)app_idx[i]};
  }
  prv_sort_rows(&out[1], n - 1, apps, folders);
  return n;
}
