/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include <pbl/wire/wire.h>

#include <pebble/core/pebble_tasks.h>
#include <pebble/process_management/app_install_types.h>

/**
 * @defgroup services_app_cache App cache
 * @ingroup services
 * @brief Tracks the applications whose binaries are stored on the watch.
 *
 * Each entry records an app's size, install date, last launch and launch count, persisted in a
 * settings file. When storage runs low, the entries with the lowest priority (least recently
 * installed or launched) are evicted and their binaries deleted; the default watchface and worker
 * and the quick launch apps are only evicted as a last resort, and the apps that the owner keeps
 * (see kept_apps.h) never are. Removing an entry deletes the app's
 * binaries and publishes on @ref app_cache_chan.
 * @{
 */

/**
 * @brief Published when an entry is removed.
 *
 * The data is the @ref AppInstallId of the removed app, cast through @c intptr_t.
 */
PBL_WIRE_CHANNEL_DECLARE(app_cache_chan);

/**
 * @brief Initialize the app cache.
 *
 * Deletes leftover app binaries when no cache file exists and purges orphaned resource files.
 */
void app_cache_init(void);

/**
 * @brief Add an entry for a newly installed app.
 *
 * Schedules an eviction on SysWorkq if free space is now too low.
 *
 * @param app_id App to add.
 * @param total_size Size of the app's binaries, in bytes.
 * @retval 0 Success.
 * @return Negative errno from the settings file on failure.
 */
int app_cache_add_entry(AppInstallId app_id, uint32_t total_size);

/**
 * @brief Remove an app's entry and delete its binaries.
 *
 * @param app_id App to remove.
 * @retval 0 Success.
 * @return Negative errno from the settings file on failure.
 */
int app_cache_remove_entry(AppInstallId app_id);

/**
 * @brief Check whether an app has an entry in the cache.
 *
 * An entry whose binaries are missing from storage is removed.
 *
 * @param app_id App to look up.
 * @return true if the entry exists and the app's binaries are stored.
 */
bool app_cache_entry_exists(AppInstallId app_id);

/**
 * @brief Record a launch of an app.
 *
 * Updates the last launch time and launch count. If the app has no entry, its binaries are
 * deleted.
 *
 * @param app_id Launched app.
 * @retval 0 Success.
 * @return Negative errno from the settings file on failure.
 */
int app_cache_app_launched(AppInstallId app_id);

/**
 * @brief Get when apps were last launched or installed, whichever is later.
 *
 * @param app_ids Apps to look up.
 * @param times Filled with one time per app, 0 if it is not known.
 * @param count Number of apps.
 */
void app_cache_get_last_used(const AppInstallId *app_ids, uint32_t *times, size_t count);

/**
 * @brief Evict apps until at least @p bytes_needed bytes of binaries are freed.
 *
 * @param bytes_needed Number of bytes to free.
 * @retval 0 Success.
 * @retval -EINVAL @p bytes_needed is 0.
 * @return Other negative errno values come from the settings file.
 */
int app_cache_free_up_space(uint32_t bytes_needed);

/**
 * @brief Make room for an app before it is fetched.
 *
 * Evicts apps if there may be too little space. Must be called from SysWorkq.
 *
 * @param app_id App about to be fetched, which is not evicted.
 * @return false if an app of the maximum size may still not fit, as the other apps cannot go.
 */
bool app_cache_make_room(AppInstallId app_id);

/**
 * @brief Clear the whole cache and delete all cached app binaries.
 *
 * Must be called from SysWorkq.
 */
void app_cache_flush(void);

/** @} */
