/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MENU_FOLDER_NAME_LEN 16
#define MENU_MAX_FOLDERS     8
#define MENU_MAX_ROWS        80

typedef struct {
  char name[MENU_FOLDER_NAME_LEN];
  bool used;
  uint8_t color; //!< an accent color in ARGB8, 0 for the theme's
  int16_t rank;  //!< place in the custom or recent order, or -1. Not stored
} MenuFolder;

typedef struct {
  const char *name;
  int8_t folder; //!< index into the folder array, or -1 for no folder
  bool leads;    //!< above the folders by default
  int16_t rank;  //!< place in the custom or recent order, or -1
} MenuApp;

typedef enum {
  MenuRowWatchface,
  MenuRowFolder,
  MenuRowApp,
} MenuRowKind;

typedef struct {
  MenuRowKind kind;
  int16_t index; //!< folder index for MenuRowFolder, app index for MenuRowApp, else -1
} MenuRow;

typedef enum {
  MenuOrderCustom,       //!< without a rank: apps that lead, folders, then apps
  MenuOrderAlphabetical, //!< folders among the apps
  MenuOrderRecent,       //!< as alphabetical for what was not opened yet
} MenuOrder;

//! Build the menu rows: Watchface first, then what has a rank, by rank. The rest follows A-Z. The
//! alphabetical order has no use for ranks.
//! @return The number of rows written to out, at most max
size_t menu_build_rows(MenuOrder order, const MenuApp *apps, size_t n_apps,
                       const MenuFolder *folders, size_t n_folders, MenuRow *out, size_t max);

//! Case-insensitive alphabetical comparison
int menu_name_compare(const char *a, const char *b);
