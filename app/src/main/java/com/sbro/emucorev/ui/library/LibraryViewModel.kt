// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.library

import android.app.Application
import android.content.Context
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.sbro.emucorev.core.EmulatorStorage
import com.sbro.emucorev.core.PlayTimeRepository
import com.sbro.emucorev.core.InstallStateBus
import com.sbro.emucorev.data.AppPreferences
import com.sbro.emucorev.data.InstalledGameRepository
import com.sbro.emucorev.data.InstalledVitaGame
import com.sbro.emucorev.ui.common.warmCachedGameCoverArt
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

data class LibraryUiState(
    val items: List<InstalledVitaGame> = emptyList(),
    val query: String = "",
    val isLoading: Boolean = true,
    val artworkVersion: Long = 0L,
    val recentTitleId: String? = null,
    val recentItems: List<InstalledVitaGame> = emptyList(),
    val sortOption: LibrarySortOption = LibrarySortOption.TITLE_ASC,
    val isSorting: Boolean = false,
    /** The selected storage (for example an SD card) is missing, so an empty library is not real. */
    val storageUnavailable: Boolean = false
)

private const val MAX_RECENT_ITEMS = 8

class LibraryViewModel(application: Application) : AndroidViewModel(application) {

    private val repository = InstalledGameRepository()
    private var allItems: List<InstalledVitaGame> = emptyList()
    private val playTimeRepository = PlayTimeRepository(application)
    private var recentTitleIds: List<String> = emptyList()
    private val appPreferences = AppPreferences(application)
    private var sortMetadata: Map<String, LibraryGameSortMetadata> = emptyMap()
    private var sizesLoaded = false
    private var refreshJob: Job? = null
    @Volatile private var folderState: Int? = null
    private var sizeJob: Job? = null
    private val uiPreferences = application.getSharedPreferences("emucorev_library_ui", Context.MODE_PRIVATE)

    private val _uiState = MutableStateFlow(LibraryUiState(
        sortOption = LibrarySortOption.fromPreferenceValue(uiPreferences.getString("sort_option", null))
    ))
    val uiState: StateFlow<LibraryUiState> = _uiState.asStateFlow()

    init {
        refresh()
        viewModelScope.launch {
            InstallStateBus.events.collect {
                refresh()
            }
        }
    }

    /** The screen is shown again: games copied by hand in the meantime appear by themselves. */
    fun refreshIfChanged() {
        val known = folderState ?: return // the first look is still on its way
        viewModelScope.launch {
            val now = withContext(Dispatchers.IO) { repository.stateOfFolder(getApplication()) }
            if (now != known) refresh()
        }
    }

    fun refresh() {
        val context = getApplication<Application>()
        refreshJob?.cancel()
        sizeJob?.cancel()
        refreshJob = viewModelScope.launch {
            val storageUnavailable = withContext(Dispatchers.IO) { EmulatorStorage.isStorageUnavailable(context) }
            _uiState.value = _uiState.value.copy(isLoading = true, isSorting = false, storageUnavailable = storageUnavailable)
            val snapshot = withContext(Dispatchers.IO) {
                folderState = repository.stateOfFolder(context)
                val games = repository.loadInstalledGames(context)
                val metadata = games.associate { it.titleId to readInstalledGameSortMetadata(it, includeSize = false) }
                val clearedAt = appPreferences.recentClearedAt
                val recent = (appPreferences.recentGameIds +
                    playTimeRepository.loadSessions().filter { it.startedAt > clearedAt }
                        .sortedByDescending { it.startedAt }.map { it.titleId })
                    .distinctBy { it.lowercase() }
                Triple(games, metadata, recent)
            }
            allItems = snapshot.first
            sortMetadata = snapshot.second
            recentTitleIds = snapshot.third
            sizesLoaded = false
            // Reuse the current image key across a list refresh; cache identity changes are
            // managed by the cover repository itself, not by catalog/list publication.
            val artworkVersion = _uiState.value.artworkVersion
            var published = false
            while (!published) {
                val state = _uiState.value
                val titleIds = startupVisibleTitleIds(
                    allItems = allItems,
                    query = state.query,
                    sortOption = state.sortOption,
                    sortMetadata = sortMetadata
                )
                warmStartupCoverArtBeforePublish(
                    titleIds = titleIds,
                    artworkVersion = artworkVersion,
                    warmCached = { ids, version ->
                        warmCachedGameCoverArt(context, ids, version)
                    },
                    publish = {
                        val latest = _uiState.value
                        val latestTitleIds = startupVisibleTitleIds(
                            allItems = allItems,
                            query = latest.query,
                            sortOption = latest.sortOption,
                            sortMetadata = sortMetadata
                        )
                        if (titleIds == latestTitleIds) {
                            _uiState.value = _uiState.value.copy(isLoading = false, artworkVersion = artworkVersion)
                            publishState(artworkVersion = artworkVersion)
                            published = true
                        }
                    }
                )
            }
            if (_uiState.value.sortOption.requiresSize) loadInstalledSizes()
        }
    }

    fun updateSortOption(option: LibrarySortOption) {
        uiPreferences.edit().putString("sort_option", option.name).apply()
        sizeJob?.cancel()
        _uiState.value = _uiState.value.copy(sortOption = option, isSorting = false)
        publishState()
        if (option.requiresSize && !sizesLoaded && !_uiState.value.isLoading) loadInstalledSizes()
    }

    private fun loadInstalledSizes() {
        if (allItems.isEmpty()) return
        val games = allItems
        _uiState.value = _uiState.value.copy(isSorting = true)
        sizeJob = viewModelScope.launch {
            sortMetadata = withContext(Dispatchers.IO) {
                games.associate { game ->
                    game.titleId to readInstalledGameSortMetadata(game, includeSize = true) { coroutineContext.ensureActive() }
                }
            }
            sizesLoaded = true
            _uiState.value = _uiState.value.copy(isSorting = false)
            publishState()
        }
    }

    fun deleteInstalledGame(titleId: String, onComplete: (Boolean) -> Unit) {
        val context = getApplication<Application>()
        viewModelScope.launch {
            val deleted = withContext(Dispatchers.IO) { repository.deleteByTitleId(context, titleId) }
            if (deleted) {
                allItems = allItems.filterNot { it.titleId.equals(titleId, ignoreCase = true) }
                publishState()
                InstallStateBus.notifyCompleted()
            }
            onComplete(deleted)
        }
    }

    fun clearRecentGames() {
        appPreferences.clearRecentGames()
        recentTitleIds = emptyList()
        publishState()
    }

    fun updateQuery(query: String) {
        _uiState.value = _uiState.value.copy(query = query)
        publishState()
    }

    private fun publishState(artworkVersion: Long = _uiState.value.artworkVersion) {
        if (_uiState.value.isLoading && _uiState.value.items.isEmpty()) return
        val state = _uiState.value
        val filteredItems = filterAndSortLibraryItems(
            allItems = allItems,
            query = state.query,
            sortOption = state.sortOption,
            sortMetadata = sortMetadata
        )
        _uiState.value = _uiState.value.copy(
            items = filteredItems,
            artworkVersion = artworkVersion,
            recentTitleId = recentTitleIds.firstOrNull { id ->
                filteredItems.any { it.titleId.equals(id, ignoreCase = true) }
            },
            recentItems = recentTitleIds.mapNotNull { id ->
                filteredItems.firstOrNull { it.titleId.equals(id, ignoreCase = true) }
            }.take(MAX_RECENT_ITEMS)
        )
    }
}
