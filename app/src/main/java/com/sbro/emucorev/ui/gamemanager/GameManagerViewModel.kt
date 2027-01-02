// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.gamemanager

import android.app.Application
import android.util.Log
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.sbro.emucorev.core.ConfigOverrides
import com.sbro.emucorev.core.InstallStateBus
import com.sbro.emucorev.core.DeviceGpuInfoProvider
import com.sbro.emucorev.core.GpuDriverCompatibility
import com.sbro.emucorev.core.GpuDriverManager
import com.sbro.emucorev.core.InstalledGpuDriver
import com.sbro.emucorev.core.TitleDefaults
import com.sbro.emucorev.core.VitaCoreConfig
import com.sbro.emucorev.core.VitaCoreConfigRepository
import com.sbro.emucorev.core.VitaGameSettingsRepository
import com.sbro.emucorev.data.AppPreferences
import com.sbro.emucorev.data.InputRemapRepository
import com.sbro.emucorev.data.InstalledGameRepository
import com.sbro.emucorev.data.KeyboardMouseSettings
import com.sbro.emucorev.data.InstalledVitaGame
import com.sbro.emucorev.data.PerformanceStatsPreferences
import com.sbro.emucorev.data.RetroArchShaderSelectionRepository
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.runBlocking

data class GameManagerUiState(
    val games: List<InstalledVitaGame> = emptyList(),
    val selectedTitleId: String? = null,
    val config: VitaCoreConfig = VitaCoreConfig(),
    val defaults: VitaCoreConfig = VitaCoreConfig(),
    val installedGpuDrivers: List<InstalledGpuDriver> = emptyList(),
    val customDriverOverride: String? = null,
    /** The game's own frame generation mode; null follows the general settings. */
    val frameGenerationOverride: String? = null,
    /** Counts the resets: what reads its own file on the screen reads it again. */
    val resets: Int = 0,
    val keyboardMouse: KeyboardMouseSettings? = null,
    val globalKeyboardMouse: KeyboardMouseSettings = KeyboardMouseSettings(),
    val isLoading: Boolean = true
) {
    val selectedGame: InstalledVitaGame?
        get() = games.firstOrNull { it.titleId == selectedTitleId }
}

class GameManagerViewModel(application: Application) : AndroidViewModel(application) {
    private val gameRepository = InstalledGameRepository()
    private val globalRepository = VitaCoreConfigRepository(application)
    private val perGameRepository = VitaGameSettingsRepository(application)
    private val preferences = AppPreferences(application)
    private val gpuDriverManager = GpuDriverManager(application)
    private val profileSaveQueue = Channel<ProfileWriteRequest>(Channel.UNLIMITED)
    // Not the scope of the view model: what was changed right before the screen was left is still written, in order.
    private val profileSaveJob: Job = CoroutineScope(SupervisorJob() + Dispatchers.IO).launch {
        for (request in profileSaveQueue) {
            runCatching { write(request) }.onFailure { Log.e(TAG, "Could not persist settings for ${request.titleId}", it) }
        }
    }

    private val _uiState = MutableStateFlow(GameManagerUiState())
    val uiState: StateFlow<GameManagerUiState> = _uiState.asStateFlow()

    init {
        refresh()
        viewModelScope.launch {
            InstallStateBus.events.collect {
                refresh(_uiState.value.selectedTitleId)
            }
        }
    }

    fun refresh(preferredTitleId: String? = _uiState.value.selectedTitleId) {
        val context = getApplication<Application>()
        viewModelScope.launch(Dispatchers.IO) {
            val games = gameRepository.loadInstalledGames(context)
            val installedGpuDrivers = gpuDriverManager.listInstalledDrivers()
            val selected = preferredTitleId
                ?.takeIf { id -> games.any { it.titleId == id } }
                ?: games.firstOrNull()?.titleId
            // "Defaults" of the selected game: global settings plus its built-in title defaults.
            val defaults = globalRepository.ensureDefaultsPersisted().let { global ->
                selected?.let { TitleDefaults.applyTo(it, global) } ?: global
            }
            val profile = selected?.let(perGameRepository::loadProfile)
            _uiState.value = GameManagerUiState(
                games = games,
                selectedTitleId = selected,
                config = profile?.config ?: defaults,
                defaults = defaults,
                installedGpuDrivers = installedGpuDrivers,
                customDriverOverride = profile?.customDriverOverride,
                frameGenerationOverride = profile?.takeIf { VitaCoreConfig::frameGeneration.name in it.overrides.orEmpty() }
                    ?.config?.frameGeneration,
                resets = _uiState.value.resets,
                keyboardMouse = profile?.keyboardMouse,
                globalKeyboardMouse = preferences.keyboardMouseSettings,
                isLoading = false
            )
        }
    }

    fun selectGame(titleId: String) {
        if (_uiState.value.selectedTitleId == titleId) return
        refresh(titleId)
    }

    fun updateSelected(transform: (VitaCoreConfig) -> VitaCoreConfig) {
        val titleId = _uiState.value.selectedTitleId ?: return
        val before = _uiState.value.config
        val updated = transform(before)
        val driverOverride = _uiState.value.customDriverOverride
        _uiState.value = _uiState.value.copy(
            config = updated
        )
        enqueueProfileWrite(
            ProfileWriteRequest.Save(
                titleId,
                updated,
                driverOverride,
                _uiState.value.keyboardMouse,
                ConfigOverrides.changed(before, updated)
            )
        )
    }

    fun updateSelectedKeyboardMouse(keyboardMouse: KeyboardMouseSettings?) {
        val titleId = _uiState.value.selectedTitleId ?: return
        _uiState.value = _uiState.value.copy(
            keyboardMouse = keyboardMouse
        )
        enqueueProfileWrite(
            ProfileWriteRequest.KeyboardMouse(
                titleId,
                keyboardMouse
            )
        )
    }

    fun selectCustomDriverOverride(driverName: String?) {
        val titleId = _uiState.value.selectedTitleId ?: return
        val defaults = _uiState.value.defaults
        // Inherit and System are always explicit user choices, even if global points at a
        // missing package. A new custom choice must have exact, eligible package evidence.
        if (!driverName.isNullOrBlank() && !GpuDriverCompatibility.resolveSelection(
                defaults.customDriverName, driverName, DeviceGpuInfoProvider.get(getApplication<Application>()),
                _uiState.value.installedGpuDrivers
            ).requestable) return
        val updated = _uiState.value.config.copy(customDriverName = driverName ?: defaults.customDriverName)
        _uiState.value = _uiState.value.copy(
            config = updated,
            customDriverOverride = driverName
        )
        enqueueProfileWrite(
            ProfileWriteRequest.Save(
                titleId,
                updated,
                driverName,
                _uiState.value.keyboardMouse,
                emptySet()
            )
        )
    }

    fun selectFrameGeneration(mode: String?) {
        val titleId = _uiState.value.selectedTitleId ?: return
        val state = _uiState.value
        _uiState.value = state.copy(
            config = state.config.copy(frameGeneration = mode ?: state.defaults.frameGeneration),
            frameGenerationOverride = mode
        )
        enqueueProfileWrite(ProfileWriteRequest.FrameGeneration(titleId, mode))
    }

    /** Everything the tabs of the game offer; only the layout of the buttons has a button of its own for that. */
    fun resetSelectedToGlobal() {
        val titleId = _uiState.value.selectedTitleId ?: return
        val defaults = _uiState.value.defaults
        _uiState.value = _uiState.value.copy(
            config = defaults.copy(gamepadBindings = emptyMap()),
            customDriverOverride = null,
            frameGenerationOverride = null,
            keyboardMouse = null
        )
        enqueueProfileWrite(ProfileWriteRequest.Reset(titleId))
    }

    override fun onCleared() {
        profileSaveQueue.close()
        runBlocking { profileSaveJob.join() }
    }

    private suspend fun write(request: ProfileWriteRequest) = when (request) {
        is ProfileWriteRequest.Save -> perGameRepository.saveProfile(
            request.titleId, request.config, request.customDriverOverride, request.keyboardMouse, request.changed
        )
        is ProfileWriteRequest.KeyboardMouse -> perGameRepository.updateKeyboardMouse(request.titleId, request.keyboardMouse)
        is ProfileWriteRequest.Reset -> {
            val app = getApplication<Application>()
            perGameRepository.reset(request.titleId)
            RetroArchShaderSelectionRepository(app).clearGameOverride(request.titleId)
            PerformanceStatsPreferences(app, request.titleId).use { it.reset() }
            val _ = InputRemapRepository(app).followGlobal(request.titleId)
            _uiState.update { it.copy(resets = it.resets + 1) }
        }
        is ProfileWriteRequest.FrameGeneration -> perGameRepository.setFrameGeneration(request.titleId, request.mode)
    }

    private fun enqueueProfileWrite(request: ProfileWriteRequest) {
        profileSaveQueue.trySend(request)
    }

    private sealed interface ProfileWriteRequest {
        val titleId: String

        data class Save(
            override val titleId: String,
            val config: VitaCoreConfig,
            val customDriverOverride: String?,
            val keyboardMouse: KeyboardMouseSettings?,
            /** What the user touched with this edit. */
            val changed: Set<String>
        ) : ProfileWriteRequest

        data class KeyboardMouse(
            override val titleId: String,
            val keyboardMouse: KeyboardMouseSettings?
        ) : ProfileWriteRequest

        data class Reset(override val titleId: String) : ProfileWriteRequest

        data class FrameGeneration(override val titleId: String, val mode: String?) : ProfileWriteRequest
    }

    private companion object {
        const val TAG = "GameManagerViewModel"
    }
}
