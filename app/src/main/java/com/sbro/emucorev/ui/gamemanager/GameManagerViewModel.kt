// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.gamemanager

import android.app.Application
import android.util.Log
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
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
import com.sbro.emucorev.data.InstalledGameRepository
import com.sbro.emucorev.data.KeyboardMouseSettings
import com.sbro.emucorev.data.InstalledVitaGame
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.cancelAndJoin
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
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
    val hasCustomProfile: Boolean = false,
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
    private val latestProfileWrites = linkedMapOf<String, ProfileWriteRequest>()
    private var profileSaveJob: Job

    private val _uiState = MutableStateFlow(GameManagerUiState())
    val uiState: StateFlow<GameManagerUiState> = _uiState.asStateFlow()

    init {
        profileSaveJob = viewModelScope.launch(Dispatchers.IO) {
            for (request in profileSaveQueue) {
                runCatching {
                    when (request) {
                        is ProfileWriteRequest.Save -> perGameRepository.saveProfile(
                            request.titleId,
                            request.config,
                            request.customDriverOverride,
                            request.keyboardMouse
                        )
                        is ProfileWriteRequest.KeyboardMouse -> perGameRepository.updateKeyboardMouse(
                            request.titleId,
                            request.config,
                            request.customDriverOverride,
                            request.keyboardMouse
                        )
                        is ProfileWriteRequest.Reset -> perGameRepository.reset(request.titleId)
                        is ProfileWriteRequest.FrameGeneration -> perGameRepository.setFrameGeneration(request.titleId, request.mode)
                    }
                }.onFailure { error ->
                    Log.e(TAG, "Could not persist settings for ${request.titleId}", error)
                }
            }
        }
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
                hasCustomProfile = selected?.let(perGameRepository::hasCustomConfig) == true,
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
        val updated = transform(_uiState.value.config)
        val driverOverride = _uiState.value.customDriverOverride
        _uiState.value = _uiState.value.copy(
            config = updated,
            hasCustomProfile = true
        )
        enqueueProfileWrite(
            ProfileWriteRequest.Save(
                titleId,
                updated,
                driverOverride,
                _uiState.value.keyboardMouse
            )
        )
    }

    fun updateSelectedKeyboardMouse(keyboardMouse: KeyboardMouseSettings?) {
        val titleId = _uiState.value.selectedTitleId ?: return
        val hadCustomProfile = _uiState.value.hasCustomProfile
        _uiState.value = _uiState.value.copy(
            keyboardMouse = keyboardMouse,
            hasCustomProfile = keyboardMouse != null || hadCustomProfile ||
                perGameRepository.hasCustomConfig(titleId)
        )
        enqueueProfileWrite(
            ProfileWriteRequest.KeyboardMouse(
                titleId,
                _uiState.value.config,
                _uiState.value.customDriverOverride,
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
            customDriverOverride = driverName,
            hasCustomProfile = true
        )
        enqueueProfileWrite(
            ProfileWriteRequest.Save(
                titleId,
                updated,
                driverName,
                _uiState.value.keyboardMouse
            )
        )
    }

    fun selectFrameGeneration(mode: String?) {
        val titleId = _uiState.value.selectedTitleId ?: return
        val state = _uiState.value
        _uiState.value = state.copy(
            config = state.config.copy(frameGeneration = mode ?: state.defaults.frameGeneration),
            frameGenerationOverride = mode,
            hasCustomProfile = mode != null || state.hasCustomProfile
        )
        enqueueProfileWrite(ProfileWriteRequest.FrameGeneration(titleId, mode))
    }

    fun resetSelectedToGlobal() {
        val titleId = _uiState.value.selectedTitleId ?: return
        val defaults = _uiState.value.defaults
        _uiState.value = _uiState.value.copy(
            config = defaults,
            customDriverOverride = null,
            frameGenerationOverride = null,
            hasCustomProfile = false,
            keyboardMouse = null
        )
        enqueueProfileWrite(ProfileWriteRequest.Reset(titleId))
    }

    override fun onCleared() {
        profileSaveQueue.cancel()
        runBlocking { profileSaveJob.cancelAndJoin() }
        latestProfileWrites.values.forEach { request ->
            runCatching {
                when (request) {
                    is ProfileWriteRequest.Save -> perGameRepository.saveProfile(
                        request.titleId,
                        request.config,
                        request.customDriverOverride,
                        request.keyboardMouse
                    )
                    is ProfileWriteRequest.KeyboardMouse -> perGameRepository.updateKeyboardMouse(
                        request.titleId,
                        request.config,
                        request.customDriverOverride,
                        request.keyboardMouse
                    )
                    is ProfileWriteRequest.Reset -> perGameRepository.reset(request.titleId)
                    is ProfileWriteRequest.FrameGeneration -> perGameRepository.setFrameGeneration(request.titleId, request.mode)
                }
            }.onFailure { error ->
                Log.e(TAG, "Could not flush settings for ${request.titleId}", error)
            }
        }
    }

    private fun enqueueProfileWrite(request: ProfileWriteRequest) {
        latestProfileWrites[request.titleId] = request
        profileSaveQueue.trySend(request)
    }

    private sealed interface ProfileWriteRequest {
        val titleId: String

        data class Save(
            override val titleId: String,
            val config: VitaCoreConfig,
            val customDriverOverride: String?,
            val keyboardMouse: KeyboardMouseSettings?
        ) : ProfileWriteRequest

        data class KeyboardMouse(
            override val titleId: String,
            val config: VitaCoreConfig,
            val customDriverOverride: String?,
            val keyboardMouse: KeyboardMouseSettings?
        ) : ProfileWriteRequest

        data class Reset(override val titleId: String) : ProfileWriteRequest

        data class FrameGeneration(override val titleId: String, val mode: String?) : ProfileWriteRequest
    }

    private companion object {
        const val TAG = "GameManagerViewModel"
    }
}
