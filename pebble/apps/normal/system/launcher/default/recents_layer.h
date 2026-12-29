/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <pebble/applib/app_timer.h>
#include <pebble/apps/system/launcher/default/menu_layer.h>
#include <pebble/graphics/animation/animation.h>
#include <pebble/graphics/ui/layer.h>
#include <pebble/graphics/ui/recognizer/touch_nav.h>
#include <pebble/process_management/app_install_types.h>
#include <pebble/process_management/app_menu_data_source.h>
#include <pebble/process_management/recent_apps.h>
#include <pebble/ui/hold_effect.h>
#include <pebble/ui/kino/reel.h>

typedef struct RecentCard {
  AppInstallId id;
  Uuid uuid;
  uint32_t place; //!< where the app was left
  uint8_t *thumb; //!< screenshot, may be NULL
  size_t thumb_len;
  KinoReel *icon; //!< may be NULL
  char name[24];
  int16_t shift; //!< pixels from its place, after another card was removed
} RecentCard;

//! What is above the launcher's first row: the time and a stack of recent apps. Closed, the menu
//! hides most of the stack. Open, the menu moves down and the buttons go through the cards.
typedef struct RecentsLayer {
  Layer layer;
  LauncherMenuLayer *menu;
  RecentCard cards[RECENT_APPS_MAX];
  uint8_t count;
  uint8_t selected; //!< 0 is the most recent app
  bool open;
  bool menu_at_top;
  bool hidden; //!< only show the time
  bool locked; //!< leave all the touches to the menu, as it is being reordered
  //! The menu's highlight, put away while the stack is open
  GColor menu_highlight[MenuLayerColor_Count];
  bool menu_highlight_follows_theme;
  //! Animated, in hundredths: 0 closed to 100 open, and the card in front
  int16_t open_amount;
  int16_t preview_amount; //!< 100 while the first row is selected, for a taller preview
  int16_t position;
  int16_t pull; //!< pixels that the cards are pulled past the last one
  int16_t open_from;
  int16_t preview_from;
  int16_t position_from;
  int16_t pull_from;
  int16_t shift_amount; //!< hundredths of the shift of the cards that are left
  Animation *animation;
  //! A card that is slid to a side, to remove it
  uint8_t slide_card;
  int16_t slide_x;
  int16_t slide_from;
  int16_t slide_to; //!< not 0 once the card is on its way out
  Animation *slide_animation;
  //! A finger moves the menu and the cards: how far they were, and the menu's part of the way
  bool dragging;
  int16_t drag_from;
  int16_t menu_room;
  TouchNavWidgetNode touch_node;
  HoldEffect hold;
  uint8_t held_card;
  const char *title; //!< in place of the time for a moment, or NULL
  AppTimer *title_timer;
  //! The stack opened or closed, so the window has to change its click configuration
  void (*open_changed)(bool open, void *context);
  //! Back, from a swipe over the closed recent apps
  void (*back)(void *context);
  //! A card was held
  void (*card_options)(uint8_t card, void *context);
  void *context;
} RecentsLayer;

void recents_layer_init(RecentsLayer *recents, LauncherMenuLayer *menu,
                        AppMenuDataSource *data_source, bool hidden);

//! Set up the menu to work with the stack, once it was initialized again
void recents_layer_attach_menu(RecentsLayer *recents);

//! Forget an app of the stack
void recents_layer_remove(RecentsLayer *recents, AppInstallId id);

void recents_layer_deinit(RecentsLayer *recents);

//! Open or close the stack. Does nothing without recent apps.
//! @return False if there are no recent apps
bool recents_layer_set_open(RecentsLayer *recents, bool open);

//! Select an older (true) or newer card. The oldest is the last; newer than the first closes.
void recents_layer_step(RecentsLayer *recents, bool older);

//! Show a title in place of the time for a moment, if the first row is out of sight
//! @param title Has to stay valid
void recents_layer_show_title(RecentsLayer *recents, const char *title);

//! Leave more room above the menu while its first row is selected
void recents_layer_set_menu_at_top(RecentsLayer *recents, bool at_top);

//! A card was held for long enough: open its options, once it has its normal size again
void recents_layer_open_options(RecentsLayer *recents, uint8_t card);

//! Launch the app of the selected card
void recents_layer_launch_selected(RecentsLayer *recents);
