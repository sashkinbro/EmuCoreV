// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.settings

import com.sbro.emucorev.ui.common.TitleWithHelp
import com.sbro.emucorev.ui.common.helpAside
import com.sbro.emucorev.ui.common.HelpAside
import com.sbro.emucorev.ui.common.focusText
import com.sbro.emucorev.ui.common.tvChosen
import com.sbro.emucorev.data.AppPreferences
import com.sbro.emucorev.core.TvInterfaceMode
import com.sbro.emucorev.core.GameFrameRate
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.foundation.clickable
import com.sbro.emucorev.ui.common.safeLaunch
import com.sbro.emucorev.ui.common.showNoDocumentPickerMessage
import android.view.Display
import com.sbro.emucorev.ui.emulation.SecondaryDisplaySettingsRows
import androidx.compose.material.icons.rounded.CheckCircle
import androidx.compose.material.icons.rounded.PhoneAndroid
import androidx.compose.material.icons.rounded.SdStorage
import androidx.compose.foundation.interaction.MutableInteractionSource
import com.sbro.emucorev.ui.common.gamepadFocusableCard
import com.sbro.emucorev.ui.common.SettingsStyledDialog
import com.sbro.emucorev.ui.common.rememberControllerConnected
import com.sbro.emucorev.ui.common.controllerFocus
import com.sbro.emucorev.ui.theme.neon.neonButtonShape
import com.sbro.emucorev.ui.theme.neon.neonChipShape
import com.sbro.emucorev.ui.theme.neon.neonAccentColor
import com.sbro.emucorev.ui.theme.neon.neonCornerAccent
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.tween
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import com.sbro.emucorev.ui.theme.neon.neonShape

import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.CloudSync
import androidx.compose.material.icons.rounded.Code
import androidx.compose.material.icons.rounded.Favorite
import androidx.compose.material.icons.rounded.FolderCopy
import androidx.compose.material.icons.rounded.Groups
import androidx.compose.material.icons.rounded.Image
import androidx.compose.material.icons.rounded.CameraAlt
import androidx.compose.material.icons.rounded.Mic
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import androidx.compose.material.icons.rounded.Info
import androidx.compose.material.icons.rounded.Language
import androidx.compose.material.icons.rounded.Link
import androidx.compose.material.icons.rounded.Memory
import androidx.compose.material.icons.rounded.PlayArrow
import com.sbro.emucorev.ui.theme.style.Button
import com.sbro.emucorev.ui.common.AppAlertDialog as AlertDialog
import com.sbro.emucorev.ui.theme.style.FilterChip
import androidx.compose.material3.FilterChipDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import com.sbro.emucorev.ui.common.SyncedSlider
import com.sbro.emucorev.ui.theme.style.Surface
import androidx.compose.material3.Text
import com.sbro.emucorev.ui.theme.style.TextButton
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalUriHandler
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import com.sbro.emucorev.ui.common.AppDialog as Dialog
import androidx.compose.ui.window.DialogProperties
import android.widget.Toast
import com.sbro.emucorev.R
import com.sbro.emucorev.core.LocalTvUiEnvironment
import com.sbro.emucorev.BuildConfig
import com.sbro.emucorev.core.AndroidGyroscopeInput
import com.sbro.emucorev.core.CameraSourceSupport
import com.sbro.emucorev.core.MIC_GAIN_MAX
import com.sbro.emucorev.core.MIC_GAIN_MIN
import com.sbro.emucorev.core.MicDeviceKind
import com.sbro.emucorev.core.MicInputDevice
import com.sbro.emucorev.core.MicrophoneSupport
import com.sbro.emucorev.core.resolveMicDeviceId
import com.sbro.emucorev.core.DeviceCamera
import com.sbro.emucorev.core.CHEATS_ENABLED
import com.sbro.emucorev.core.GpuDriverCompatibility
import com.sbro.emucorev.core.DeviceGpuInfoProvider
import com.sbro.emucorev.core.GpuDriverSelectionResult
import com.sbro.emucorev.core.FrameLimit
import com.sbro.emucorev.core.VitaCoreConfig
import com.sbro.emucorev.core.VitaStorageLocation
import com.sbro.emucorev.data.AppLanguage
import com.sbro.emucorev.ui.common.SectionCard
import com.sbro.emucorev.ui.common.formatCoreDisplayName
import com.sbro.emucorev.ui.pro.ProBenefitCards
import com.sbro.emucorev.ui.pro.ProPurchasePanel
import com.sbro.emucorev.ui.profile.CloudProfilesDialog
import com.sbro.emucorev.ui.theme.ScreenHorizontalPadding
import com.sbro.emucorev.ui.shaders.RetroArchShaderFeaturePanel
import com.sbro.emucorev.ui.shaders.RetroArchShaderUiContext
import com.sbro.emucorev.core.GpuMemoryMapping
import com.sbro.emucorev.core.LiveGraphicsSettings
import kotlin.math.roundToInt
import com.sbro.emucorev.ui.common.fadingVerticalScroll

internal val SettingsSectionContentPadding = 14.dp
private val SettingsSectionRowPadding = ScreenHorizontalPadding
private val SettingsCardInnerPadding = 14.dp
private const val EmuCoreRepositoryUrl = "https://github.com/sashkinbro/EmuCoreV"
private const val EmuCoreWebsiteUrl = "https://emucorev.web.app"
private const val EmuCoreDiscordUrl = "https://discord.gg/c5EBeNRpz2"
private const val EmuCoreSupportUrl = "https://www.patreon.com/c/emucore/membership"
private const val SashkinAppsPlayStoreUrl = "https://play.google.com/store/apps/dev?id=7136622298887775989"
private const val PrivacyPolicyUrl = "https://sites.google.com/view/privacy-policy-for-emucorev/%D0%B3%D0%BE%D0%BB%D0%BE%D0%B2%D0%BD%D0%B0-%D1%81%D1%82%D0%BE%D1%80%D1%96%D0%BD%D0%BA%D0%B0"

private data class VitaSystemLanguageOption(
    val value: Int,
    val nativeLabel: String,
    val shortLabel: String
)

private val VitaSystemLanguages = listOf(
    VitaSystemLanguageOption(14, "Dansk", "DA"),
    VitaSystemLanguageOption(4, "Deutsch", "DE"),
    VitaSystemLanguageOption(18, "English (United Kingdom)", "EN"),
    VitaSystemLanguageOption(1, "English (United States)", "EN"),
    VitaSystemLanguageOption(3, "Espanol", "ES"),
    VitaSystemLanguageOption(2, "Francais", "FR"),
    VitaSystemLanguageOption(5, "Italiano", "IT"),
    VitaSystemLanguageOption(6, "Nederlands", "NL"),
    VitaSystemLanguageOption(15, "Norsk", "NO"),
    VitaSystemLanguageOption(16, "Polski", "PL"),
    VitaSystemLanguageOption(7, "Portugues (Portugal)", "PT"),
    VitaSystemLanguageOption(17, "Portugues (Brasil)", "BR"),
    VitaSystemLanguageOption(8, "Русский", "RU"),
    VitaSystemLanguageOption(12, "Suomi", "FI"),
    VitaSystemLanguageOption(13, "Svenska", "SV"),
    VitaSystemLanguageOption(19, "Turkce", "TR"),
    VitaSystemLanguageOption(0, "日本語", "JP"),
    VitaSystemLanguageOption(9, "Korean", "KO"),
    VitaSystemLanguageOption(11, "简体中文", "ZH"),
    VitaSystemLanguageOption(10, "繁體中文", "ZH")
).distinctBy { it.value }


@Composable
fun SettingsTabContent(
    secondaryDisplay: Display? = null,
    selectedTab: SettingsTab,
    uiState: SettingsUiState,
    defaults: VitaCoreConfig,
    viewModel: SettingsViewModel,
    onOpenLanguageSettings: () -> Unit,
    onOpenVitaLanguageSettings: () -> Unit = {},
    onOpenFileManager: () -> Unit = {},
    onOpenGpuDriverSettings: () -> Unit = {},
    onOpenDiscord: () -> Unit = {},
    createBackupClick: () -> Unit,
    restoreBackupClick: () -> Unit,
    onOpenTrophySoundPicker: () -> Unit = {},
    onOpenTouchLayoutEditor: () -> Unit = {},
    libraryContentWidthDp: Float,
    onOpenProTab: () -> Unit = {}
) {
    CompositionLocalProvider(LocalSettingsItemIcon provides selectedTab.icon) {
        when (selectedTab) {
            SettingsTab.General -> GeneralTab(uiState, defaults, viewModel, onOpenLanguageSettings, onOpenVitaLanguageSettings)
            SettingsTab.Customization -> CustomizationTab(uiState.customization, viewModel, libraryContentWidthDp, onOpenProTab)
            SettingsTab.Pro -> Column(
                modifier = Modifier.padding(horizontal = ScreenHorizontalPadding),
                verticalArrangement = Arrangement.spacedBy(12.dp)
            ) {
                ProBenefitCards()
                ProPurchasePanel(showFeatures = false, source = "settings")
            }
            SettingsTab.Graphics -> GraphicsTab(uiState, defaults, viewModel, onOpenGpuDriverSettings)
            SettingsTab.Audio -> AudioTab(uiState, defaults, viewModel, onOpenTrophySoundPicker)
            SettingsTab.Overlay -> OverlayTab(uiState, defaults, viewModel)
            SettingsTab.Controls -> ControlsTab(uiState, defaults, viewModel, onOpenTouchLayoutEditor)
            SettingsTab.Camera -> CameraTab(uiState, defaults, viewModel)
            SettingsTab.System -> SystemTab(uiState, defaults, viewModel)
            SettingsTab.Advanced -> AdvancedTab(uiState, defaults, viewModel)
            SettingsTab.Storage -> StorageTab(
                uiState = uiState,
                viewModel = viewModel,
                onOpenFileManager = onOpenFileManager,
                selectStorageLocation = viewModel::selectStorageLocation,
                dismissStorageMigrationDialog = viewModel::dismissStorageMigrationDialog,
                createBackupClick = createBackupClick,
                restoreBackupClick = restoreBackupClick
            )
            SettingsTab.About -> AboutTab(onOpenDiscord)
            SettingsTab.DualScreen -> {
                secondaryDisplay?.let { SecondaryDisplaySettingsRows(it, Modifier.padding(16.dp)) }
            }
            SettingsTab.Updates -> AppUpdateTab(
                state = uiState.appUpdate,
                onLoadReleaseHistory = { forceRefresh ->
                    viewModel.loadAppReleaseHistory(showErrors = true, forceRefresh = forceRefresh)
                }
            )
        }
    }
}

@Composable
private fun GeneralTab(
    uiState: SettingsUiState,
    defaults: VitaCoreConfig,
    viewModel: SettingsViewModel,
    onOpenLanguageSettings: () -> Unit,
    onOpenVitaLanguageSettings: () -> Unit = {}
) {
    SectionCard(title = stringResource(R.string.settings_tab_general), contentPadding = androidx.compose.foundation.layout.PaddingValues(SettingsSectionContentPadding)) {
        AppLanguageSettingRow(
            selectedLanguage = uiState.appLanguage,
            onClick = onOpenLanguageSettings
        )
        VitaLanguageSettingRow(
            selectedLanguage = uiState.coreConfig.sysLang,
            onClick = onOpenVitaLanguageSettings
        )
        TvInterfaceRow()
        // Two taps on the game screen show it.
        if (touchSettingsShown()) Toggle(
            title = stringResource(R.string.settings_show_quick_bar),
            description = stringResource(R.string.settings_help_show_quick_bar),
            checked = uiState.showEmulationQuickBar,
            onCheckedChange = viewModel::updateShowEmulationQuickBar,
            onResetDefault = { viewModel.updateShowEmulationQuickBar(false) }
        )
        Toggle(
            title = stringResource(R.string.settings_savestate_confirmations),
            description = stringResource(R.string.settings_help_savestate_confirmations),
            checked = uiState.confirmSaveStateActions,
            onCheckedChange = viewModel::updateConfirmSaveStateActions,
            onResetDefault = { viewModel.updateConfirmSaveStateActions(true) }
        )
        Toggle(title = stringResource(R.string.settings_core_pstv_mode), description = stringResource(R.string.settings_help_pstv_mode), checked = uiState.coreConfig.pstvMode, onCheckedChange = { enabled -> viewModel.updateCoreSettings { it.copy(pstvMode = enabled) } }, onResetDefault = { viewModel.updateCoreSettings { it.copy(pstvMode = defaults.pstvMode) } })
        Chips(title = stringResource(R.string.settings_confirm_button), description = stringResource(R.string.settings_help_confirm_button), onResetDefault = { viewModel.updateCoreSettings { it.copy(sysButton = defaults.sysButton) } }) {
            ButtonChip(1, stringResource(R.string.settings_confirm_cross), uiState, viewModel)
            ButtonChip(0, stringResource(R.string.settings_confirm_circle), uiState, viewModel)
        }
    }

}

@Composable
private fun TvInterfaceRow() {
    val context = LocalContext.current
    val preferences = remember(context) { AppPreferences(context) }
    val mode by preferences.tvInterfaceModeFlow.collectAsState(initial = preferences.tvInterfaceMode)
    SettingChoiceRow(
        title = stringResource(R.string.settings_tv_interface),
        description = stringResource(R.string.settings_help_tv_interface),
        onResetDefault = { preferences.tvInterfaceMode = TvInterfaceMode.AUTO }
    ) {
        listOf(
            TvInterfaceMode.AUTO to R.string.settings_tv_interface_auto,
            TvInterfaceMode.STANDARD to R.string.settings_tv_interface_standard,
            TvInterfaceMode.TV to R.string.settings_tv_interface_tv
        ).forEach { (option, label) ->
            FilterChip(
                modifier = Modifier.tvChosen(mode == option),
                colors = com.sbro.emucorev.ui.common.premiumFilterChipColors(),
                shape = neonChipShape(),
                selected = mode == option,
                onClick = { preferences.tvInterfaceMode = option },
                label = { Text(stringResource(label)) }
            )
        }
    }
}

@Composable
private fun GraphicsTab(uiState: SettingsUiState, defaults: VitaCoreConfig, viewModel: SettingsViewModel, onOpenGpuDriverSettings: () -> Unit) {
    val context = LocalContext.current
    val publishedDevice by DeviceGpuInfoProvider.snapshot.collectAsState()
    val device = publishedDevice ?: DeviceGpuInfoProvider.get(context)
    LaunchedEffect(context) { DeviceGpuInfoProvider.ensureLoaded(context) }
    val selection = GpuDriverCompatibility.resolveSelection(
        uiState.coreConfig.customDriverName, null, device, uiState.installedGpuDrivers
    )

    SectionCard(title = stringResource(R.string.settings_tab_graphics), contentPadding = androidx.compose.foundation.layout.PaddingValues(SettingsSectionContentPadding)) {
        Chips(
            title = stringResource(R.string.settings_gpu_driver),
            description = stringResource(R.string.settings_help_gpu_driver),
            onResetDefault = { viewModel.updateCoreSettings { it.copy(customDriverName = defaults.customDriverName) } }
        ) {
            FilterChip(
                colors = com.sbro.emucorev.ui.common.premiumFilterChipColors(),
                shape = neonChipShape(),
                selected = uiState.coreConfig.customDriverName.isBlank(),
                onClick = viewModel::useSystemGpuDriver,
                label = { Text(stringResource(R.string.settings_gpu_driver_system)) }
            )
            FilterChip(
                colors = com.sbro.emucorev.ui.common.premiumFilterChipColors(),
                shape = neonChipShape(),
                selected = uiState.coreConfig.customDriverName.isNotBlank(),
                onClick = onOpenGpuDriverSettings,
                label = { Text(stringResource(R.string.settings_gpu_driver_custom)) }
            )
        }
        GpuDriverStatus(
            selection = selection,
            loading = selection.waitingForPackages(uiState.gpuDriverPackagesLoaded),
            modifier = Modifier.padding(horizontal = SettingsSectionRowPadding)
        )
        Button(
            shape = neonButtonShape(),
            onClick = onOpenGpuDriverSettings,
            modifier = Modifier.padding(horizontal = SettingsSectionRowPadding)
        ) {
            Text(stringResource(R.string.settings_gpu_driver_manage))
        }
        SliderRow(stringResource(R.string.settings_core_resolution_label), stringResource(R.string.settings_help_resolution), stringResource(R.string.settings_core_resolution_value, uiState.coreConfig.resolutionMultiplier), { viewModel.updateCoreSettings { it.copy(resolutionMultiplier = defaults.resolutionMultiplier) } }) {
            SyncedSlider(value = uiState.coreConfig.resolutionMultiplier, onValueChange = { value -> viewModel.updateCoreSettings { it.copy(resolutionMultiplier = LiveGraphicsSettings.resolutionAtIndex(LiveGraphicsSettings.resolutionIndex(value))) } }, valueRange = LiveGraphicsSettings.resolutionRange, steps = LiveGraphicsSettings.RESOLUTION_SLIDER_STEPS)
        }
        Chips(stringResource(R.string.settings_core_msaa), stringResource(R.string.settings_help_msaa), {
            viewModel.updateCoreSettings { it.copy(msaaSamples = defaults.msaaSamples) }
        }) {
            for ((samples, label) in msaaOptions()) {
                IntChip(samples, label, uiState.coreConfig.msaaSamples, viewModel) { config, value ->
                    config.copy(msaaSamples = value)
                }
            }
        }
        Chips(stringResource(R.string.settings_core_screen_filter_label), stringResource(R.string.settings_help_screen_filter), { viewModel.updateCoreSettings { it.copy(screenFilter = defaults.screenFilter) } }) {
            for (filter in LiveGraphicsSettings.screenFilters) {
                TextChip(filter, uiState.coreConfig.screenFilter, viewModel) { config, value -> config.copy(screenFilter = value) }
            }
        }
        Chips(stringResource(R.string.settings_gpu_memory_mapping), stringResource(R.string.settings_help_gpu_memory_mapping), {
            viewModel.updateCoreSettings { it.copy(memoryMapping = defaults.memoryMapping) }
        }) {
            for ((value, label) in GpuMemoryMapping.options) {
                TextChip(value, label, uiState.coreConfig.memoryMapping, viewModel) { config, key -> config.copy(memoryMapping = key) }
            }
        }
        SliderRow(stringResource(R.string.settings_core_anisotropic_label), stringResource(R.string.settings_help_anisotropic), stringResource(R.string.settings_core_anisotropic_value, uiState.coreConfig.anisotropicFiltering), { viewModel.updateCoreSettings { it.copy(anisotropicFiltering = defaults.anisotropicFiltering) } }) {
            SyncedSlider(value = listOf(1, 2, 4, 8, 16).indexOf(uiState.coreConfig.anisotropicFiltering).coerceAtLeast(0).toFloat(), onValueChange = { value -> viewModel.updateCoreSettings { config -> config.copy(anisotropicFiltering = listOf(1, 2, 4, 8, 16)[value.roundToInt().coerceIn(0, 4)]) } }, valueRange = 0f..4f, steps = 3)
        }
        Toggle(stringResource(R.string.settings_core_async_pipeline), stringResource(R.string.settings_help_async_pipeline), uiState.coreConfig.asyncPipelineCompilation, { enabled -> viewModel.updateCoreSettings { it.copy(asyncPipelineCompilation = enabled) } }, { viewModel.updateCoreSettings { it.copy(asyncPipelineCompilation = defaults.asyncPipelineCompilation) } })
        Toggle(stringResource(R.string.settings_shader_cache), stringResource(R.string.settings_help_shader_cache), uiState.coreConfig.shaderCache, { enabled -> viewModel.updateCoreSettings { it.copy(shaderCache = enabled) } }, { viewModel.updateCoreSettings { it.copy(shaderCache = defaults.shaderCache) } })
        Toggle(stringResource(R.string.settings_core_shader_compilation_notice), stringResource(R.string.settings_help_shader_compilation_notice), uiState.coreConfig.showCompileShaders, { enabled -> viewModel.updateCoreSettings { it.copy(showCompileShaders = enabled) } }, { viewModel.updateCoreSettings { it.copy(showCompileShaders = defaults.showCompileShaders) } })
        Toggle(stringResource(R.string.settings_core_high_accuracy), stringResource(R.string.settings_help_high_accuracy), uiState.coreConfig.highAccuracy, { enabled -> viewModel.updateCoreSettings { it.copy(highAccuracy = enabled) } }, { viewModel.updateCoreSettings { it.copy(highAccuracy = defaults.highAccuracy) } })
        Toggle(stringResource(R.string.settings_core_vsync), stringResource(R.string.settings_help_vsync), uiState.coreConfig.vSync, { enabled -> viewModel.updateCoreSettings { it.copy(vSync = enabled) } }, { viewModel.updateCoreSettings { it.copy(vSync = defaults.vSync) } })
        Toggle(stringResource(R.string.settings_core_stretch_display), stringResource(R.string.settings_help_stretch_display), uiState.coreConfig.stretchDisplayArea, { enabled -> viewModel.updateCoreSettings { it.copy(stretchDisplayArea = enabled) } }, { viewModel.updateCoreSettings { it.copy(stretchDisplayArea = defaults.stretchDisplayArea) } })
        Toggle(stringResource(R.string.settings_import_textures), stringResource(R.string.settings_help_import_textures), uiState.coreConfig.importTextures, { enabled -> viewModel.updateCoreSettings { it.copy(importTextures = enabled) } }, { viewModel.updateCoreSettings { it.copy(importTextures = defaults.importTextures) } })
        Toggle(stringResource(R.string.settings_export_textures), stringResource(R.string.settings_help_export_textures), uiState.coreConfig.exportTextures, { enabled -> viewModel.updateCoreSettings { it.copy(exportTextures = enabled) } }, { viewModel.updateCoreSettings { it.copy(exportTextures = defaults.exportTextures) } })
        Toggle(stringResource(R.string.settings_export_as_png), stringResource(R.string.settings_help_export_as_png), uiState.coreConfig.exportAsPng, { enabled -> viewModel.updateCoreSettings { it.copy(exportAsPng = enabled) } }, { viewModel.updateCoreSettings { it.copy(exportAsPng = defaults.exportAsPng) } })
        FrameRatePatchesRow()
        RetroArchShaderFeaturePanel(
            context = RetroArchShaderUiContext.GLOBAL,
            modifier = Modifier.padding(horizontal = SettingsSectionRowPadding)
        )
    }
}

@Composable
private fun GpuDriverStatus(
    selection: GpuDriverSelectionResult,
    loading: Boolean,
    modifier: Modifier = Modifier
) {
    val (title, detail) = gpuDriverSelectionSummary(selection, false)
    val text = if (loading) stringResource(R.string.common_loading) else title
    val supporting = if (loading) "" else detail

    Surface(
        modifier = modifier
            .fillMaxWidth()
            .padding(top = 4.dp),
        shape = neonShape(18.dp),
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.55f)),
        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.22f)
    ) {
        Column(modifier = Modifier.padding(horizontal = SettingsCardInnerPadding, vertical = SettingsCardInnerPadding)) {
            Text(
                text = text,
                style = MaterialTheme.typography.bodyMedium.copy(fontWeight = FontWeight.SemiBold),
                color = MaterialTheme.colorScheme.onSurface
            )
            if (supporting.isNotEmpty()) Text(
                text = supporting,
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier.padding(top = 4.dp)
            )
        }
    }
}

@Composable
private fun AudioTab(uiState: SettingsUiState, defaults: VitaCoreConfig, viewModel: SettingsViewModel, onOpenTrophySoundPicker: () -> Unit) {
    SectionCard(title = stringResource(R.string.settings_core_audio_title), contentPadding = androidx.compose.foundation.layout.PaddingValues(SettingsSectionContentPadding)) {
        SliderRow(stringResource(R.string.settings_core_audio_volume_label), stringResource(R.string.settings_help_audio_volume), stringResource(R.string.settings_core_audio_volume_value, uiState.coreConfig.audioVolume), { viewModel.updateCoreSettings { it.copy(audioVolume = defaults.audioVolume) } }) {
            SyncedSlider(value = uiState.coreConfig.audioVolume.toFloat(), onValueChange = { value -> viewModel.updateCoreSettings { it.copy(audioVolume = value.roundToInt()) } }, valueRange = 0f..100f)
        }
        Toggle(stringResource(R.string.settings_core_ngs_enable), stringResource(R.string.settings_help_ngs_enable), uiState.coreConfig.ngsEnable, { enabled -> viewModel.updateCoreSettings { it.copy(ngsEnable = enabled) } }, { viewModel.updateCoreSettings { it.copy(ngsEnable = defaults.ngsEnable) } })
        TrophySoundSettingsSection(
            settings = uiState.trophySound,
            selectionError = uiState.trophySoundError,
            onModeSelected = viewModel::selectTrophySoundMode,
            onChooseAudio = onOpenTrophySoundPicker,
            onPreview = viewModel::previewTrophySound,
            onHubSoundApplied = viewModel::refreshTrophySound
        )
        com.sbro.emucorev.ui.store.StoreEntryButton(tab = "sounds", horizontalPadding = SettingsRowHorizontalPadding)
    }
    MicrophoneSection(uiState, defaults, viewModel)
}

@Composable
private fun OverlayTab(uiState: SettingsUiState, defaults: VitaCoreConfig, viewModel: SettingsViewModel) {
    PerformanceStatsSettingsSection()
    if (touchSettingsShown()) SectionCard(title = stringResource(R.string.settings_tab_overlay), contentPadding = androidx.compose.foundation.layout.PaddingValues(SettingsSectionContentPadding)) {
        Toggle(stringResource(R.string.settings_core_gamepad_overlay), stringResource(R.string.settings_help_gamepad_overlay), uiState.coreConfig.enableGamepadOverlay, { enabled -> viewModel.updateCoreSettings { it.copy(enableGamepadOverlay = enabled) } }, { viewModel.updateCoreSettings { it.copy(enableGamepadOverlay = defaults.enableGamepadOverlay) } })
        Toggle(stringResource(R.string.settings_show_touch_switch), stringResource(R.string.settings_help_show_touch_switch), uiState.coreConfig.overlayShowTouchSwitch, { enabled -> viewModel.updateCoreSettings { it.copy(overlayShowTouchSwitch = enabled) } }, { viewModel.updateCoreSettings { it.copy(overlayShowTouchSwitch = defaults.overlayShowTouchSwitch) } })
        SliderRow(stringResource(R.string.settings_core_overlay_scale_label), stringResource(R.string.settings_help_overlay_scale), stringResource(R.string.settings_core_overlay_scale_value, uiState.coreConfig.overlayScale), { viewModel.updateCoreSettings { it.copy(overlayScale = defaults.overlayScale) } }) {
            SyncedSlider(value = uiState.coreConfig.overlayScale, onValueChange = { value -> viewModel.updateCoreSettings { it.copy(overlayScale = (value * 10).roundToInt() / 10f) } }, valueRange = 0.5f..2f, steps = 14)
        }
        SliderRow(stringResource(R.string.settings_core_overlay_opacity_label), stringResource(R.string.settings_help_overlay_opacity), stringResource(R.string.settings_core_overlay_opacity_value, uiState.coreConfig.overlayOpacity), { viewModel.updateCoreSettings { it.copy(overlayOpacity = defaults.overlayOpacity) } }) {
            SyncedSlider(value = uiState.coreConfig.overlayOpacity.toFloat(), onValueChange = { value -> viewModel.updateCoreSettings { it.copy(overlayOpacity = value.roundToInt()) } }, valueRange = 10f..100f, steps = 8)
        }
    }
}

@Composable
private fun ControlsTab(
    uiState: SettingsUiState,
    defaults: VitaCoreConfig,
    viewModel: SettingsViewModel,
    onOpenTouchLayoutEditor: () -> Unit
) {
    val context = LocalContext.current
    val gamepadConnected = rememberControllerConnected()
    SectionCard(title = stringResource(R.string.settings_tab_controls), contentPadding = androidx.compose.foundation.layout.PaddingValues(SettingsSectionContentPadding)) {
        Toggle(stringResource(R.string.settings_core_disable_motion), stringResource(R.string.settings_help_disable_motion), uiState.coreConfig.disableMotion, { enabled -> viewModel.updateCoreSettings { it.copy(disableMotion = enabled) } }, { viewModel.updateCoreSettings { it.copy(disableMotion = defaults.disableMotion) } })
        SliderRow(stringResource(R.string.settings_core_analog_multiplier_label), stringResource(R.string.settings_help_analog_multiplier), stringResource(R.string.settings_core_analog_multiplier_value, uiState.coreConfig.analogMultiplier), { viewModel.updateCoreSettings { it.copy(analogMultiplier = defaults.analogMultiplier) } }) {
            SyncedSlider(value = uiState.coreConfig.analogMultiplier, onValueChange = { value -> viewModel.updateCoreSettings { it.copy(analogMultiplier = (value * 10).roundToInt() / 10f) } }, valueRange = 0.5f..2f, steps = 14)
        }
    }
    SectionCard(title = stringResource(R.string.controls_remap_section), contentPadding = androidx.compose.foundation.layout.PaddingValues(SettingsSectionContentPadding)) {
        ControlsRemapSettingsContent()
    }
    if (touchSettingsShown()) {
        SectionCard(
            title = stringResource(R.string.touch_layout_settings_title),
            contentPadding = androidx.compose.foundation.layout.PaddingValues(SettingsSectionContentPadding)
        ) {
            Text(
                text = stringResource(R.string.touch_layout_settings_description),
                style = MaterialTheme.typography.bodyMedium,
                modifier = Modifier.padding(horizontal = SettingsSectionRowPadding)
            )
            Button(shape = neonButtonShape(), onClick = onOpenTouchLayoutEditor, modifier = Modifier.padding(horizontal = SettingsSectionRowPadding)) {
                Text(stringResource(R.string.touch_layout_edit))
            }
        }
        SectionCard(title = stringResource(R.string.settings_touch_controls_section), contentPadding = androidx.compose.foundation.layout.PaddingValues(SettingsSectionContentPadding)) {
            Toggle(
                stringResource(R.string.settings_touch_haptics),
                stringResource(R.string.settings_help_touch_haptics),
                uiState.coreConfig.touchHaptics,
                { enabled -> viewModel.updateCoreSettings { it.copy(touchHaptics = enabled) } },
                { viewModel.updateCoreSettings { it.copy(touchHaptics = defaults.touchHaptics) } }
            )
            Chips(
                stringResource(R.string.settings_touch_haptics_preset),
                stringResource(R.string.settings_help_touch_haptics_preset),
                { viewModel.updateCoreSettings { it.copy(touchHapticsPreset = defaults.touchHapticsPreset) } }
            ) {
                IntChip(VitaCoreConfig.TOUCH_HAPTICS_PRESET_SOFT, stringResource(R.string.settings_touch_haptics_preset_soft), uiState.coreConfig.touchHapticsPreset, viewModel, enabled = uiState.coreConfig.touchHaptics) { config, value -> config.copy(touchHapticsPreset = value) }
                IntChip(VitaCoreConfig.TOUCH_HAPTICS_PRESET_BALANCED, stringResource(R.string.settings_touch_haptics_preset_balanced), uiState.coreConfig.touchHapticsPreset, viewModel, enabled = uiState.coreConfig.touchHaptics) { config, value -> config.copy(touchHapticsPreset = value) }
                IntChip(VitaCoreConfig.TOUCH_HAPTICS_PRESET_CRISP, stringResource(R.string.settings_touch_haptics_preset_crisp), uiState.coreConfig.touchHapticsPreset, viewModel, enabled = uiState.coreConfig.touchHaptics) { config, value -> config.copy(touchHapticsPreset = value) }
                IntChip(VitaCoreConfig.TOUCH_HAPTICS_PRESET_STRONG, stringResource(R.string.settings_touch_haptics_preset_strong), uiState.coreConfig.touchHapticsPreset, viewModel, enabled = uiState.coreConfig.touchHaptics) { config, value -> config.copy(touchHapticsPreset = value) }
            }
            SliderRow(
                stringResource(R.string.settings_touch_haptics_strength),
                stringResource(R.string.settings_help_touch_haptics_strength),
                stringResource(R.string.settings_gamepad_percent_value, uiState.coreConfig.touchHapticsStrength),
                { viewModel.updateCoreSettings { it.copy(touchHapticsStrength = defaults.touchHapticsStrength) } }
            ) {
                SyncedSlider(
                    enabled = uiState.coreConfig.touchHaptics,
                    value = uiState.coreConfig.touchHapticsStrength.toFloat(),
                    onValueChange = { value -> viewModel.updateCoreSettings { it.copy(touchHapticsStrength = value.roundToInt().coerceIn(10, 100)) } },
                    valueRange = 10f..100f,
                    steps = 17
                )
            }
            VibrationTestRow(
                title = stringResource(R.string.settings_touch_haptics_test),
                description = stringResource(R.string.settings_help_touch_haptics_test),
                enabled = uiState.coreConfig.touchHaptics,
                onClick = viewModel::testTouchHaptics
            )
        }
    }
    if (gyroSettingsShown()) SectionCard(title = stringResource(R.string.settings_gyro_mode), contentPadding = androidx.compose.foundation.layout.PaddingValues(SettingsSectionContentPadding)) {
        Chips(
            stringResource(R.string.settings_gyro_mode),
            stringResource(R.string.settings_help_gyro_mode),
            { viewModel.updateCoreSettings { it.copy(gyroMode = defaults.gyroMode) } }
        ) {
            IntChip(VitaCoreConfig.GYRO_MODE_OFF, stringResource(R.string.settings_gyro_off), uiState.coreConfig.gyroMode, viewModel) { config, value -> config.copy(gyroMode = value) }
            IntChip(VitaCoreConfig.GYRO_MODE_AIM, stringResource(R.string.settings_gyro_aim), uiState.coreConfig.gyroMode, viewModel) { config, value -> config.copy(gyroMode = value) }
            IntChip(VitaCoreConfig.GYRO_MODE_STEERING, stringResource(R.string.settings_gyro_steering), uiState.coreConfig.gyroMode, viewModel) { config, value -> config.copy(gyroMode = value) }
        }
        if (uiState.coreConfig.gyroMode != VitaCoreConfig.GYRO_MODE_OFF &&
            !AndroidGyroscopeInput.isModeAvailable(context, uiState.coreConfig.gyroMode)
        ) {
            Text(
                text = stringResource(R.string.settings_gyro_unavailable),
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.error,
                modifier = Modifier.padding(horizontal = SettingsSectionRowPadding)
            )
        }
        if (uiState.coreConfig.gyroMode != VitaCoreConfig.GYRO_MODE_OFF) {
            SliderRow(
                stringResource(R.string.settings_gyro_sensitivity),
                stringResource(R.string.settings_help_gyro_sensitivity),
                stringResource(R.string.settings_gamepad_percent_value, uiState.coreConfig.gyroSensitivity),
                { viewModel.updateCoreSettings { it.copy(gyroSensitivity = defaults.gyroSensitivity) } }
            ) {
                SyncedSlider(value = uiState.coreConfig.gyroSensitivity.toFloat(), onValueChange = { value -> viewModel.updateCoreSettings { it.copy(gyroSensitivity = value.roundToInt()) } }, valueRange = 25f..300f, steps = 10)
            }
            SliderRow(
                stringResource(R.string.settings_gyro_smoothing),
                stringResource(R.string.settings_help_gyro_smoothing),
                stringResource(R.string.settings_gamepad_percent_value, uiState.coreConfig.gyroSmoothing),
                { viewModel.updateCoreSettings { it.copy(gyroSmoothing = defaults.gyroSmoothing) } }
            ) {
                SyncedSlider(value = uiState.coreConfig.gyroSmoothing.toFloat(), onValueChange = { value -> viewModel.updateCoreSettings { it.copy(gyroSmoothing = value.roundToInt()) } }, valueRange = 0f..90f, steps = 8)
            }
            Toggle(stringResource(R.string.settings_gyro_invert_x), stringResource(R.string.settings_gyro_invert_x_desc), uiState.coreConfig.gyroInvertX, { enabled -> viewModel.updateCoreSettings { it.copy(gyroInvertX = enabled) } }, { viewModel.updateCoreSettings { it.copy(gyroInvertX = defaults.gyroInvertX) } })
            if (uiState.coreConfig.gyroMode == VitaCoreConfig.GYRO_MODE_AIM) {
                Toggle(stringResource(R.string.settings_gyro_invert_y), stringResource(R.string.settings_gyro_invert_y_desc), uiState.coreConfig.gyroInvertY, { enabled -> viewModel.updateCoreSettings { it.copy(gyroInvertY = enabled) } }, { viewModel.updateCoreSettings { it.copy(gyroInvertY = defaults.gyroInvertY) } })
            }
        }
    }
    SectionCard(title = stringResource(R.string.settings_vibration_section), contentPadding = androidx.compose.foundation.layout.PaddingValues(SettingsSectionContentPadding)) {
        Toggle(
            stringResource(R.string.settings_vibration_enable),
            stringResource(R.string.settings_help_vibration_enable),
            uiState.coreConfig.gamepadVibration,
            { enabled -> viewModel.updateCoreSettings { it.copy(gamepadVibration = enabled) } },
            { viewModel.updateCoreSettings { it.copy(gamepadVibration = defaults.gamepadVibration) } }
        )
        SliderRow(
            stringResource(R.string.settings_vibration_strength),
            stringResource(R.string.settings_help_vibration_strength),
            stringResource(R.string.settings_gamepad_percent_value, uiState.coreConfig.gamepadVibrationStrength),
            { viewModel.updateCoreSettings { it.copy(gamepadVibrationStrength = defaults.gamepadVibrationStrength) } }
        ) {
            SyncedSlider(
                enabled = uiState.coreConfig.gamepadVibration,
                value = uiState.coreConfig.gamepadVibrationStrength.toFloat(),
                onValueChange = { value -> viewModel.updateCoreSettings { it.copy(gamepadVibrationStrength = value.roundToInt().coerceIn(0, 100)) } },
                valueRange = 0f..100f,
                steps = 19
            )
        }
        VibrationTestRow(
            title = stringResource(R.string.settings_test_vibration),
            description = stringResource(R.string.settings_help_test_vibration),
            enabled = uiState.coreConfig.gamepadVibration && uiState.coreConfig.gamepadVibrationStrength > 0,
            onClick = {
                viewModel.testVibration()
            }
        )
        Toggle(
            stringResource(R.string.settings_device_vibration_fallback),
            stringResource(R.string.settings_help_device_vibration_fallback),
            uiState.coreConfig.deviceVibrationFallback,
            { enabled -> viewModel.updateCoreSettings { it.copy(deviceVibrationFallback = enabled) } },
            { viewModel.updateCoreSettings { it.copy(deviceVibrationFallback = defaults.deviceVibrationFallback) } }
        )
    }
    SectionCard(title = stringResource(R.string.settings_gamepad_section), contentPadding = androidx.compose.foundation.layout.PaddingValues(SettingsSectionContentPadding)) {
        Text(
            text = stringResource(
                if (gamepadConnected) R.string.settings_gamepad_connected
                else R.string.settings_gamepad_disconnected
            ),
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            modifier = Modifier.padding(horizontal = SettingsSectionRowPadding)
        )
        SliderRow(stringResource(R.string.settings_gamepad_deadzone), stringResource(R.string.settings_help_gamepad_deadzone), stringResource(R.string.settings_gamepad_percent_value, (uiState.coreConfig.gamepadDeadzone * 100f).toInt()), { viewModel.updateCoreSettings { it.copy(gamepadDeadzone = defaults.gamepadDeadzone) } }) {
            SyncedSlider(enabled = gamepadConnected, value = uiState.coreConfig.gamepadDeadzone, onValueChange = { value -> viewModel.updateCoreSettings { it.copy(gamepadDeadzone = (value * 100).roundToInt() / 100f) } }, valueRange = 0f..0.45f, steps = 8)
        }
        SliderRow(stringResource(R.string.settings_gamepad_trigger_threshold), stringResource(R.string.settings_help_gamepad_trigger_threshold), stringResource(R.string.settings_gamepad_percent_value, (uiState.coreConfig.gamepadTriggerThreshold * 100f).toInt()), { viewModel.updateCoreSettings { it.copy(gamepadTriggerThreshold = defaults.gamepadTriggerThreshold) } }) {
            SyncedSlider(enabled = gamepadConnected, value = uiState.coreConfig.gamepadTriggerThreshold, onValueChange = { value -> viewModel.updateCoreSettings { it.copy(gamepadTriggerThreshold = (value * 100).roundToInt() / 100f) } }, valueRange = 0f..0.9f, steps = 8)
        }
        Chips(stringResource(R.string.settings_gamepad_button_profile), stringResource(R.string.settings_help_gamepad_button_profile), { viewModel.updateCoreSettings { it.copy(gamepadButtonProfile = defaults.gamepadButtonProfile) } }) {
            TextChip(VitaCoreConfig.GAMEPAD_PROFILE_STANDARD, stringResource(R.string.settings_gamepad_profile_standard), uiState.coreConfig.gamepadButtonProfile, viewModel, enabled = gamepadConnected) { config, value -> config.copy(gamepadButtonProfile = value) }
            TextChip(VitaCoreConfig.GAMEPAD_PROFILE_SWAP_CROSS_CIRCLE, stringResource(R.string.settings_gamepad_profile_swap_cross_circle), uiState.coreConfig.gamepadButtonProfile, viewModel, enabled = gamepadConnected) { config, value -> config.copy(gamepadButtonProfile = value) }
            TextChip(VitaCoreConfig.GAMEPAD_PROFILE_NINTENDO_FACE, stringResource(R.string.settings_gamepad_profile_nintendo_face), uiState.coreConfig.gamepadButtonProfile, viewModel, enabled = gamepadConnected) { config, value -> config.copy(gamepadButtonProfile = value) }
        }
        Toggle(stringResource(R.string.settings_gamepad_swap_sticks), stringResource(R.string.settings_help_gamepad_swap_sticks), uiState.coreConfig.gamepadSwapSticks, { enabled -> if (gamepadConnected) viewModel.updateCoreSettings { it.copy(gamepadSwapSticks = enabled) } }, { viewModel.updateCoreSettings { it.copy(gamepadSwapSticks = defaults.gamepadSwapSticks) } }, enabled = gamepadConnected)
        Toggle(stringResource(R.string.settings_gamepad_invert_left_y), stringResource(R.string.settings_help_gamepad_invert_y), uiState.coreConfig.gamepadInvertLeftY, { enabled -> if (gamepadConnected) viewModel.updateCoreSettings { it.copy(gamepadInvertLeftY = enabled) } }, { viewModel.updateCoreSettings { it.copy(gamepadInvertLeftY = defaults.gamepadInvertLeftY) } }, enabled = gamepadConnected)
        Toggle(stringResource(R.string.settings_gamepad_invert_right_y), stringResource(R.string.settings_help_gamepad_invert_y), uiState.coreConfig.gamepadInvertRightY, { enabled -> if (gamepadConnected) viewModel.updateCoreSettings { it.copy(gamepadInvertRightY = enabled) } }, { viewModel.updateCoreSettings { it.copy(gamepadInvertRightY = defaults.gamepadInvertRightY) } }, enabled = gamepadConnected)
        GamepadStickTuningRows(
            config = uiState.coreConfig,
            defaults = defaults,
            enabled = gamepadConnected,
            onChange = { transform -> viewModel.updateCoreSettings(transform) }
        )
    }
    GlobalGamepadMappingSection(uiState.coreConfig) { bindings ->
        viewModel.updateCoreSettings { it.copy(gamepadBindings = bindings) }
    }
    GlobalKeyboardMouseSettingsSection()
}

@Composable
private fun CameraTab(uiState: SettingsUiState, defaults: VitaCoreConfig, viewModel: SettingsViewModel) {
    CameraSourceCard(
        title = stringResource(R.string.settings_camera_front),
        slot = "front",
        type = uiState.coreConfig.frontCameraType,
        cameraId = uiState.coreConfig.frontCameraId,
        imagePath = uiState.coreConfig.frontCameraImage,
        onType = { value -> viewModel.updateCoreSettings { it.copy(frontCameraType = value) } },
        onResetType = { viewModel.updateCoreSettings { it.copy(frontCameraType = defaults.frontCameraType) } },
        onCameraId = { id -> viewModel.updateCoreSettings { it.copy(frontCameraId = id) } },
        onImagePath = { path -> viewModel.updateCoreSettings { it.copy(frontCameraImage = path) } }
    )
    CameraSourceCard(
        title = stringResource(R.string.settings_camera_back),
        slot = "back",
        type = uiState.coreConfig.backCameraType,
        cameraId = uiState.coreConfig.backCameraId,
        imagePath = uiState.coreConfig.backCameraImage,
        onType = { value -> viewModel.updateCoreSettings { it.copy(backCameraType = value) } },
        onResetType = { viewModel.updateCoreSettings { it.copy(backCameraType = defaults.backCameraType) } },
        onCameraId = { id -> viewModel.updateCoreSettings { it.copy(backCameraId = id) } },
        onImagePath = { path -> viewModel.updateCoreSettings { it.copy(backCameraImage = path) } }
    )
}

/**
 * One Vita camera slot. Every unusable source ends in a dark frame in the core (no host camera, no
 * permission, missing image), so the UI only has to be honest about it: the Real chip is disabled on a
 * phone without a camera, the Image chip asks for a picture first, and the camera permission is requested
 * here (not in the middle of a game) with a clear state and a way to the app settings.
 */
@Composable
private fun CameraSourceCard(
    title: String,
    slot: String,
    type: Int,
    cameraId: String,
    imagePath: String,
    onType: (Int) -> Unit,
    onResetType: () -> Unit,
    onCameraId: (String) -> Unit,
    onImagePath: (String) -> Unit
) {
    val context = LocalContext.current
    val scope = androidx.compose.runtime.rememberCoroutineScope()
    val cameras = remember { CameraSourceSupport.listCameras(context) }
    val permission = rememberPeripheralPermission(android.Manifest.permission.CAMERA)
    val failedMessage = stringResource(R.string.settings_camera_image_failed)
    val picker = androidx.activity.compose.rememberLauncherForActivityResult(
        androidx.activity.result.contract.ActivityResultContracts.OpenDocument()
    ) { uri: android.net.Uri? ->
        uri ?: return@rememberLauncherForActivityResult
        scope.launch {
            val path = withContext(Dispatchers.IO) { CameraSourceSupport.importImage(context, uri, slot) }
            if (path != null) {
                onImagePath(path)
                onType(VitaCoreConfig.CAMERA_SOURCE_IMAGE)
            } else {
                Toast.makeText(context, failedMessage, Toast.LENGTH_SHORT).show()
            }
        }
    }
    val imageMissing = remember(imagePath) { CameraSourceSupport.isImageMissing(imagePath) }
    val imageUsable = imagePath.isNotBlank() && !imageMissing
    SectionCard(title = title, contentPadding = androidx.compose.foundation.layout.PaddingValues(SettingsSectionContentPadding)) {
        Chips(
            title = stringResource(R.string.settings_camera_source),
            description = stringResource(R.string.settings_help_camera_source),
            onResetDefault = onResetType
        ) {
            FilterChip(
                shape = neonChipShape(),
                selected = type == VitaCoreConfig.CAMERA_SOURCE_SOLID,
                onClick = { onType(VitaCoreConfig.CAMERA_SOURCE_SOLID) },
                colors = appFilterChipColors(),
                label = { Text(stringResource(R.string.settings_camera_source_solid)) }
            )
            FilterChip(
                shape = neonChipShape(),
                selected = type == VitaCoreConfig.CAMERA_SOURCE_IMAGE,
                // Without a (still existing) picture the chip first asks for one; the source is only
                // switched once an image was imported.
                onClick = {
                    if (imageUsable) onType(VitaCoreConfig.CAMERA_SOURCE_IMAGE) else picker.safeLaunch(arrayOf("image/*")) { context.showNoDocumentPickerMessage() }
                },
                colors = appFilterChipColors(),
                label = { Text(stringResource(R.string.settings_camera_source_image)) }
            )
            FilterChip(
                shape = neonChipShape(),
                selected = type == VitaCoreConfig.CAMERA_SOURCE_REAL,
                enabled = cameras.isNotEmpty(),
                onClick = {
                    onType(VitaCoreConfig.CAMERA_SOURCE_REAL)
                    if (permission.status == com.sbro.emucorev.core.PermissionStatus.CAN_REQUEST) permission.requestOrOpenSettings()
                },
                colors = appFilterChipColors(),
                label = { Text(stringResource(R.string.settings_camera_source_real)) }
            )
        }
        when (type) {
            VitaCoreConfig.CAMERA_SOURCE_IMAGE -> SettingsActionRow(
                icon = Icons.Rounded.Image,
                title = stringResource(R.string.settings_camera_image_title),
                subtitle = stringResource(
                    when {
                        imagePath.isBlank() -> if (LocalTvUiEnvironment.current.enabled) R.string.settings_camera_image_none_tv else R.string.settings_camera_image_none
                        imageMissing -> R.string.settings_camera_image_missing
                        else -> if (LocalTvUiEnvironment.current.enabled) R.string.settings_camera_image_selected_tv else R.string.settings_camera_image_selected
                    }
                ),
                onClick = { picker.safeLaunch(arrayOf("image/*")) { context.showNoDocumentPickerMessage() } }
            )
            VitaCoreConfig.CAMERA_SOURCE_REAL -> if (cameras.isEmpty()) {
                CameraHint(stringResource(R.string.settings_camera_none_hint))
            } else {
                Chips(
                    title = stringResource(R.string.settings_camera_device),
                    description = stringResource(R.string.settings_help_camera_device),
                    onResetDefault = { onCameraId("") }
                ) {
                    FilterChip(
                        shape = neonChipShape(),
                        selected = cameraId.isBlank(),
                        onClick = { onCameraId("") },
                        colors = appFilterChipColors(),
                        label = { Text(stringResource(R.string.settings_camera_device_auto)) }
                    )
                    cameras.forEach { camera ->
                        FilterChip(
                            shape = neonChipShape(),
                            // Older configs hold SDL's full device name, which ends in " [<camera2 id>]".
                            selected = cameraId == camera.id || cameraId.endsWith(" [${camera.id}]"),
                            onClick = { onCameraId(camera.id) },
                            colors = appFilterChipColors(),
                            label = {
                                Text(
                                    stringResource(
                                        when (camera.facing) {
                                            DeviceCamera.FACING_FRONT -> R.string.settings_camera_device_front
                                            DeviceCamera.FACING_BACK -> R.string.settings_camera_device_back
                                            else -> R.string.settings_camera_device_external
                                        },
                                        camera.id
                                    )
                                )
                            }
                        )
                    }
                }
                PermissionRow(
                    icon = Icons.Rounded.CameraAlt,
                    title = stringResource(R.string.settings_camera_permission_title),
                    permission = permission
                )
                if (!permission.granted) CameraHint(stringResource(R.string.settings_camera_permission_denied_hint))
            }
        }
    }
}

@Composable
private fun CameraHint(text: String) {
    Text(
        text = text,
        style = MaterialTheme.typography.bodySmall,
        color = MaterialTheme.colorScheme.onSurfaceVariant,
        modifier = Modifier.padding(horizontal = SettingsSectionRowPadding, vertical = 6.dp)
    )
}

/** Status row of a runtime permission: tapping asks for it, or opens the app settings once it is blocked. */
@Composable
private fun PermissionRow(icon: ImageVector, title: String, permission: PeripheralPermissionState) {
    SettingsActionRow(
        icon = icon,
        title = title,
        subtitle = stringResource(
            when (permission.status) {
                com.sbro.emucorev.core.PermissionStatus.GRANTED -> R.string.settings_permission_granted
                com.sbro.emucorev.core.PermissionStatus.CAN_REQUEST -> if (LocalTvUiEnvironment.current.enabled) R.string.settings_permission_can_request_tv else R.string.settings_permission_can_request
                com.sbro.emucorev.core.PermissionStatus.BLOCKED -> if (LocalTvUiEnvironment.current.enabled) R.string.settings_permission_blocked_tv else R.string.settings_permission_blocked
            }
        ),
        onClick = { if (!permission.granted) permission.requestOrOpenSettings() }
    )
}

@Composable
private fun MicrophoneSection(uiState: SettingsUiState, defaults: VitaCoreConfig, viewModel: SettingsViewModel) {
    val context = LocalContext.current
    val config = uiState.coreConfig
    val permission = rememberPeripheralPermission(android.Manifest.permission.RECORD_AUDIO)
    val devices = remember(permission.status, config.micInputDevice) { MicrophoneSupport.listInputDevices(context) }
    SectionCard(title = stringResource(R.string.settings_mic_title), contentPadding = androidx.compose.foundation.layout.PaddingValues(SettingsSectionContentPadding)) {
        Toggle(
            stringResource(R.string.settings_mic_enable),
            stringResource(R.string.settings_help_mic_enable),
            config.micEnabled,
            { enabled -> viewModel.updateCoreSettings { it.copy(micEnabled = enabled) } },
            { viewModel.updateCoreSettings { it.copy(micEnabled = defaults.micEnabled) } }
        )
        PermissionRow(
            icon = Icons.Rounded.Mic,
            title = stringResource(R.string.settings_mic_permission_title),
            permission = permission
        )
        if (devices.isNotEmpty()) {
            Chips(stringResource(R.string.settings_mic_input_device), stringResource(R.string.settings_help_mic_input_device), { viewModel.updateCoreSettings { it.copy(micInputDevice = defaults.micInputDevice) } }) {
                FilterChip(
                    shape = neonChipShape(),
                    selected = config.micInputDevice.isBlank(),
                    onClick = { viewModel.updateCoreSettings { it.copy(micInputDevice = "") } },
                    colors = appFilterChipColors(),
                    label = { Text(stringResource(R.string.settings_mic_input_auto)) }
                )
                devices.forEach { device ->
                    FilterChip(
                        shape = neonChipShape(),
                        selected = config.micInputDevice == device.key,
                        onClick = { viewModel.updateCoreSettings { it.copy(micInputDevice = device.key) } },
                        colors = appFilterChipColors(),
                        label = { Text(micDeviceLabel(device)) }
                    )
                }
            }
        }
        SliderRow(stringResource(R.string.settings_mic_gain), stringResource(R.string.settings_help_mic_gain), stringResource(R.string.settings_mic_gain_value, config.micGainPercent), { viewModel.updateCoreSettings { it.copy(micGainPercent = defaults.micGainPercent) } }) {
            SyncedSlider(value = config.micGainPercent.toFloat(), onValueChange = { value -> viewModel.updateCoreSettings { it.copy(micGainPercent = value.roundToInt()) } }, valueRange = MIC_GAIN_MIN.toFloat()..MIC_GAIN_MAX.toFloat())
        }
        MicTestRow(
            deviceId = resolveMicDeviceId(config.micInputDevice, devices),
            gainPercent = config.micGainPercent,
            permissionGranted = permission.granted
        )
    }
}

@Composable
internal fun micDeviceLabel(device: MicInputDevice): String {
    val kind = stringResource(
        when (device.kind) {
            MicDeviceKind.BUILT_IN -> R.string.settings_mic_device_builtin
            MicDeviceKind.USB -> R.string.settings_mic_device_usb
            MicDeviceKind.BLUETOOTH -> R.string.settings_mic_device_bluetooth
            MicDeviceKind.WIRED -> R.string.settings_mic_device_wired
            MicDeviceKind.OTHER -> R.string.settings_mic_device_other
        }
    )
    return if (device.name.isBlank() || device.kind == MicDeviceKind.BUILT_IN) kind else "$kind (${device.name})"
}

/** Starts a short live capture so the user can see the chosen device and gain react to their voice. */
@Composable
private fun MicTestRow(deviceId: Int, gainPercent: Int, permissionGranted: Boolean) {
    val context = LocalContext.current
    var testing by remember { mutableStateOf(false) }
    var level by remember { mutableStateOf(0f) }
    val gain = androidx.compose.runtime.rememberUpdatedState(gainPercent)
    LaunchedEffect(testing, deviceId, permissionGranted) {
        level = 0f
        if (testing && permissionGranted) {
            MicrophoneSupport.levels(context, deviceId) { gain.value }.collect { level = it }
        }
    }
    val lifecycleOwner = androidx.lifecycle.compose.LocalLifecycleOwner.current
    androidx.compose.runtime.DisposableEffect(lifecycleOwner) {
        val observer = androidx.lifecycle.LifecycleEventObserver { _, event ->
            if (event == androidx.lifecycle.Lifecycle.Event.ON_PAUSE) testing = false
        }
        lifecycleOwner.lifecycle.addObserver(observer)
        onDispose { lifecycleOwner.lifecycle.removeObserver(observer) }
    }
    Column(modifier = Modifier.padding(horizontal = SettingsSectionRowPadding, vertical = 6.dp)) {
        Button(
            shape = neonButtonShape(),
            enabled = permissionGranted,
            onClick = { testing = !testing },
            modifier = Modifier.fillMaxWidth()
        ) {
            Text(stringResource(if (testing) R.string.settings_mic_test_stop else R.string.settings_mic_test_start))
        }
        if (testing) {
            LinearProgressIndicator(
                progress = { level },
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(top = 10.dp)
            )
        } else if (!permissionGranted) {
            Text(
                text = stringResource(R.string.settings_mic_test_needs_permission),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier.padding(top = 6.dp)
            )
        }
    }
}

@Composable
private fun SystemTab(uiState: SettingsUiState, defaults: VitaCoreConfig, viewModel: SettingsViewModel) {
    FirmwareSection(uiState.storagePath)
    SectionCard(title = stringResource(R.string.settings_tab_system), contentPadding = androidx.compose.foundation.layout.PaddingValues(SettingsSectionContentPadding)) {
        SliderRow(
            stringResource(R.string.settings_frame_limit),
            stringResource(R.string.settings_help_frame_limit),
            if (uiState.coreConfig.frameLimit == FrameLimit.AUTO) {
                stringResource(R.string.settings_frame_limit_auto)
            } else {
                stringResource(R.string.settings_frame_limit_value, FrameLimit.normalize(uiState.coreConfig.frameLimit))
            },
            { viewModel.updateCoreSettings { it.copy(frameLimit = defaults.frameLimit) } }
        ) {
            SyncedSlider(
                value = FrameLimit.toSlider(uiState.coreConfig.frameLimit),
                onValueChange = { value -> viewModel.updateCoreSettings { it.copy(frameLimit = FrameLimit.fromSlider(value)) } },
                valueRange = FrameLimit.sliderRange,
                steps = FrameLimit.SLIDER_STEPS
            )
        }
        Toggle(stringResource(R.string.settings_http_features), stringResource(R.string.settings_help_http_features), uiState.coreConfig.httpEnable, { enabled -> viewModel.updateCoreSettings { it.copy(httpEnable = enabled) } }, { viewModel.updateCoreSettings { it.copy(httpEnable = defaults.httpEnable) } })
        if (CHEATS_ENABLED) {
            Toggle(stringResource(R.string.settings_enable_cheats), stringResource(R.string.cheat_manager_enable_desc), uiState.coreConfig.enableCheats, { enabled -> viewModel.updateCoreSettings { it.copy(enableCheats = enabled) } }, { viewModel.updateCoreSettings { it.copy(enableCheats = defaults.enableCheats) } })
        }
        Toggle(stringResource(R.string.settings_psn_signed_in), stringResource(R.string.settings_help_psn_signed_in), uiState.coreConfig.psnSignedIn, { enabled -> viewModel.updateCoreSettings { it.copy(psnSignedIn = enabled) } }, { viewModel.updateCoreSettings { it.copy(psnSignedIn = defaults.psnSignedIn) } })
        SliderRow(stringResource(R.string.settings_file_loading_delay), stringResource(R.string.settings_help_file_loading_delay), stringResource(R.string.settings_file_loading_delay_value, uiState.coreConfig.fileLoadingDelay), { viewModel.updateCoreSettings { it.copy(fileLoadingDelay = defaults.fileLoadingDelay) } }) {
            SyncedSlider(value = uiState.coreConfig.fileLoadingDelay.toFloat(), onValueChange = { value -> viewModel.updateCoreSettings { it.copy(fileLoadingDelay = value.roundToInt().coerceIn(0, 500)) } }, valueRange = 0f..500f, steps = 0)
        }
    }
}

@Composable
private fun AdvancedTab(uiState: SettingsUiState, defaults: VitaCoreConfig, viewModel: SettingsViewModel) {
    SectionCard(title = stringResource(R.string.settings_tab_advanced), contentPadding = androidx.compose.foundation.layout.PaddingValues(SettingsSectionContentPadding)) {
        if (BuildConfig.DEBUG) {
            Toggle(stringResource(R.string.settings_validation_layer), stringResource(R.string.settings_help_validation_layer), uiState.coreConfig.validationLayer, { enabled -> viewModel.updateCoreSettings { it.copy(validationLayer = enabled) } }, { viewModel.updateCoreSettings { it.copy(validationLayer = defaults.validationLayer) } })
            Toggle(stringResource(R.string.settings_log_active_shaders), stringResource(R.string.settings_help_log_active_shaders), uiState.coreConfig.logActiveShaders, { enabled -> viewModel.updateCoreSettings { it.copy(logActiveShaders = enabled) } }, { viewModel.updateCoreSettings { it.copy(logActiveShaders = defaults.logActiveShaders) } })
            Toggle(stringResource(R.string.settings_compatibility_warnings), stringResource(R.string.settings_help_compatibility_warnings), uiState.coreConfig.logCompatWarn, { enabled -> viewModel.updateCoreSettings { it.copy(logCompatWarn = enabled) } }, { viewModel.updateCoreSettings { it.copy(logCompatWarn = defaults.logCompatWarn) } })
            Toggle(stringResource(R.string.settings_archive_install_log), stringResource(R.string.settings_help_archive_install_log), uiState.coreConfig.archiveLog, { enabled -> viewModel.updateCoreSettings { it.copy(archiveLog = enabled) } }, { viewModel.updateCoreSettings { it.copy(archiveLog = defaults.archiveLog) } })
        }
        Chips(
            title = stringResource(R.string.settings_screenshot_format),
            description = stringResource(R.string.settings_help_screenshot_format),
            onResetDefault = { viewModel.updateCoreSettings { it.copy(screenshotFormat = defaults.screenshotFormat) } }
        ) {
            IntChip(VitaCoreConfig.SCREENSHOT_FORMAT_NONE, stringResource(R.string.settings_screenshot_format_none), uiState.coreConfig.screenshotFormat, viewModel) { c, v -> c.copy(screenshotFormat = v) }
            IntChip(VitaCoreConfig.SCREENSHOT_FORMAT_JPEG, stringResource(R.string.settings_screenshot_format_jpeg), uiState.coreConfig.screenshotFormat, viewModel) { c, v -> c.copy(screenshotFormat = v) }
            IntChip(VitaCoreConfig.SCREENSHOT_FORMAT_PNG, stringResource(R.string.settings_screenshot_format_png), uiState.coreConfig.screenshotFormat, viewModel) { c, v -> c.copy(screenshotFormat = v) }
        }
    }
}

@Composable
private fun StorageTab(
    uiState: SettingsUiState,
    viewModel: SettingsViewModel,
    onOpenFileManager: () -> Unit,
    selectStorageLocation: (String) -> Unit,
    dismissStorageMigrationDialog: () -> Unit,
    createBackupClick: () -> Unit,
    restoreBackupClick: () -> Unit
) {
    var storagePickerVisible by rememberSaveable { mutableStateOf(false) }
    var pendingStorageRootPath by rememberSaveable { mutableStateOf<String?>(null) }
    var showDriveBackupDialog by rememberSaveable { mutableStateOf(false) }
    val pendingStorageLocation = uiState.storageLocations.firstOrNull { it.rootPath == pendingStorageRootPath }

    SectionCard(title = stringResource(R.string.settings_storage_title), contentPadding = androidx.compose.foundation.layout.PaddingValues(SettingsSectionContentPadding)) {
        Text(text = stringResource(R.string.settings_storage_body), color = MaterialTheme.colorScheme.onSurface.copy(alpha = 0.82f))
        if (uiState.storageLocations.size > 1) {
            Text(
                text = stringResource(R.string.settings_storage_change_note),
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                style = MaterialTheme.typography.bodySmall,
                modifier = Modifier.padding(top = 10.dp)
            )
        }
        Text(text = uiState.storagePath, modifier = Modifier.padding(top = 12.dp), color = MaterialTheme.colorScheme.primary)
        if (uiState.storageChangeInProgress) {
            Text(
                text = stringResource(R.string.settings_storage_migrating),
                color = MaterialTheme.colorScheme.primary,
                style = MaterialTheme.typography.bodySmall,
                modifier = Modifier.padding(top = 8.dp)
            )
        }
        Button(
            shape = neonButtonShape(),
            onClick = { storagePickerVisible = true },
            enabled = !uiState.storageChangeInProgress,
            modifier = Modifier.padding(top = 12.dp)
        ) {
            Text(stringResource(R.string.settings_change_storage))
        }
    }
    FileManagerSettingRow(onClick = onOpenFileManager)
    SettingsStorageDialog(
        visible = storagePickerVisible,
        storageLocations = uiState.storageLocations,
        enabled = !uiState.storageChangeInProgress,
        onSelected = { location ->
            if (!location.selected) {
                pendingStorageRootPath = location.rootPath
            }
            storagePickerVisible = false
        },
        onDismiss = { storagePickerVisible = false }
    )
    pendingStorageLocation?.let { location ->
        StorageChangeConfirmDialog(
            location = location,
            index = uiState.storageLocations.indexOf(location),
            onConfirm = {
                pendingStorageRootPath = null
                selectStorageLocation(location.rootPath)
            },
            onDismiss = { pendingStorageRootPath = null }
        )
    }
    StorageMigrationDialog(
        state = uiState.storageMigration,
        inProgress = uiState.storageChangeInProgress,
        onDismiss = dismissStorageMigrationDialog
    )
    SectionCard(title = stringResource(R.string.settings_backup_title), contentPadding = androidx.compose.foundation.layout.PaddingValues(SettingsSectionContentPadding)) {
        Text(
            text = stringResource(R.string.settings_backup_body),
            color = MaterialTheme.colorScheme.onSurface.copy(alpha = 0.82f)
        )
        Button(shape = neonButtonShape(), onClick = restoreBackupClick, modifier = Modifier.padding(top = 12.dp)) {
            Text(stringResource(R.string.settings_backup_restore))
        }
        Button(shape = neonButtonShape(), onClick = createBackupClick, modifier = Modifier.padding(top = 8.dp)) {
            Text(stringResource(R.string.settings_backup_create))
        }
    }
    SettingsActionRow(
        icon = Icons.Rounded.CloudSync,
        title = stringResource(R.string.drive_title),
        subtitle = stringResource(R.string.drive_private),
        onClick = { showDriveBackupDialog = true }
    )
    if (showDriveBackupDialog) {
        CloudProfilesDialog(
            onDismiss = { showDriveBackupDialog = false },
            firebaseAvailable = false,
            initialDrive = true
        )
    }
    ClearCacheSection(cacheSizeBytes = uiState.cacheSizeBytes, viewModel = viewModel)
}

@Composable
private fun SettingsActionRow(
    icon: ImageVector,
    title: String,
    subtitle: String,
    onClick: () -> Unit
) {
    Surface(
        modifier = (Modifier
            .fillMaxWidth()
            .padding(horizontal = SettingsSectionRowPadding)
            .neonCornerAccent(
                accent = neonAccentColor(title.hashCode().mod(3)),
                markSize = 9.dp
            )).controllerFocus(shape = neonShape(18.dp)),
        shape = neonShape(18.dp),
        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.22f),
        tonalElevation = 0.dp,
        shadowElevation = 0.dp,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.55f)),
        onClick = onClick
    ) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = SettingsCardInnerPadding, vertical = 10.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(14.dp)
        ) {
            Box(
                modifier = Modifier
                    .size(38.dp)
                    .clip(neonShape(12.dp))
                    .background(MaterialTheme.colorScheme.primary.copy(alpha = 0.10f)),
                contentAlignment = Alignment.Center
            ) {
                Icon(
                    imageVector = icon,
                    contentDescription = null,
                    tint = MaterialTheme.colorScheme.primary,
                    modifier = Modifier.size(20.dp)
                )
            }
            Column(modifier = Modifier.weight(1f)) {
                Text(
                    text = title,
                    style = MaterialTheme.typography.bodyLarge,
                    color = MaterialTheme.colorScheme.onSurface
                )
                Text(
                    text = subtitle,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
        }
    }
}

@Composable
private fun ClearCacheSection(
    cacheSizeBytes: Long,
    viewModel: SettingsViewModel
) {
    val context = LocalContext.current
    var confirmVisible by rememberSaveable { mutableStateOf(false) }
    var clearing by rememberSaveable { mutableStateOf(false) }
    val formattedSize = remember(cacheSizeBytes) {
        android.text.format.Formatter.formatShortFileSize(context, cacheSizeBytes)
    }

    LaunchedEffect(Unit) {
        viewModel.refreshCacheSize()
    }

    SectionCard(
        title = stringResource(R.string.settings_clear_cache_title),
        contentPadding = androidx.compose.foundation.layout.PaddingValues(SettingsSectionContentPadding)
    ) {
        Text(
            text = stringResource(R.string.settings_clear_cache_body),
            color = MaterialTheme.colorScheme.onSurface.copy(alpha = 0.82f)
        )
        Text(
            text = stringResource(R.string.settings_clear_cache_size, formattedSize),
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            modifier = Modifier.padding(top = 8.dp)
        )
        Button(
            shape = neonButtonShape(),
            onClick = { confirmVisible = true },
            enabled = !clearing && cacheSizeBytes > 0L,
            modifier = Modifier.padding(top = 12.dp)
        ) {
            Text(stringResource(R.string.settings_clear_cache_action))
        }
        if (cacheSizeBytes <= 0L) {
            Text(
                text = stringResource(R.string.settings_clear_cache_empty),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier.padding(top = 8.dp)
            )
        }
    }

    if (confirmVisible) {
        AlertDialog(
            onDismissRequest = { if (!clearing) confirmVisible = false },
            title = { Text(stringResource(R.string.settings_clear_cache_confirm_title)) },
            text = { Text(stringResource(R.string.settings_clear_cache_confirm_message, formattedSize)) },
            confirmButton = {
                Button(
                    shape = neonButtonShape(),
                    enabled = !clearing,
                    onClick = {
                        clearing = true
                        viewModel.clearCaches { result ->
                            clearing = false
                            confirmVisible = false
                            val message = result.fold(
                                onSuccess = { cleared ->
                                    context.getString(
                                        R.string.settings_clear_cache_done,
                                        android.text.format.Formatter.formatShortFileSize(context, cleared.bytesFreed)
                                    )
                                },
                                onFailure = { context.getString(R.string.settings_clear_cache_failed) }
                            )
                            Toast.makeText(context, message, Toast.LENGTH_SHORT).show()
                        }
                    }
                ) {
                    Text(stringResource(R.string.settings_clear_cache_confirm_action))
                }
            },
            dismissButton = {
                TextButton(enabled = !clearing, onClick = { confirmVisible = false }) {
                    Text(stringResource(R.string.common_cancel))
                }
            }
        )
    }
}

@Composable
private fun StorageChangeConfirmDialog(
    location: VitaStorageLocation,
    index: Int,
    onConfirm: () -> Unit,
    onDismiss: () -> Unit
) {
    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text(stringResource(R.string.settings_storage_confirm_title)) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
                Text(stringResource(R.string.settings_storage_confirm_body, storageLocationLabel(location, index)))
                Text(
                    text = location.vitaPath,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
        },
        confirmButton = {
            Button(shape = neonButtonShape(), onClick = onConfirm) {
                Text(stringResource(R.string.settings_storage_confirm_action))
            }
        },
        dismissButton = {
            TextButton(onClick = onDismiss) {
                Text(stringResource(R.string.common_cancel))
            }
        }
    )
}

@Composable
private fun StorageMigrationDialog(
    state: StorageMigrationUiState,
    inProgress: Boolean,
    onDismiss: () -> Unit
) {
    if (!state.visible) return

    val animatedProgress by animateFloatAsState(
        targetValue = state.progress.coerceIn(0f, 1f),
        animationSpec = tween(260),
        label = "storage-migration-progress"
    )
    val hasError = state.errorMessage != null
    val maxDialogHeight = (LocalConfiguration.current.screenHeightDp.dp - 36.dp).coerceAtLeast(220.dp)

    Dialog(
        onDismissRequest = {
            if (!inProgress) onDismiss()
        },
        properties = DialogProperties(
            usePlatformDefaultWidth = false,
            dismissOnBackPress = !inProgress,
            dismissOnClickOutside = !inProgress
        )
    ) {
        Surface(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 18.dp, vertical = 18.dp)
                .heightIn(max = maxDialogHeight),
            shape = neonShape(30.dp),
            color = MaterialTheme.colorScheme.surface,
            tonalElevation = 8.dp,
            shadowElevation = 16.dp,
            border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.58f))
        ) {
            Column(
                modifier = Modifier
                    .fadingVerticalScroll(rememberScrollState())
                    .padding(22.dp),
                verticalArrangement = Arrangement.spacedBy(16.dp)
            ) {
                Text(
                    text = if (hasError) {
                        stringResource(R.string.settings_storage_migration_failed)
                    } else {
                        stringResource(R.string.settings_storage_migration_title)
                    },
                    style = MaterialTheme.typography.titleLarge.copy(fontWeight = FontWeight.Bold),
                    color = if (hasError) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurface
                )
                Text(
                    text = if (hasError) {
                        state.errorMessage.orEmpty()
                    } else {
                        stringResource(R.string.settings_storage_migration_body)
                    },
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
                LinearProgressIndicator(
                    progress = { animatedProgress },
                    modifier = Modifier.fillMaxWidth(),
                    trackColor = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.82f)
                )
                Text(
                    text = stringResource(
                        R.string.settings_storage_migration_count,
                        state.copiedFiles + state.skippedFiles,
                        state.totalFiles
                    ),
                    style = MaterialTheme.typography.labelLarge.copy(fontWeight = FontWeight.SemiBold),
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
                state.currentPath?.takeIf { it.isNotBlank() }?.let { currentPath ->
                    Text(
                        text = currentPath,
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant
                    )
                }
                if (!inProgress) {
                    Button(
                        shape = neonButtonShape(),
                        onClick = onDismiss,
                        modifier = Modifier.fillMaxWidth()
                    ) {
                        Text(stringResource(R.string.common_close))
                    }
                }
            }
        }
    }
}

@Composable
private fun SettingsStorageDialog(
    visible: Boolean,
    storageLocations: List<VitaStorageLocation>,
    enabled: Boolean,
    onSelected: (VitaStorageLocation) -> Unit,
    onDismiss: () -> Unit
) {
    if (!visible) return
    SettingsStyledDialog(
        title = stringResource(R.string.settings_change_storage),
        eyebrow = stringResource(R.string.app_name_emucorev),
        icon = Icons.Rounded.SdStorage,
        onDismissRequest = onDismiss
    ) {
        Text(
            text = stringResource(if (storageLocations.size > 1) R.string.settings_storage_change_note else R.string.onboarding_storage_only_default),
            style = MaterialTheme.typography.bodyLarge,
            color = MaterialTheme.colorScheme.onSurfaceVariant
        )
        storageLocations.forEachIndexed { index, location ->
            val interactionSource = remember { MutableInteractionSource() }
            val shape = neonShape(18.dp)
            val contentAlpha = if (enabled) 1f else 0.52f
            Surface(
                modifier = Modifier.fillMaxWidth()
                    .gamepadFocusableCard(enabled = enabled, shape = shape, interactionSource = interactionSource, addFocusTarget = false),
                shape = shape,
                color = if (location.selected) MaterialTheme.colorScheme.primaryContainer.copy(alpha = 0.62f)
                    else MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.56f),
                border = androidx.compose.foundation.BorderStroke(
                    if (location.selected) 2.dp else 1.dp,
                    if (location.selected) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.outlineVariant
                ),
                interactionSource = interactionSource,
                enabled = enabled,
                onClick = { if (enabled) onSelected(location) }
            ) {
                Row(modifier = Modifier.padding(14.dp), verticalAlignment = Alignment.CenterVertically) {
                    Icon(
                        imageVector = if (location.removable) Icons.Rounded.SdStorage else Icons.Rounded.PhoneAndroid,
                        contentDescription = null,
                        tint = MaterialTheme.colorScheme.primary.copy(alpha = contentAlpha),
                        modifier = Modifier.size(28.dp)
                    )
                    Spacer(Modifier.width(12.dp))
                    Column(modifier = Modifier.weight(1f)) {
                        Text(
                            text = storageLocationLabel(location, index),
                            style = MaterialTheme.typography.titleMedium,
                            fontWeight = FontWeight.SemiBold,
                            color = MaterialTheme.colorScheme.onSurface.copy(alpha = contentAlpha)
                        )
                        Text(
                            text = location.vitaPath,
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant.copy(alpha = contentAlpha)
                        )
                    }
                    if (location.selected) {
                        Spacer(Modifier.width(8.dp))
                        Icon(Icons.Rounded.CheckCircle, contentDescription = null, tint = MaterialTheme.colorScheme.primary)
                    }
                }
            }
        }
        TextButton(onClick = onDismiss, modifier = Modifier.fillMaxWidth()) {
            Text(stringResource(R.string.common_close))
        }
    }
}

@Composable
private fun storageLocationLabel(location: VitaStorageLocation, index: Int): String = when {
    location.removable -> stringResource(R.string.settings_storage_location_sd)
    index == 0 -> stringResource(R.string.settings_storage_location_internal)
    else -> stringResource(R.string.settings_storage_location_external)
}

@Composable
private fun AboutTab(onOpenDiscord: () -> Unit) {
    val context = LocalContext.current
    val uriHandler = LocalUriHandler.current
    val packageInfo = remember {
        try {
            context.packageManager.getPackageInfo(context.packageName, 0)
        } catch (_: Exception) {
            null
        }
    }
    val versionName = packageInfo?.versionName ?: "1.0.0"

    Column(verticalArrangement = Arrangement.spacedBy(16.dp)) {
        SectionCard(
            title = stringResource(R.string.settings_about_title),
            contentPadding = androidx.compose.foundation.layout.PaddingValues(SettingsSectionContentPadding)
        ) {
            LinkItem(
                icon = Icons.Rounded.Info,
                title = stringResource(R.string.settings_about_version),
                subtitle = stringResource(R.string.settings_about_version_value, versionName),
                onClick = {}
            )
            LinkItem(
                icon = Icons.Rounded.Memory,
                title = stringResource(R.string.settings_emulation_core),
                subtitle = formatCoreDisplayName(null),
                onClick = {}
            )
            Text(
                text = stringResource(R.string.settings_about_body_extended),
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier.padding(horizontal = SettingsSectionRowPadding)
            )
        }

        SectionCard(
            title = stringResource(R.string.settings_about_community_title),
            contentPadding = androidx.compose.foundation.layout.PaddingValues(SettingsSectionContentPadding)
        ) {
            LinkItem(
                icon = Icons.Rounded.Language,
                title = stringResource(R.string.settings_about_website),
                subtitle = stringResource(R.string.settings_about_website_desc),
                onClick = { uriHandler.openUri(EmuCoreWebsiteUrl) }
            )
            LinkItem(
                icon = Icons.Rounded.Code,
                title = stringResource(R.string.settings_about_repository),
                subtitle = stringResource(R.string.settings_about_repository_desc),
                onClick = { uriHandler.openUri(EmuCoreRepositoryUrl) }
            )
    LinkItem(
        icon = Icons.Rounded.Groups,
        title = stringResource(R.string.settings_about_discord),
        subtitle = stringResource(R.string.settings_about_discord_desc),
        onClick = onOpenDiscord
    )
            LinkItem(
                icon = Icons.Rounded.Favorite,
                title = stringResource(R.string.settings_about_support),
                subtitle = stringResource(R.string.settings_about_support_desc),
                onClick = { uriHandler.openUri(EmuCoreSupportUrl) }
            )
            LinkItem(
                icon = Icons.Rounded.Info,
                title = stringResource(R.string.settings_about_privacy_policy),
                subtitle = stringResource(R.string.settings_about_privacy_policy_desc),
                onClick = { uriHandler.openUri(PrivacyPolicyUrl) }
            )
        }

        SectionCard(
            title = stringResource(R.string.settings_developer),
            contentPadding = androidx.compose.foundation.layout.PaddingValues(SettingsSectionContentPadding)
        ) {
            Text(
                text = stringResource(R.string.settings_created_by_sbro),
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier.padding(horizontal = SettingsSectionRowPadding)
            )
            LinkItem(
                icon = Icons.Rounded.Link,
                title = stringResource(R.string.settings_play_store_profile),
                subtitle = stringResource(R.string.settings_play_store_profile_desc),
                onClick = { uriHandler.openUri(SashkinAppsPlayStoreUrl) }
            )
        }

        SectionCard(
            title = stringResource(R.string.settings_core_source_code),
            contentPadding = androidx.compose.foundation.layout.PaddingValues(SettingsSectionContentPadding)
        ) {
            Text(
                text = stringResource(R.string.settings_core_source_description),
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier.padding(horizontal = SettingsSectionRowPadding)
            )
            LinkItem(
                icon = Icons.Rounded.Code,
                title = stringResource(R.string.settings_ecv_source),
                subtitle = stringResource(R.string.settings_ecv_source_desc),
                onClick = { uriHandler.openUri(EmuCoreRepositoryUrl) }
            )
        }
    }
}

@Composable
private fun LinkItem(
    icon: ImageVector,
    title: String,
    subtitle: String,
    onClick: () -> Unit
) {
    Surface(
        modifier = (Modifier
            .fillMaxWidth()
            .neonCornerAccent(
                accent = neonAccentColor(title.hashCode().mod(3)),
                markSize = 9.dp
            )).controllerFocus(shape = neonShape(18.dp)),
        shape = neonShape(18.dp),
        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.3f),
        tonalElevation = 0.dp,
        shadowElevation = 0.dp,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.55f)),
        onClick = onClick
    ) {
        Row(
            modifier = Modifier.padding(horizontal = SettingsCardInnerPadding, vertical = SettingsCardInnerPadding),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Box(
                modifier = Modifier
                    .size(38.dp)
                    .clip(neonShape(12.dp))
                    .background(MaterialTheme.colorScheme.primary.copy(alpha = 0.1f)),
                contentAlignment = Alignment.Center
            ) {
                Icon(
                    imageVector = icon,
                    contentDescription = null,
                    tint = MaterialTheme.colorScheme.primary,
                    modifier = Modifier.size(20.dp)
                )
            }
            Spacer(modifier = Modifier.width(14.dp))
            Column(modifier = Modifier.weight(1f)) {
                Text(
                    text = title,
                    style = MaterialTheme.typography.bodyLarge,
                    color = MaterialTheme.colorScheme.onSurface
                )
                Text(
                    text = subtitle,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
        }
    }
}

@Composable
private fun Toggle(title: String, description: String, checked: Boolean, onCheckedChange: (Boolean) -> Unit, onResetDefault: () -> Unit, enabled: Boolean = true) =
    SettingToggleRow(title = title, description = description, checked = checked, onCheckedChange = onCheckedChange, onResetDefault = onResetDefault, enabled = enabled)

@Composable
private fun Chips(title: String, description: String, onResetDefault: () -> Unit, content: @Composable RowScope.() -> Unit) =
    SettingChoiceRow(title = title, description = description, onResetDefault = onResetDefault, content = content)

@Composable
private fun SliderRow(title: String, description: String, valueText: String, onResetDefault: () -> Unit, content: @Composable () -> Unit) =
    SettingSliderRow(title = title, description = description, valueText = valueText, onResetDefault = onResetDefault, slider = content)

/** The VitaGrafix frame-rate patch list used by the per-game 30/60 FPS modes: how many games it covers, and an update. */
@Composable
private fun FrameRatePatchesRow() {
    val context = LocalContext.current
    val uriHandler = LocalUriHandler.current
    val scope = rememberCoroutineScope()
    var count by remember { mutableStateOf<Int?>(null) }
    var downloaded by remember { mutableStateOf(false) }
    var updating by remember { mutableStateOf(false) }
    var failed by remember { mutableStateOf(false) }
    LaunchedEffect(Unit) {
        withContext(Dispatchers.IO) {
            downloaded = GameFrameRate.hasPatchlist(context)
            count = GameFrameRate.patchedTitles(context).size
        }
    }
    val title = stringResource(R.string.settings_frame_rate_patches)
    Surface(
        modifier = Modifier
            .fillMaxWidth()
            .padding(horizontal = SettingsSectionRowPadding)
            .neonCornerAccent(accent = neonAccentColor(title.hashCode().mod(3)), markSize = 9.dp),
        shape = neonShape(18.dp),
        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.3f),
        tonalElevation = 0.dp,
        shadowElevation = 0.dp,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.62f))
    ) {
        Column(
            modifier = Modifier.padding(SettingsCardInnerPadding),
            verticalArrangement = Arrangement.spacedBy(6.dp)
        ) {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                Column(modifier = Modifier.weight(1f)) {
                    Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                        com.sbro.emucorev.ui.common.TitleWithHelp(
                            text = title,
                            helpText = stringResource(R.string.game_frame_rate_help),
                            style = MaterialTheme.typography.bodyLarge,
                            color = MaterialTheme.colorScheme.onSurface,
                            modifier = Modifier.weight(1f)
                        )
                    }
                    Text(
                        text = when {
                            updating -> stringResource(R.string.game_frame_rate_downloading)
                            failed -> stringResource(R.string.settings_frame_rate_patches_failed)
                            !downloaded -> stringResource(R.string.settings_frame_rate_patches_none)
                            else -> stringResource(R.string.settings_frame_rate_patches_count, count ?: 0)
                        },
                        style = MaterialTheme.typography.bodySmall,
                        color = if (failed && !updating) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurfaceVariant
                    )
                }
                if (updating) {
                    CircularProgressIndicator(modifier = Modifier.size(22.dp), strokeWidth = 2.dp)
                } else {
                    Button(shape = neonButtonShape(), onClick = {
                        updating = true
                        failed = false
                        scope.launch {
                            val result = GameFrameRate.downloadPatchlist(context)
                            failed = result.isFailure
                            withContext(Dispatchers.IO) {
                                downloaded = GameFrameRate.hasPatchlist(context)
                                count = GameFrameRate.patchedTitles(context).size
                            }
                            updating = false
                        }
                    }) {
                        Text(stringResource(R.string.settings_frame_rate_patches_update))
                    }
                }
            }
            Text(
                text = stringResource(R.string.settings_frame_rate_patches_credit),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.primary,
                modifier = Modifier
                    .focusText()
                    .clip(neonShape(8.dp))
                    .clickable { val _ = runCatching { uriHandler.openUri(GameFrameRate.PATCHLIST_SOURCE) } }
                    .padding(vertical = 2.dp)
            )
        }
    }
}

@Composable
private fun VibrationTestRow(
    title: String,
    description: String,
    enabled: Boolean,
    onClick: () -> Unit
) {
    Surface(
        modifier = Modifier
            .fillMaxWidth()
            .padding(horizontal = SettingsSectionRowPadding)
            .neonCornerAccent(
                accent = neonAccentColor(title.hashCode().mod(3)),
                markSize = 9.dp
            ),
        shape = neonShape(18.dp),
        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.3f),
        tonalElevation = 0.dp,
        shadowElevation = 0.dp,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.62f))
    ) {
        Row(
            modifier = Modifier.padding(horizontal = SettingsCardInnerPadding, vertical = SettingsCardInnerPadding),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(12.dp)
        ) {
            Column(modifier = Modifier.weight(1f)) {
                TitleWithHelp(
                    text = title,
                    helpText = description,
                    resetTip = false,
                    style = MaterialTheme.typography.bodyLarge,
                    color = MaterialTheme.colorScheme.onSurface
                )
                Text(
                    text = description,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
            Button(
                shape = neonButtonShape(),
                onClick = onClick,
                enabled = enabled
            ) {
                Icon(Icons.Rounded.PlayArrow, contentDescription = null)
                Spacer(modifier = Modifier.width(8.dp))
                Text(stringResource(R.string.settings_test_vibration_button))
            }
        }
    }
}

@Composable
private fun FileManagerSettingRow(onClick: () -> Unit) {
    val aside = remember { HelpAside() }
    Surface(
        modifier = (Modifier
            .fillMaxWidth()
            .helpAside(aside, true)
            .padding(horizontal = SettingsSectionRowPadding)
            .neonCornerAccent(
                accent = neonAccentColor(stringResource(R.string.files_title).hashCode().mod(3)),
                markSize = 9.dp
            )).controllerFocus(shape = neonShape(18.dp)),
        shape = neonShape(18.dp),
        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.3f),
        tonalElevation = 0.dp,
        shadowElevation = 0.dp,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.55f)),
        onClick = onClick
    ) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = SettingsCardInnerPadding, vertical = SettingsCardInnerPadding),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(14.dp)
        ) {
            Box(
                modifier = Modifier
                    .size(38.dp)
                    .clip(neonShape(12.dp))
                    .background(MaterialTheme.colorScheme.primary.copy(alpha = 0.10f)),
                contentAlignment = Alignment.Center
            ) {
                Icon(
                    imageVector = Icons.Rounded.FolderCopy,
                    contentDescription = null,
                    tint = MaterialTheme.colorScheme.primary,
                    modifier = Modifier.size(20.dp)
                )
            }
            Column(modifier = Modifier.weight(1f)) {
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    com.sbro.emucorev.ui.common.TitleWithHelp(
                        text = stringResource(R.string.files_title),
                        helpText = stringResource(R.string.files_help),
                        focusRequester = aside.button,
                        returnFocusRequester = aside.row,
                        style = MaterialTheme.typography.bodyLarge,
                        color = MaterialTheme.colorScheme.onSurface,
                        modifier = Modifier.weight(1f)
                    )
                }
                Text(
                    text = stringResource(R.string.files_desc),
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
        }
    }
}

@Composable
private fun AppLanguageSettingRow(
    selectedLanguage: AppLanguage,
    onClick: () -> Unit
) {
    val aside = remember { HelpAside() }
    Surface(
        modifier = (Modifier
            .fillMaxWidth()
            .helpAside(aside, true)
            .padding(horizontal = SettingsSectionRowPadding)
            .neonCornerAccent(
                accent = neonAccentColor(stringResource(R.string.settings_app_language).hashCode().mod(3)),
                markSize = 9.dp
            )).controllerFocus(shape = neonShape(18.dp)),
        shape = neonShape(18.dp),
        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.3f),
        tonalElevation = 0.dp,
        shadowElevation = 0.dp,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.55f)),
        onClick = onClick
    ) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = SettingsCardInnerPadding, vertical = SettingsCardInnerPadding),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(14.dp)
        ) {
            Box(
                modifier = Modifier
                    .size(38.dp)
                    .clip(neonShape(12.dp))
                    .background(MaterialTheme.colorScheme.primary.copy(alpha = 0.10f)),
                contentAlignment = Alignment.Center
            ) {
                Icon(
                    imageVector = Icons.Rounded.Language,
                    contentDescription = null,
                    tint = MaterialTheme.colorScheme.primary,
                    modifier = Modifier.size(20.dp)
                )
            }
            Column(modifier = Modifier.weight(1f)) {
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    com.sbro.emucorev.ui.common.TitleWithHelp(
                        text = stringResource(R.string.settings_app_language),
                        helpText = stringResource(R.string.settings_help_app_language),
                        focusRequester = aside.button,
                        returnFocusRequester = aside.row,
                        style = MaterialTheme.typography.bodyLarge,
                        color = MaterialTheme.colorScheme.onSurface,
                        modifier = Modifier.weight(1f)
                    )
                }
                Text(
                    text = appLanguageLabel(selectedLanguage),
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
        }
    }
}

@Composable
private fun VitaLanguageSettingRow(
    selectedLanguage: Int,
    onClick: () -> Unit
) {
    val aside = remember { HelpAside() }
    Surface(
        modifier = (Modifier
            .fillMaxWidth()
            .helpAside(aside, true)
            .padding(horizontal = SettingsSectionRowPadding)
            .neonCornerAccent(
                accent = neonAccentColor(stringResource(R.string.settings_system_language).hashCode().mod(3)),
                markSize = 9.dp
            )).controllerFocus(shape = neonShape(18.dp)),
        shape = neonShape(18.dp),
        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.3f),
        tonalElevation = 0.dp,
        shadowElevation = 0.dp,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.55f)),
        onClick = onClick
    ) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = SettingsCardInnerPadding, vertical = SettingsCardInnerPadding),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(14.dp)
        ) {
            Box(
                modifier = Modifier
                    .size(38.dp)
                    .clip(neonShape(12.dp))
                    .background(MaterialTheme.colorScheme.primary.copy(alpha = 0.10f)),
                contentAlignment = Alignment.Center
            ) {
                Icon(
                    imageVector = Icons.Rounded.Language,
                    contentDescription = null,
                    tint = MaterialTheme.colorScheme.primary,
                    modifier = Modifier.size(20.dp)
                )
            }
            Column(modifier = Modifier.weight(1f)) {
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    com.sbro.emucorev.ui.common.TitleWithHelp(
                        text = stringResource(R.string.settings_system_language),
                        helpText = stringResource(R.string.settings_help_system_language),
                        focusRequester = aside.button,
                        returnFocusRequester = aside.row,
                        style = MaterialTheme.typography.bodyLarge,
                        color = MaterialTheme.colorScheme.onSurface,
                        modifier = Modifier.weight(1f)
                    )
                }
                Text(
                    text = vitaLanguageLabel(selectedLanguage),
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
        }
    }
}

@Composable
private fun appLanguageLabel(language: AppLanguage): String = when (language) {
    AppLanguage.SYSTEM -> stringResource(R.string.settings_app_language_system)
    AppLanguage.ENGLISH -> stringResource(R.string.settings_app_language_english)
    AppLanguage.RUSSIAN -> stringResource(R.string.settings_app_language_russian)
    AppLanguage.UKRAINIAN -> stringResource(R.string.settings_app_language_ukrainian)
    AppLanguage.SPANISH -> stringResource(R.string.settings_app_language_spanish)
    AppLanguage.FRENCH -> stringResource(R.string.settings_app_language_french)
    AppLanguage.GERMAN -> stringResource(R.string.settings_app_language_german)
    AppLanguage.PORTUGUESE -> stringResource(R.string.settings_app_language_portuguese)
    AppLanguage.CHINESE -> stringResource(R.string.settings_app_language_chinese_traditional)
    AppLanguage.HINDI -> stringResource(R.string.settings_app_language_hindi)
    AppLanguage.ITALIAN -> stringResource(R.string.settings_app_language_italian)
    AppLanguage.TURKISH -> stringResource(R.string.settings_app_language_turkish)
    AppLanguage.ARABIC -> stringResource(R.string.settings_app_language_arabic)
    AppLanguage.CZECH -> stringResource(R.string.settings_app_language_czech)
    AppLanguage.POLISH -> stringResource(R.string.settings_app_language_polish)
    AppLanguage.JAPANESE -> stringResource(R.string.settings_app_language_japanese)
    AppLanguage.KOREAN -> stringResource(R.string.settings_app_language_korean)
    AppLanguage.INDONESIAN -> stringResource(R.string.settings_app_language_indonesian)
    AppLanguage.PERSIAN -> stringResource(R.string.settings_app_language_persian)
}

@Composable
private fun vitaLanguageLabel(languageValue: Int): String {
    return VitaSystemLanguages.firstOrNull { it.value == languageValue }?.nativeLabel
        ?: stringResource(R.string.settings_vita_language_unknown)
}

@Composable
private fun ButtonChip(
    value: Int,
    label: String,
    uiState: SettingsUiState,
    viewModel: SettingsViewModel
) {
    FilterChip(
        shape = neonChipShape(),
        selected = uiState.coreConfig.sysButton == value,
        onClick = { viewModel.updateCoreSettings { it.copy(sysButton = value) } },
        colors = appFilterChipColors(),
        label = { Text(label) }
    )
}

@Composable
internal fun msaaOptions(): List<Pair<Int, String>> = VitaCoreConfig.MSAA_SAMPLE_OPTIONS.map { samples ->
    samples to if (samples == VitaCoreConfig.MSAA_OFF) stringResource(R.string.native_ui_set_off) else "${samples}×"
}

@Composable
private fun IntChip(
    value: Int,
    label: String,
    current: Int,
    viewModel: SettingsViewModel,
    enabled: Boolean = true,
    transform: (VitaCoreConfig, Int) -> VitaCoreConfig
) {
    FilterChip(
        shape = neonChipShape(),
        selected = current == value,
        enabled = enabled,
        onClick = { viewModel.updateCoreSettings { config -> transform(config, value) } },
        colors = appFilterChipColors(),
        label = { Text(label) }
    )
}

@Composable
private fun TextChip(
    value: String,
    current: String,
    viewModel: SettingsViewModel,
    transform: (VitaCoreConfig, String) -> VitaCoreConfig
) = TextChip(
    value = value,
    label = value,
    current = current,
    viewModel = viewModel,
    transform = transform
)

@Composable
private fun TextChip(
    value: String,
    label: String,
    current: String,
    viewModel: SettingsViewModel,
    enabled: Boolean = true,
    transform: (VitaCoreConfig, String) -> VitaCoreConfig
) {
    FilterChip(
        shape = neonChipShape(),
        selected = current == value,
        onClick = { viewModel.updateCoreSettings { config -> transform(config, value) } },
        enabled = enabled,
        colors = appFilterChipColors(),
        label = { Text(label) }
    )
}

@Composable
private fun appFilterChipColors() = com.sbro.emucorev.ui.common.premiumFilterChipColors()
