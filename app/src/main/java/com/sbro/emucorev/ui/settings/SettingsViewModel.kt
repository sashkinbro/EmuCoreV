// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.settings

import com.sbro.emucorev.core.MotionKind
import com.sbro.emucorev.core.AnimationSpeeds
import android.app.Application
import android.net.Uri
import android.util.Log
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.jakewharton.processphoenix.ProcessPhoenix
import com.sbro.emucorev.core.AppUpdateRelease
import com.sbro.emucorev.core.AppUpdateRepository
import com.sbro.emucorev.core.AndroidTouchHaptics
import com.sbro.emucorev.core.AndroidTouchHaptics.ButtonPhase
import com.sbro.emucorev.core.EmulatorStorage
import com.sbro.emucorev.core.GpuDriverCatalogRepository
import com.sbro.emucorev.core.GpuDriverManager
import com.sbro.emucorev.core.InstallStateBus
import com.sbro.emucorev.core.InstalledGpuDriver
import com.sbro.emucorev.core.NativeLibraryLoader
import com.sbro.emucorev.core.DeviceGpuInfoProvider
import com.sbro.emucorev.core.GpuDriverCompatibility
import com.sbro.emucorev.core.RemoteGpuDriver
import com.sbro.emucorev.core.SettingsBackupRepository
import com.sbro.emucorev.core.vendor
import com.sbro.emucorev.core.StorageMigrationProgress
import com.sbro.emucorev.core.VitaCoreConfig
import com.sbro.emucorev.core.VitaCoreConfigRepository
import com.sbro.emucorev.core.VitaStorageLocation
import com.sbro.emucorev.core.VibrationTestController
import com.sbro.emucorev.data.AppLanguage
import com.sbro.emucorev.data.AppPreferences
import com.sbro.emucorev.data.AppSettingsReset
import com.sbro.emucorev.data.AppFont
import com.sbro.emucorev.data.CustomizationFileStore
import com.sbro.emucorev.data.CustomizationPreferences
import com.sbro.emucorev.data.CustomizationSettings
import com.sbro.emucorev.data.CoverArtRepository
import com.sbro.emucorev.data.CoverCacheClearResult
import com.sbro.emucorev.data.DrawerItemId
import com.sbro.emucorev.data.DrawerVisualStyle
import com.sbro.emucorev.data.GameMenuLayoutStyle
import com.sbro.emucorev.data.TouchControlPressEffect
import com.sbro.emucorev.data.TouchControlVisualStyle
import com.sbro.emucorev.data.TrophySoundMode
import com.sbro.emucorev.data.TrophySoundRepository
import com.sbro.emucorev.data.TrophySoundSettings
import com.sbro.emucorev.data.TrophySoundSelectionResult
import com.sbro.emucorev.core.TrophySoundPlayer
import com.sbro.emucorev.ui.common.clearCoverImageMemoryCache
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.cancelAndJoin
import kotlinx.coroutines.delay
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withContext
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.flow.updateAndGet
import kotlinx.coroutines.launch

data class SettingsUiState(
    val storagePath: String = "",
    val storageLocations: List<VitaStorageLocation> = emptyList(),
    val coreConfig: VitaCoreConfig = VitaCoreConfig(),
    val installedGpuDrivers: List<InstalledGpuDriver> = emptyList(),
    val remoteGpuDrivers: List<RemoteGpuDriver> = emptyList(),
    val gpuDriverCatalogLoading: Boolean = false,
    val gpuDriverCatalogError: String? = null,
    val gpuDriverDownloads: Map<String, Float> = emptyMap(),
    val storageChangeInProgress: Boolean = false,
    val storageMigration: StorageMigrationUiState = StorageMigrationUiState(),
    val appLanguage: AppLanguage = AppLanguage.SYSTEM,
    val confirmSaveStateActions: Boolean = true,
    val showEmulationQuickBar: Boolean = false,
    val customization: CustomizationSettings = CustomizationSettings(),
    val trophySound: TrophySoundSettings = TrophySoundSettings(),
    val trophySoundError: Boolean = false,
    val appUpdate: AppUpdateUiState = AppUpdateUiState(),
    val cacheSizeBytes: Long = 0L,
    val gpuDriverPackagesLoaded: Boolean = false
)

data class StorageMigrationUiState(
    val visible: Boolean = false,
    val copiedFiles: Int = 0,
    val skippedFiles: Int = 0,
    val totalFiles: Int = 0,
    val currentPath: String? = null,
    val errorMessage: String? = null
) {
    val progress: Float
        get() = if (totalFiles > 0) {
            (copiedFiles + skippedFiles).toFloat() / totalFiles.toFloat()
        } else {
            0f
        }
}

data class AppUpdateUiState(
    val releaseHistory: List<AppUpdateRelease> = emptyList(),
    val historyLoading: Boolean = false,
    val historyErrorMessage: String? = null
)

class SettingsViewModel(application: Application) : AndroidViewModel(application) {

    private val preferences = AppPreferences(application)
    private val customizationPreferences = CustomizationPreferences(application)
    private val customizationFileStore = CustomizationFileStore(application)
    private val trophySoundRepository = TrophySoundRepository(application)
    private val trophySoundPlayer = TrophySoundPlayer(
        context = application,
        onCustomSoundFailure = { uri ->
            trophySoundRepository.markCustomUnavailable(uri)
            _uiState.update { it.copy(trophySound = trophySoundRepository.current()) }
        }
    )
    private val coreConfigRepository = VitaCoreConfigRepository(application)
    private val gpuDriverManager = GpuDriverManager(application)
    private val gpuDriverCatalogRepository = GpuDriverCatalogRepository(application)
    private val appUpdateRepository = AppUpdateRepository(application)
    private val settingsBackupRepository = SettingsBackupRepository(
        application,
        preferences,
        coreConfigRepository,
        customizationPreferences
    )
    private val initialCoreConfig = coreConfigRepository.ensureDefaultsPersisted()
    private val coreSettingsSaveQueue = Channel<VitaCoreConfig>(Channel.CONFLATED)
    private var coreSettingsSaveJob: Job

    private val _uiState = MutableStateFlow(
        SettingsUiState(
            storagePath = EmulatorStorage.vitaRoot(application).absolutePath,
            storageLocations = EmulatorStorage.availableStorageLocations(application),
            coreConfig = initialCoreConfig,
            appLanguage = preferences.appLanguage,
            confirmSaveStateActions = preferences.confirmSaveStateActions,
            showEmulationQuickBar = preferences.showEmulationQuickBar,
            customization = customizationPreferences.current,
            trophySound = trophySoundRepository.current()
        )
    )
    val uiState: StateFlow<SettingsUiState> = _uiState.asStateFlow()
    private val _coverCacheClearInProgress = MutableStateFlow(false)
    val coverCacheClearInProgress: StateFlow<Boolean> = _coverCacheClearInProgress.asStateFlow()

    init {
        viewModelScope.launch(Dispatchers.IO) {
            val installedDrivers = runCatching { gpuDriverManager.listInstalledDrivers() }
                .onFailure { Log.w(TAG, "Could not read local GPU driver packages", it) }
                .getOrDefault(emptyList())
            _uiState.update { it.copy(installedGpuDrivers = installedDrivers, gpuDriverPackagesLoaded = true) }
        }
        viewModelScope.launch(Dispatchers.IO) {
            trophySoundRepository.refreshCustomAvailability()
            val settings = trophySoundRepository.current()
            withContext(Dispatchers.Main) {
                _uiState.update { it.copy(trophySound = settings) }
            }
        }
        viewModelScope.launch {
            customizationPreferences.settings.collect { customization ->
                _uiState.update { it.copy(customization = customization) }
            }
        }
        viewModelScope.launch {
            preferences.confirmSaveStateActionsFlow.collect { enabled ->
                _uiState.update { it.copy(confirmSaveStateActions = enabled) }
            }
        }
        viewModelScope.launch {
            preferences.showEmulationQuickBarFlow.collect { enabled ->
                _uiState.update { it.copy(showEmulationQuickBar = enabled) }
            }
        }
        coreSettingsSaveJob = viewModelScope.launch(Dispatchers.IO) {
            for (config in coreSettingsSaveQueue) {
                runCatching { coreConfigRepository.save(config) }
                    .onFailure { error -> Log.e(TAG, "Could not persist core settings", error) }
            }
        }
    }

    private companion object {
        const val TAG = "SettingsViewModel"
    }

    fun selectStorageLocation(rootPath: String) {
        val context = getApplication<Application>()
        if (EmulatorStorage.storageRoot(context).absolutePath == rootPath) return
        changeStorageLocation { context, onProgress ->
            EmulatorStorage.selectStorageRoot(
                context = context,
                rootPath = rootPath,
                migrateExistingData = true,
                onMigrationProgress = onProgress
            )
        }
    }

    private fun changeStorageLocation(
        selectRoot: (Application, (StorageMigrationProgress) -> Unit) -> Unit
    ) {
        if (_uiState.value.storageChangeInProgress) return
        val context = getApplication<Application>()
        val restartRequired = NativeLibraryLoader.isNativeSessionInitialized()
        _uiState.update { current ->
            current.copy(
                storageChangeInProgress = true,
                storageMigration = StorageMigrationUiState(visible = true)
            )
        }
        viewModelScope.launch(Dispatchers.IO) {
            runCatching {
                selectRoot(context, ::updateStorageMigrationProgress)
                val config = coreConfigRepository.ensureDefaultsPersisted()
                val storagePath = EmulatorStorage.vitaRoot(context).absolutePath
                val storageLocations = EmulatorStorage.availableStorageLocations(context)
                _uiState.update { current ->
                    current.copy(
                        storagePath = storagePath,
                        storageLocations = storageLocations,
                        coreConfig = config,
                        storageChangeInProgress = false,
                        storageMigration = StorageMigrationUiState()
                    )
                }
                InstallStateBus.notifyCompleted()
            }.onFailure {
                _uiState.update { current ->
                    current.copy(
                        storageChangeInProgress = false,
                        storageMigration = current.storageMigration.copy(
                            visible = true,
                            errorMessage = it.message ?: "Storage migration failed"
                        )
                    )
                }
            }.onSuccess {
                if (restartRequired) {
                    ProcessPhoenix.triggerRebirth(context.applicationContext)
                }
            }
        }
    }

    fun dismissStorageMigrationDialog() {
        if (_uiState.value.storageChangeInProgress) return
        _uiState.update { it.copy(storageMigration = StorageMigrationUiState()) }
    }

    private fun updateStorageMigrationProgress(progress: StorageMigrationProgress) {
        _uiState.update { current ->
            current.copy(
                storageMigration = StorageMigrationUiState(
                    visible = true,
                    copiedFiles = progress.copiedFiles,
                    skippedFiles = progress.skippedFiles,
                    totalFiles = progress.totalFiles,
                    currentPath = progress.currentPath
                )
            )
        }
    }

    fun exportSettingsBackup(uri: Uri, onComplete: (Result<Unit>) -> Unit) {
        viewModelScope.launch(Dispatchers.IO) {
            val result = runCatching {
                settingsBackupRepository.exportTo(uri)
            }
            withContext(Dispatchers.Main) {
                onComplete(result)
            }
        }
    }

    fun restoreSettingsBackup(uri: Uri, onComplete: (Result<Unit>) -> Unit) {
        viewModelScope.launch(Dispatchers.IO) {
            val result = runCatching {
                val restoredConfig = settingsBackupRepository.restoreFrom(uri)
                val context = getApplication<Application>()
                val storagePath = EmulatorStorage.vitaRoot(context).absolutePath
                val storageLocations = EmulatorStorage.availableStorageLocations(context)
                val installedDrivers = gpuDriverManager.listInstalledDrivers()
                val trophySound = trophySoundRepository.current()
                _uiState.update { current ->
                    current.copy(
                        storagePath = storagePath,
                        storageLocations = storageLocations,
                        coreConfig = restoredConfig,
                        installedGpuDrivers = installedDrivers,
                        gpuDriverPackagesLoaded = true,
                        appLanguage = preferences.appLanguage,
                        trophySound = trophySound,
                        trophySoundError = false
                    )
                }
            }
            withContext(Dispatchers.Main) {
                onComplete(result)
            }
        }
    }

    fun refreshCoreSettings() {
        viewModelScope.launch(Dispatchers.IO) {
            val context = getApplication<Application>()
            val config = coreConfigRepository.ensureDefaultsPersisted()
            val storagePath = EmulatorStorage.vitaRoot(context).absolutePath
            val storageLocations = EmulatorStorage.availableStorageLocations(context)
            val installedDrivers = runCatching { gpuDriverManager.listInstalledDrivers() }
                .onFailure { Log.w(TAG, "Could not refresh local GPU driver packages", it) }
                .getOrNull()
            _uiState.update { current ->
                current.copy(
                    coreConfig = config,
                    storagePath = storagePath,
                    storageLocations = storageLocations,
                    installedGpuDrivers = installedDrivers ?: current.installedGpuDrivers,
                    gpuDriverPackagesLoaded = true,
                    appLanguage = preferences.appLanguage
                )
            }
        }
        refreshCacheSize()
    }

    /** Everything the user has set, back to its default; [onDone] runs on the main thread before the language changes. */
    fun resetAllSettings(onDone: () -> Unit) {
        viewModelScope.launch {
            AppSettingsReset.run(getApplication())
            _uiState.update { it.copy(trophySound = trophySoundRepository.current(), trophySoundError = false) }
            refreshCoreSettings()
            onDone()
            preferences.applyAppLanguage()
        }
    }

    fun resetCoreSettingsToDefaults() {
        viewModelScope.launch(Dispatchers.IO) {
            val defaults = coreConfigRepository.resetToDefaults()
            _uiState.update { it.copy(coreConfig = defaults) }
        }
    }

    /**
     * Clears regenerable caches without touching settings, saves or games.
     */
    fun clearCaches(onComplete: (Result<EmulatorStorage.CacheClearResult>) -> Unit) {
        viewModelScope.launch(Dispatchers.IO) {
            val result = runCatching {
                EmulatorStorage.clearCaches(getApplication())
            }
            refreshCacheSize()
            withContext(Dispatchers.Main) {
                onComplete(result)
            }
        }
    }

    fun clearCoverCache(onComplete: (CoverCacheClearResult) -> Unit) {
        if (!_coverCacheClearInProgress.compareAndSet(false, true)) return
        viewModelScope.launch {
            try {
                val result = withContext(Dispatchers.IO) {
                    try {
                        CoverArtRepository.get(getApplication()).clearManagedCache()
                    } catch (cancelled: CancellationException) {
                        throw cancelled
                    } catch (error: Exception) {
                        Log.w(TAG, "Could not completely clear the cover cache", error)
                        CoverCacheClearResult(deletedFiles = 0, freedBytes = 0L, failedFiles = 1)
                    } finally {
                        clearCoverImageMemoryCache()
                    }
                }
                refreshCacheSize()
                onComplete(result)
            } finally {
                _coverCacheClearInProgress.value = false
            }
        }
    }

    fun refreshCacheSize() {
        viewModelScope.launch(Dispatchers.IO) {
            val size = runCatching {
                EmulatorStorage.cacheSizeBytes(getApplication())
            }.getOrDefault(0L)
            _uiState.update { it.copy(cacheSizeBytes = size) }
        }
    }

    fun updateAppLanguage(language: AppLanguage) {
        if (preferences.appLanguage == language) return
        preferences.appLanguage = language
        _uiState.update { it.copy(appLanguage = language) }
        preferences.applyAppLanguage()
    }

    fun updateShowEmulationQuickBar(enabled: Boolean) {
        preferences.showEmulationQuickBar = enabled
    }

    fun updateConfirmSaveStateActions(enabled: Boolean) {
        preferences.confirmSaveStateActions = enabled
    }

    fun updateCoverSizePercent(value: Int) {
        customizationPreferences.setCoverSizePercent(value)
    }

    fun updateExperimentalCheats(enabled: Boolean) {
        customizationPreferences.setExperimentalCheats(enabled)
    }

    fun selectTrophySoundMode(mode: TrophySoundMode) {
        trophySoundPlayer.stop()
        val accepted = trophySoundRepository.selectMode(mode)
        _uiState.update { current ->
            current.copy(
                trophySound = trophySoundRepository.current(),
                trophySoundError = !accepted
            )
        }
    }

    /** A Hub sound was put into the custom slot by the settings row. */
    fun refreshTrophySound() {
        trophySoundPlayer.stop()
        _uiState.update { it.copy(trophySound = trophySoundRepository.current(), trophySoundError = false) }
    }

    fun selectTrophyCustomSound(uri: Uri) {
        viewModelScope.launch(Dispatchers.IO) {
            trophySoundPlayer.stop()
            val result = runCatching { trophySoundRepository.selectCustomSound(uri) }
                .getOrDefault(TrophySoundSelectionResult.REJECTED)
            val settings = trophySoundRepository.current()
            withContext(Dispatchers.Main) {
                _uiState.update {
                    it.copy(
                        trophySound = settings,
                        trophySoundError = result == TrophySoundSelectionResult.REJECTED
                    )
                }
            }
        }
    }

    fun previewTrophySound() {
        trophySoundPlayer.play(_uiState.value.trophySound)
    }

    fun stopTrophyPreview() {
        trophySoundPlayer.stop()
    }

    fun updateTextSizePercent(value: Int) {
        customizationPreferences.setTextSizePercent(value)
    }

    fun updateInterfaceScalePercent(value: Int) {
        customizationPreferences.setInterfaceScalePercent(value)
    }

    // Apart from the big state: only the rows that set it read it.
    val animationSpeeds: StateFlow<AnimationSpeeds> = customizationPreferences.animationSpeeds

    /** One speed for everything, which drops the separate ones. */
    fun setAnimationSpeed(scale: Float) {
        customizationPreferences.setAnimationSpeeds(AnimationSpeeds(all = scale))
    }

    fun setAnimationSpeed(kind: MotionKind, scale: Float) {
        customizationPreferences.setAnimationSpeeds(animationSpeeds.value.with(kind, scale))
    }

    fun updateAppFont(font: AppFont) {
        if (font == AppFont.CUSTOM && customizationPreferences.current.customFontPath == null) return
        customizationPreferences.setAppFont(font)
    }

    /** Picking a built-in style takes off a Hub skin, which would cover it. */
    fun updateTouchControlVisualStyle(style: TouchControlVisualStyle) {
        customizationPreferences.setTouchControlVisualStyle(style)
        preferences.setTouchControlSkinPack(null)
    }

    fun updateTouchControlPressEffect(effect: TouchControlPressEffect) {
        customizationPreferences.setTouchControlPressEffect(effect)
    }

    fun updateGameMenuLayoutStyle(style: GameMenuLayoutStyle) {
        customizationPreferences.setGameMenuLayoutStyle(style)
    }

    fun updateDrawerVisualStyle(style: DrawerVisualStyle) {
        customizationPreferences.setDrawerVisualStyle(style)
    }

    fun setDrawerItemVisible(item: DrawerItemId, visible: Boolean) {
        customizationPreferences.setDrawerItemVisible(item, visible)
    }

    fun swapDrawerItems(item: DrawerItemId, other: DrawerItemId) {
        customizationPreferences.swapDrawerItems(item, other)
    }

    fun importCustomizationBackground(uri: Uri, onComplete: (Result<Unit>) -> Unit) {
        viewModelScope.launch(Dispatchers.IO) {
            val result = runCatching {
                val imported = customizationFileStore.importBackground(uri)
                customizationPreferences.setBackground(imported.path, imported.mimeType)
            }
            withContext(Dispatchers.Main) { onComplete(result) }
        }
    }

    fun importCustomFont(uri: Uri, onComplete: (Result<Unit>) -> Unit) {
        viewModelScope.launch(Dispatchers.IO) {
            val result = runCatching {
                val path = customizationFileStore.importFont(uri)
                customizationPreferences.setAppFont(AppFont.CUSTOM, path)
            }
            withContext(Dispatchers.Main) { onComplete(result) }
        }
    }

    fun resetCustomization() {
        customizationFileStore.clear()
        customizationPreferences.reset()
        preferences.setTouchControlSkinPack(null)
    }

    fun updateCoreSettings(transform: (VitaCoreConfig) -> VitaCoreConfig) {
        val updated = _uiState.updateAndGet { it.copy(coreConfig = transform(it.coreConfig)) }
        coreSettingsSaveQueue.trySend(updated.coreConfig)
    }

    override fun onCleared() {
        // Do not lose the last conflated update when the user leaves Settings
        // before the IO consumer gets scheduled.
        coreSettingsSaveQueue.cancel()
        runBlocking { coreSettingsSaveJob.cancelAndJoin() }
        runCatching { coreConfigRepository.save(_uiState.value.coreConfig) }
            .onFailure { error -> Log.e(TAG, "Could not flush core settings", error) }
        customizationPreferences.close()
        trophySoundPlayer.close()
    }

    fun testVibration(): Boolean {
        return VibrationTestController.playTestPulse(getApplication(), _uiState.value.coreConfig)
    }

    fun testTouchHaptics() {
        val config = _uiState.value.coreConfig
        AndroidTouchHaptics.playButton(
            context = getApplication(),
            strengthPercent = config.touchHapticsStrength,
            preset = config.touchHapticsPreset,
            phase = ButtonPhase.PRESS
        )
        viewModelScope.launch {
            delay(55)
            AndroidTouchHaptics.playButton(
                context = getApplication(),
                strengthPercent = config.touchHapticsStrength,
                preset = config.touchHapticsPreset,
                phase = ButtonPhase.RELEASE
            )
        }
    }

    fun installGpuDriver(uri: Uri, applyGlobally: Boolean = true, onComplete: (Result<String>) -> Unit) {
        viewModelScope.launch(Dispatchers.IO) {
            val result = runCatching {
                // The install-time compatibility refusal needs the measured GPU, not the SoC guess.
                DeviceGpuInfoProvider.ensureLoaded(getApplication<Application>())
                val driverName = gpuDriverManager.installFromArchive(uri)
                val installedDrivers = gpuDriverManager.listInstalledDrivers()
                val device = DeviceGpuInfoProvider.ensureLoaded(getApplication<Application>())
                val eligible = GpuDriverCompatibility.resolveSelection(driverName, null, device, installedDrivers).requestable
                if (applyGlobally && eligible) {
                    val updated = _uiState.value.coreConfig.copy(customDriverName = driverName)
                    coreConfigRepository.save(updated)
                    _uiState.update { current ->
                        current.copy(
                            coreConfig = updated,
                            installedGpuDrivers = installedDrivers,
                            gpuDriverPackagesLoaded = true
                        )
                    }
                } else {
                    _uiState.update { it.copy(installedGpuDrivers = installedDrivers, gpuDriverPackagesLoaded = true) }
                }
                driverName
            }
            withContext(Dispatchers.Main) {
                onComplete(result)
            }
        }
    }

    fun refreshGpuDriverCatalog() {
        if (_uiState.value.gpuDriverCatalogLoading) return
        viewModelScope.launch(Dispatchers.IO) {
            _uiState.update { current ->
                current.copy(
                    gpuDriverCatalogLoading = true,
                    gpuDriverCatalogError = null
                )
            }
            runCatching {
                gpuDriverCatalogRepository.loadCatalog()
            }.onSuccess { drivers ->
                _uiState.update { current ->
                    current.copy(
                        remoteGpuDrivers = drivers,
                        gpuDriverCatalogLoading = false,
                        gpuDriverCatalogError = null
                    )
                }
            }.onFailure { error ->
                _uiState.update { current ->
                    current.copy(
                        gpuDriverCatalogLoading = false,
                        gpuDriverCatalogError = error.message ?: "Could not load GPU driver catalog"
                    )
                }
            }
        }
    }

    fun installRemoteGpuDriver(driver: RemoteGpuDriver, applyGlobally: Boolean = true, onComplete: (Result<String>) -> Unit) {
        if (_uiState.value.gpuDriverDownloads.containsKey(driver.id)) return
        viewModelScope.launch(Dispatchers.IO) {
            _uiState.update { current ->
                current.copy(
                    gpuDriverDownloads = current.gpuDriverDownloads + (driver.id to 0f)
                )
            }
            val result = runCatching {
                val archive = gpuDriverCatalogRepository.downloadDriver(driver) { progress ->
                    _uiState.update { current ->
                        current.copy(
                            gpuDriverDownloads = current.gpuDriverDownloads + (driver.id to progress)
                        )
                    }
                }
                DeviceGpuInfoProvider.ensureLoaded(getApplication<Application>())
                val driverName = gpuDriverManager.installFromArchive(archive, driver.vendor, catalogDriver = driver)
                val installedDrivers = gpuDriverManager.listInstalledDrivers()
                val device = DeviceGpuInfoProvider.ensureLoaded(getApplication<Application>())
                val eligible = GpuDriverCompatibility.resolveSelection(driverName, null, device, installedDrivers).requestable
                if (applyGlobally && eligible) {
                    val updated = _uiState.value.coreConfig.copy(customDriverName = driverName)
                    coreConfigRepository.save(updated)
                    _uiState.update { current ->
                        current.copy(
                            coreConfig = updated,
                            installedGpuDrivers = installedDrivers,
                            gpuDriverPackagesLoaded = true
                        )
                    }
                } else {
                    _uiState.update { it.copy(installedGpuDrivers = installedDrivers, gpuDriverPackagesLoaded = true) }
                }
                driverName
            }
            _uiState.update { current ->
                current.copy(
                    gpuDriverDownloads = current.gpuDriverDownloads - driver.id
                )
            }
            withContext(Dispatchers.Main) {
                onComplete(result)
            }
        }
    }

    fun useSystemGpuDriver() {
        updateCoreSettings { it.copy(customDriverName = "") }
    }

    fun selectGpuDriver(driverName: String) {
        viewModelScope.launch(Dispatchers.IO) {
            // Await the measured GPU: before the probe finishes an SX2 package is only UNVERIFIED.
            val device = DeviceGpuInfoProvider.ensureLoaded(getApplication<Application>())
            val selection = GpuDriverCompatibility.resolveSelection(
                driverName, null, device, _uiState.value.installedGpuDrivers
            )
            if (!selection.requestable) return@launch
            updateCoreSettings { it.copy(customDriverName = driverName) }
        }
    }

    fun removeGpuDriver(driverName: String) {
        viewModelScope.launch(Dispatchers.IO) {
            gpuDriverManager.remove(driverName)
            // Removing files does not change the user's requested selection. Missing selections
            // remain visible until the user explicitly chooses System or another exact package.
            val installedDrivers = gpuDriverManager.listInstalledDrivers()
            _uiState.update { it.copy(installedGpuDrivers = installedDrivers, gpuDriverPackagesLoaded = true) }
        }
    }

    fun loadAppReleaseHistory(showErrors: Boolean = true, forceRefresh: Boolean = false) {
        if (_uiState.value.appUpdate.historyLoading) return
        viewModelScope.launch(Dispatchers.IO) {
            _uiState.update { current ->
                current.copy(
                    appUpdate = current.appUpdate.copy(
                        historyLoading = true,
                        historyErrorMessage = null
                    )
                )
            }
            runCatching {
                appUpdateRepository.loadReleaseHistory(forceRefresh = forceRefresh)
            }.onSuccess { releases ->
                _uiState.update { current ->
                    current.copy(
                        appUpdate = current.appUpdate.copy(
                            releaseHistory = releases,
                            historyLoading = false,
                            historyErrorMessage = null
                        )
                    )
                }
            }.onFailure { error ->
                _uiState.update { current ->
                    current.copy(
                        appUpdate = current.appUpdate.copy(
                            historyLoading = false,
                            historyErrorMessage = if (showErrors) error.message ?: "Could not load release history" else null
                        )
                    )
                }
            }
        }
    }
}
