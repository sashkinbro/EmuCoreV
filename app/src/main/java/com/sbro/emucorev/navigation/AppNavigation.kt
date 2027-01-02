// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.navigation

import com.sbro.emucorev.ui.library.HomeSwipeArea
import com.sbro.emucorev.data.DrawerItemId
import com.sbro.emucorev.core.LocalTvUiEnvironment
import com.sbro.emucorev.core.MotionKind
import com.sbro.emucorev.core.AppMotion
import androidx.navigation.NavBackStackEntry
import androidx.navigation.NavGraphBuilder
import com.sbro.emucorev.tv.LocalTvFilePicker
import com.sbro.emucorev.tv.TvFilePurpose
import com.sbro.emucorev.tv.TvPage
import com.sbro.emucorev.tv.TvUnderPage
import com.sbro.emucorev.ui.common.safeLaunch
import com.sbro.emucorev.ui.common.showNoDocumentPickerMessage
import android.net.Uri
import android.widget.Toast
import androidx.compose.animation.EnterTransition
import androidx.compose.animation.ExitTransition
import androidx.compose.animation.SizeTransform
import androidx.compose.animation.core.EaseIn
import androidx.compose.animation.core.EaseOut
import androidx.compose.animation.core.tween
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.scaleIn
import androidx.compose.animation.scaleOut
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.Alignment
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.res.stringResource
import androidx.lifecycle.viewmodel.compose.viewModel
import androidx.navigation.NavHostController
import androidx.navigation.compose.NavHost
import androidx.navigation.compose.composable
import androidx.navigation.compose.currentBackStackEntryAsState
import androidx.navigation.compose.rememberNavController
import com.sbro.emucorev.R
import com.sbro.emucorev.core.CoreMaintenanceRepository
import com.sbro.emucorev.core.DocumentPathResolver
import com.sbro.emucorev.core.EmulatorStorage
import com.sbro.emucorev.core.InstallStateBus
import com.sbro.emucorev.core.VitaLaunchBridge
import com.sbro.emucorev.ui.achievements.AchievementsScreen
import com.sbro.emucorev.data.AppPreferences
import com.sbro.emucorev.ui.catalog.CatalogScreen
import com.sbro.emucorev.ui.cheats.CheatManagerScreen
import com.sbro.emucorev.ui.theme.style.LinearProgressIndicator
import com.sbro.emucorev.ui.translations.TranslationManagerScreen
import com.sbro.emucorev.ui.detail.GameDetailScreen
import com.sbro.emucorev.ui.emulation.TouchLayoutEditorScreen
import com.sbro.emucorev.ui.feedback.FeedbackScreen
import com.sbro.emucorev.ui.gamemanager.GameManagerScreen
import com.sbro.emucorev.ui.home.HomeScreen
import com.sbro.emucorev.ui.library.LibraryScreen
import com.sbro.emucorev.ui.onboarding.FirmwareDownloadStatus
import com.sbro.emucorev.ui.onboarding.FirmwareDownloadViewModel
import com.sbro.emucorev.ui.onboarding.OnboardingScreen
import com.sbro.emucorev.ui.settings.FirmwareSetup
import com.sbro.emucorev.ui.settings.LocalFirmwareSetup
import com.sbro.emucorev.ui.playtime.PlayTimeScreen
import com.sbro.emucorev.ui.projects.OurProjectsScreen
import com.sbro.emucorev.ui.profile.MyListsScreen
import com.sbro.emucorev.ui.profile.ProfileScreen
import com.sbro.emucorev.ui.discord.DiscordScreen
import com.sbro.emucorev.ui.common.ProReminderHost
import com.sbro.emucorev.ui.pro.ProWelcomeDialog
import com.sbro.emucorev.ui.saves.SaveDataScreen
import com.sbro.emucorev.ui.savestates.SaveStatesScreen
import com.sbro.emucorev.ui.settings.AppLanguageScreen
import com.sbro.emucorev.ui.files.FileManagerScreen
import com.sbro.emucorev.ui.settings.GpuDriverScreen
import com.sbro.emucorev.ui.settings.SettingsScreen
import com.sbro.emucorev.ui.settings.SettingsTab
import com.sbro.emucorev.ui.settings.SettingsViewModel
import com.sbro.emucorev.ui.settings.VitaLanguageScreen
import com.sbro.emucorev.ui.settings.settingsTabFromRoute
import com.sbro.emucorev.ui.setup.InstallGameChoiceDialog
import com.sbro.emucorev.ui.setup.InstallOperation
import com.sbro.emucorev.ui.setup.InstallStatus
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.filterNotNull
import com.sbro.emucorev.ui.setup.ArchivePackageSelectionDialog
import com.sbro.emucorev.ui.setup.SetupInstallDialog
import com.sbro.emucorev.ui.setup.SetupInstallViewModel
import com.sbro.emucorev.ui.setup.SetupScreen
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

private const val ROUTE_ONBOARDING = "onboarding"
private const val ROUTE_HOME = "home"
private const val ROUTE_SETUP = "setup"
private const val ROUTE_LIBRARY = "library"
private const val ROUTE_CATALOG = "catalog"
private const val ROUTE_MY_LISTS = "my-lists"
private const val ROUTE_DISCORD = "discord"
private const val ROUTE_GAME_MANAGER = "game-manager"
private const val ROUTE_GAME_MANAGER_WITH_TITLE = "game-manager/{titleId}"
private const val ROUTE_TOUCH_LAYOUT_EDITOR_GLOBAL = "touch-layout-editor/global"
private const val ROUTE_TOUCH_LAYOUT_EDITOR_GAME = "touch-layout-editor/game/{titleId}"
private const val ROUTE_PLAY_TIME = "play-time"
private const val ROUTE_PLAY_TIME_WITH_TITLE = "play-time/{titleId}"
private const val ROUTE_ACHIEVEMENTS = "achievements"
private const val ROUTE_ACHIEVEMENTS_WITH_TITLE = "achievements/{titleId}"
private const val ROUTE_SAVE_MANAGER = "save-manager"
private const val ROUTE_SAVE_MANAGER_WITH_TITLE = "save-manager/{titleId}"
private const val ROUTE_SAVE_STATES = "save-states"
private const val ROUTE_SAVE_STATES_WITH_TITLE = "save-states/{titleId}"
private const val ROUTE_TRANSLATIONS = "translations"
private const val ROUTE_TRANSLATIONS_WITH_TITLE = "translations/{titleId}"
private const val ROUTE_CHEAT_MANAGER = "cheat-manager"
private const val ROUTE_SETTINGS = "settings"
private const val ROUTE_PROFILE = "profile"
private const val ROUTE_FEEDBACK = "feedback"
private const val ROUTE_PROJECTS = "projects"
private const val ROUTE_HUB = "hub?tab={tab}&storeTab={storeTab}"
private const val ROUTE_STORE_ITEM = "store-item"
private const val ROUTE_STORE_INSTALLED = "store-installed"
private const val ROUTE_SETTINGS_WITH_TAB = "settings/{tab}"
private const val ROUTE_APP_LANGUAGE = "app-language"
private const val ROUTE_VITA_LANGUAGE = "vita-language"
private const val ROUTE_GPU_DRIVER = "gpu-driver"
private const val ROUTE_FILE_MANAGER = "file-manager"
private const val ROUTE_GPU_DRIVER_WITH_TITLE = "gpu-driver/{titleId}"
private const val ROUTE_DETAIL_PREFIX = "detail"
private const val ROUTE_CATALOG_DETAIL_PREFIX = "catalog-detail"

private fun settingsRoute(tab: SettingsTab = SettingsTab.General): String = "$ROUTE_SETTINGS/${tab.name.lowercase()}"
private fun saveManagerRoute(titleId: String? = null): String =
    titleId?.takeIf(String::isNotBlank)?.let { "$ROUTE_SAVE_MANAGER/$it" } ?: ROUTE_SAVE_MANAGER

private fun translationsRoute(titleId: String) = "$ROUTE_TRANSLATIONS/$titleId"
private fun saveStatesRoute(titleId: String? = null): String =
    titleId?.takeIf(String::isNotBlank)?.let { "$ROUTE_SAVE_STATES/$it" } ?: ROUTE_SAVE_STATES
private fun gameManagerRoute(titleId: String? = null): String =
    titleId?.takeIf(String::isNotBlank)?.let { "$ROUTE_GAME_MANAGER/$it" } ?: ROUTE_GAME_MANAGER
private fun touchLayoutEditorGameRoute(titleId: String?): String =
    titleId?.takeIf(String::isNotBlank)?.let { "touch-layout-editor/game/${Uri.encode(it)}" }
        ?: ROUTE_TOUCH_LAYOUT_EDITOR_GLOBAL
private fun playTimeRoute(titleId: String? = null): String =
    titleId?.takeIf(String::isNotBlank)?.let { "$ROUTE_PLAY_TIME/$it" } ?: ROUTE_PLAY_TIME
private fun achievementsRoute(titleId: String? = null): String =
    titleId?.takeIf(String::isNotBlank)?.let { "$ROUTE_ACHIEVEMENTS/${Uri.encode(it)}" } ?: ROUTE_ACHIEVEMENTS
private fun gpuDriverRoute(titleId: String? = null): String =
    titleId?.takeIf(String::isNotBlank)?.let { "$ROUTE_GPU_DRIVER/${Uri.encode(it)}" } ?: ROUTE_GPU_DRIVER

@Composable
fun AppNavigation(navController: NavHostController = rememberNavController()) {
    val launchScope = rememberCoroutineScope()
    val preparingLaunch by VitaLaunchBridge.isPreparingLaunch.collectAsState()
    val context = LocalContext.current
    val preferences = remember(context) { AppPreferences(context) }
    val installViewModel: SetupInstallViewModel = viewModel()
    val firmwareDownloads: FirmwareDownloadViewModel = viewModel()
    val settingsViewModel: SettingsViewModel = viewModel()
    val installUiState by installViewModel.uiState.collectAsState()
    val archivePackageSelection by installViewModel.archivePackageSelection.collectAsState()
    val currentBackStackEntry by navController.currentBackStackEntryAsState()
    val currentRoute = currentBackStackEntry?.destination?.route
    var firmwareInstalled by remember(context) { mutableStateOf(EmulatorStorage.hasInstalledFirmware(context)) }
    var firmwareUpdateInstalled by remember(context) { mutableStateOf(EmulatorStorage.hasInstalledFirmwareUpdate(context)) }
    val startDestination = if (preferences.onboardingCompleted) ROUTE_LIBRARY else ROUTE_ONBOARDING
    stringResource(R.string.core_install_firmware_failed)
    val unsupportedFirmware = stringResource(R.string.core_install_firmware_unsupported)
    stringResource(R.string.core_install_content_failed)
    stringResource(R.string.core_install_pkg_failed)
    val unsupportedPkg = stringResource(R.string.core_install_pkg_unsupported)
    val gameLaunchFailed = stringResource(R.string.game_launch_failed)
    val storageUnavailableMessage = stringResource(R.string.storage_unavailable_message)
    val launchRequiresFirmwareMessage = stringResource(R.string.game_launch_requires_firmware)
    val launchRequiresFirmwareUpdateMessage = stringResource(R.string.game_launch_requires_firmware_update)
    var pendingPkgZrif by rememberSaveable { mutableStateOf("") }
    var pendingDlcZrif by rememberSaveable { mutableStateOf("") }
    var pendingDlcTitleId by rememberSaveable { mutableStateOf("") }
    var pendingContentRepair by rememberSaveable { mutableStateOf(false) }
    var installChoiceZrif by rememberSaveable { mutableStateOf("") }
    var showInstallChoiceDialog by rememberSaveable { mutableStateOf(false) }
    var showWelcomeDialog by rememberSaveable {
        mutableStateOf(preferences.onboardingCompleted && !preferences.welcomeDialogShown)
    }
    val coreMaintenanceReady = remember(context) { CompletableDeferred<Boolean>() }

    LaunchedEffect(preferences.onboardingCompleted) {
        try {
            val reset = withContext(Dispatchers.IO) {
                CoreMaintenanceRepository(context).ensureCoreUpdated()
            }
            if (reset) {
                settingsViewModel.refreshCoreSettings()
            }
            coreMaintenanceReady.complete(true)
        } catch (cancelled: CancellationException) {
            throw cancelled
        } catch (error: Exception) {
            android.util.Log.e("CoreMaintenance", "Automatic core reset failed", error)
            Toast.makeText(context, R.string.settings_clear_cache_failed, Toast.LENGTH_LONG).show()
            coreMaintenanceReady.complete(false)
        }
    }

    // A finished download is installed as soon as the installer is free, whichever screen is open.
    LaunchedEffect(firmwareDownloads, installViewModel) {
        combine(firmwareDownloads.state, installViewModel.uiState) { download, install ->
            download.resultFileUri?.takeIf { install.status != InstallStatus.Running }
        }.distinctUntilChanged().filterNotNull().collect { downloaded ->
            installViewModel.installFirmware(downloaded)
            firmwareDownloads.consumeResult()
        }
    }
    val firmwareWork by remember(firmwareDownloads, installViewModel) {
        combine(firmwareDownloads.state, installViewModel.uiState) { download, install ->
            download.status == FirmwareDownloadStatus.Running ||
                install.status == InstallStatus.Running && install.operation == InstallOperation.Firmware
        }.distinctUntilChanged()
    }.collectAsState(initial = false)
    if (firmwareWork) {
        // With the screen off the system may cut the network of the app in the middle of the download.
        val view = LocalView.current
        DisposableEffect(view) {
            view.keepScreenOn = true
            onDispose { view.keepScreenOn = false }
        }
    }

    val firmwarePicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        uri ?: return@rememberLauncherForActivityResult
        val fileName = DocumentPathResolver.getDisplayName(context, uri.toString())
        val extension = fileName.substringAfterLast('.', "").lowercase()
        if (extension != "pup") {
            Toast.makeText(context, unsupportedFirmware, Toast.LENGTH_SHORT).show()
        } else {
            installViewModel.installFirmware(uri.toString())
        }
    }

    val contentPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        val repairArchive = pendingContentRepair
        pendingContentRepair = false
        uri ?: return@rememberLauncherForActivityResult
        installViewModel.installContent(uri.toString(), repairArchive = repairArchive)
    }

    val licensePicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        uri ?: return@rememberLauncherForActivityResult
        installViewModel.installLicense(uri.toString())
    }

    val pkgPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        uri ?: return@rememberLauncherForActivityResult
        val fileName = DocumentPathResolver.getDisplayName(context, uri.toString())
        val extension = fileName.substringAfterLast('.', "").lowercase()
        val zrif = pendingPkgZrif.trim()
        pendingPkgZrif = ""
        if (extension != "pkg") {
            Toast.makeText(context, unsupportedPkg, Toast.LENGTH_SHORT).show()
        } else {
            installViewModel.installPkg(uri.toString(), zrif)
        }
    }

    val dlcPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        val zrif = pendingDlcZrif
        val expectedTitleId = pendingDlcTitleId
        pendingDlcZrif = ""
        pendingDlcTitleId = ""
        uri ?: return@rememberLauncherForActivityResult
        val fileName = DocumentPathResolver.getDisplayName(context, uri.toString())
        val extension = fileName.substringAfterLast('.', "").lowercase()
        if (extension != "pkg") {
            Toast.makeText(context, unsupportedPkg, Toast.LENGTH_SHORT).show()
        } else {
            installViewModel.installDlc(
                uri.toString(),
                zrif,
                expectedTitleId.takeIf { it.isNotBlank() }
            )
        }
    }

    // The TV file browser shows the files that will do for what is being installed.
    val tvFiles = LocalTvFilePicker.current
    val openFirmwareInstall = {
        tvFiles?.expect(TvFilePurpose.FIRMWARE, "pup")
        firmwarePicker.safeLaunch(arrayOf("*/*")) { context.showNoDocumentPickerMessage() }
    }
    val archiveMimeTypes = arrayOf(
        "application/zip",
        "application/x-7z-compressed",
        "application/x-rar-compressed",
        "application/vnd.rar",
        "application/octet-stream",
        "*/*"
    )
    val openContentInstall = {
        pendingContentRepair = false
        tvFiles?.expect(TvFilePurpose.GAMES, "vpk", "zip", "7z", "rar")
        contentPicker.safeLaunch(archiveMimeTypes) { context.showNoDocumentPickerMessage() }
    }
    val openRepairContentInstall = {
        pendingContentRepair = true
        tvFiles?.expect(TvFilePurpose.GAMES, "vpk", "zip", "7z", "rar")
        contentPicker.safeLaunch(archiveMimeTypes) { context.showNoDocumentPickerMessage() }
    }
    val openLicenseInstall = {
        tvFiles?.expect(TvFilePurpose.GAMES, "rif", "bin")
        licensePicker.safeLaunch(arrayOf("*/*")) { context.showNoDocumentPickerMessage() }
    }
    val openPkgInstall: (String) -> Unit = { zrif ->
        pendingPkgZrif = zrif
        tvFiles?.expect(TvFilePurpose.GAMES, "pkg")
        pkgPicker.safeLaunch(arrayOf("*/*")) { context.showNoDocumentPickerMessage() }
    }
    val openDlcInstall: (String, String?) -> Unit = { zrif, titleId ->
        pendingDlcZrif = zrif
        pendingDlcTitleId = titleId.orEmpty()
        tvFiles?.expect(TvFilePurpose.GAMES, "pkg")
        dlcPicker.safeLaunch(arrayOf("*/*")) { context.showNoDocumentPickerMessage() }
    }
    val openInstallChoiceDialog = {
        showInstallChoiceDialog = true
    }

    LaunchedEffect(context) {
        InstallStateBus.events.collect {
            firmwareInstalled = EmulatorStorage.hasInstalledFirmware(context)
            firmwareUpdateInstalled = EmulatorStorage.hasInstalledFirmwareUpdate(context)
        }
    }


    val openFirmwareSettings = {
        navController.navigate(settingsRoute(SettingsTab.System)) { launchSingleTop = true }
    }
    val launchInstalledGame: (String) -> Unit = { titleId ->
        launchScope.launch {
            // Cache/config migration must finish before the core can read or recreate them.
            if (!coreMaintenanceReady.await()) return@launch
            when (VitaLaunchBridge.launchInstalledTitle(context, titleId)) {
                VitaLaunchBridge.LaunchResult.Success, VitaLaunchBridge.LaunchResult.Busy -> Unit
                VitaLaunchBridge.LaunchResult.MissingFirmware -> {
                    Toast.makeText(context, launchRequiresFirmwareMessage, Toast.LENGTH_LONG).show()
                    openFirmwareSettings()
                }
                VitaLaunchBridge.LaunchResult.MissingFirmwareUpdate -> {
                    Toast.makeText(context, launchRequiresFirmwareUpdateMessage, Toast.LENGTH_LONG).show()
                    openFirmwareSettings()
                }
                VitaLaunchBridge.LaunchResult.StorageUnavailable -> Toast.makeText(context, storageUnavailableMessage, Toast.LENGTH_LONG).show()
                VitaLaunchBridge.LaunchResult.Failure -> Toast.makeText(context, gameLaunchFailed, Toast.LENGTH_SHORT).show()
            }
        }
    }
    val navigateGameManager: (String?) -> Unit = { titleId ->
        navController.navigate(gameManagerRoute(titleId)) { launchSingleTop = true }
    }
    val navigatePlayTime: (String?) -> Unit = { titleId ->
        navController.navigate(playTimeRoute(titleId)) { launchSingleTop = true }
    }
    val navigateAchievements: (String?) -> Unit = { titleId ->
        navController.navigate(achievementsRoute(titleId)) { launchSingleTop = true }
    }
    val navigateAchievementsRoot = { navigateAchievements(null) }
    val navigateProfile = {
        navController.navigate(ROUTE_PROFILE) { launchSingleTop = true }
    }
    val navigateMyLists = {
        navController.navigate(ROUTE_MY_LISTS) { launchSingleTop = true }
    }
    val navigateDiscord = {
        navController.navigate(ROUTE_DISCORD) { launchSingleTop = true }
    }
    val navigateFeedback = {
        navController.navigate(ROUTE_FEEDBACK) { launchSingleTop = true }
    }

    val navigateProjects = {
        navController.navigate(ROUTE_PROJECTS) { launchSingleTop = true }
    }

    val navigateHub = {
        navController.navigate("hub") { launchSingleTop = true }
    }
    // The PS Vita mode is remembered like the library's own button does: the app then starts in it until it is left.
    val vitaModeRequiresFirmware = stringResource(R.string.vita_mode_requires_firmware)
    val openVitaMode = {
        if (com.sbro.emucorev.core.vita.NativeLibraryMode.available(context)) {
            com.sbro.emucorev.core.vita.NativeLibraryMode.setSelected(context, true)
            context.startActivity(com.sbro.emucorev.core.vita.NativeLibraryMode.intent(context))
        } else {
            Toast.makeText(context, vitaModeRequiresFirmware, Toast.LENGTH_LONG).show()
            openFirmwareSettings()
        }
    }
    val openStore: (String?) -> Unit = { tab ->
        val target = if (tab.isNullOrBlank()) "hub?tab=store" else "hub?tab=store&storeTab=${Uri.encode(tab)}"
        navController.navigate(target) { launchSingleTop = true }
    }

    // The setup survives the reset, so the library is the right place to land.
    val resetAllSettings: () -> Unit = {
        settingsViewModel.resetAllSettings {
            navController.navigate(ROUTE_LIBRARY) {
                launchSingleTop = true
                popUpTo(navController.graph.id) { inclusive = true }
            }
        }
    }

    CompositionLocalProvider(
        LocalOpenProjects provides navigateProjects,
        LocalResetAllSettings provides resetAllSettings,
        LocalOpenHub provides navigateHub,
        LocalOpenTranslations provides { navController.navigate(ROUTE_TRANSLATIONS) { launchSingleTop = true } },
        LocalFirmwareSetup provides FirmwareSetup(
            baseInstalled = firmwareInstalled,
            fontsInstalled = firmwareUpdateInstalled,
            downloads = firmwareDownloads,
            onChooseFile = openFirmwareInstall
        ),
        LocalOpenVitaMode provides openVitaMode.takeIf { com.sbro.emucorev.BuildConfig.NATIVE_SHELL },
        com.sbro.emucorev.ui.store.LocalOpenStore provides openStore
    ) {
    Box(
        modifier = Modifier
            .fillMaxSize()
            .background(MaterialTheme.colorScheme.background)
    ) {
        NavHost(
            navController = navController,
            startDestination = startDestination,
            modifier = Modifier
                .fillMaxSize()
                .background(MaterialTheme.colorScheme.background),
            enterTransition = { appScreenEnterTransition() },
            exitTransition = { appScreenExitTransition() },
            popEnterTransition = { appScreenPopEnterTransition() },
            popExitTransition = { appScreenPopExitTransition() },
            sizeTransform = { SizeTransform(clip = false) }
        ) {
            page(ROUTE_TOUCH_LAYOUT_EDITOR_GLOBAL) {
                TouchLayoutEditorScreen(onBackClick = { navController.popBackStack() })
            }
            page(ROUTE_TOUCH_LAYOUT_EDITOR_GAME) { entry ->
                TouchLayoutEditorScreen(
                    titleId = entry.arguments?.getString("titleId"),
                    onBackClick = { navController.popBackStack() }
                )
            }
            composable(
                ROUTE_ONBOARDING
            ) {
                OnboardingScreen(
                    firmwareInstalled = firmwareInstalled,
                    firmwareUpdateInstalled = firmwareUpdateInstalled,
                    onInstallFirmware = openFirmwareInstall,
                    onInstallFirmwareUpdate = openFirmwareInstall,
                    firmwareDownloadViewModel = firmwareDownloads,
                    onComplete = {
                        showWelcomeDialog = !preferences.welcomeDialogShown
                        navController.navigate(ROUTE_LIBRARY) {
                            popUpTo(ROUTE_ONBOARDING) { inclusive = true }
                            launchSingleTop = true
                        }
                    }
                )
            }
            composable(
                ROUTE_HOME
            ) {
                AdaptiveShell(
                    selected = PrimaryDestination.Home,
                    onNavigateSetup = {
                        navController.navigate(ROUTE_SETUP) { launchSingleTop = true }
                    },
                    onNavigateLibrary = {
                        navController.navigate(ROUTE_LIBRARY) { launchSingleTop = true }
                    },
                    onNavigateGameManager = { navigateGameManager(null) },
                    onNavigatePlayTime = { navigatePlayTime(null) },
                    onNavigateAchievements = navigateAchievementsRoot,
                    onNavigateSaveStates = { navController.navigate(saveStatesRoute()) { launchSingleTop = true } },
                    onNavigateSaveData = {
                        navController.navigate(saveManagerRoute()) { launchSingleTop = true }
                    },
                    onNavigateSearch = {
                        navController.navigate(ROUTE_CATALOG) { launchSingleTop = true }
                    },
                    onNavigateSettings = {
                        navController.navigate(settingsRoute()) { launchSingleTop = true }
                    },
                    onNavigateProfile = navigateProfile,
                    onNavigateDiscord = navigateDiscord,

                    onNavigateCheatManager = { navController.navigate(ROUTE_CHEAT_MANAGER) { launchSingleTop = true } },
                    onNavigateFeedback = navigateFeedback,
                    onInstallFirmware = null,
                    onInstallContent = openInstallChoiceDialog
                ) { openDrawer ->
                    HomeScreen(
                        onOpenSetup = {
                            navController.navigate(ROUTE_SETUP) { launchSingleTop = true }
                        },
                        onOpenLibrary = {
                            navController.navigate(ROUTE_LIBRARY) { launchSingleTop = true }
                        },
                        onOpenCatalog = {
                            navController.navigate(ROUTE_CATALOG) { launchSingleTop = true }
                        },
                        onLaunchGame = launchInstalledGame,
                        onOpenGameManager = { titleId -> navigateGameManager(titleId) },
                        onOpenPlayTime = { titleId -> navigatePlayTime(titleId) },
                        onMenuClick = openDrawer
                    )
                }
            }
            composable(
                ROUTE_SETUP
            ) {
                val navigateHome = {
                    navController.navigate(ROUTE_LIBRARY) {
                        launchSingleTop = true
                        popUpTo(ROUTE_LIBRARY) { inclusive = false }
                    }
                }
                AdaptiveShell(
                    selected = PrimaryDestination.Setup,
                    onNavigateSetup = { },
                    onNavigateLibrary = {
                        navController.navigate(ROUTE_LIBRARY) { launchSingleTop = true }
                    },
                    onNavigateGameManager = { navigateGameManager(null) },
                    onNavigatePlayTime = { navigatePlayTime(null) },
                    onNavigateAchievements = navigateAchievementsRoot,
                    onNavigateSaveStates = { navController.navigate(saveStatesRoute()) { launchSingleTop = true } },
                    onNavigateSaveData = {
                        navController.navigate(saveManagerRoute()) { launchSingleTop = true }
                    },
                    onNavigateSearch = {
                        navController.navigate(ROUTE_CATALOG) { launchSingleTop = true }
                    },
                    onNavigateSettings = {
                        navController.navigate(settingsRoute()) { launchSingleTop = true }
                    },
                    onNavigateProfile = navigateProfile,
                    onNavigateDiscord = navigateDiscord,

                    onNavigateCheatManager = { navController.navigate(ROUTE_CHEAT_MANAGER) { launchSingleTop = true } },
                    onNavigateFeedback = navigateFeedback,
                    onBackClick = navigateHome,
                    onInstallFirmware = null,
                    onInstallContent = openInstallChoiceDialog
                ) {
                    SetupScreen(
                        vitaRootPath = EmulatorStorage.vitaRoot(context).absolutePath,
                        onBackClick = navigateHome,
                        onInstallContent = openContentInstall,
                        onRepairContent = openRepairContentInstall,
                        onInstallLicense = openLicenseInstall,
                        onInstallPkg = openPkgInstall
                    )
                }
            }
            composable(
                ROUTE_LIBRARY
            ) {
                val libraryUiPreferences = remember(context) {
                    context.getSharedPreferences("emucorev_library_ui", android.content.Context.MODE_PRIVATE)
                }
                var shelfMode by remember(libraryUiPreferences) {
                    mutableStateOf(libraryUiPreferences.getBoolean("shelf_mode", false))
                }
                androidx.compose.runtime.DisposableEffect(libraryUiPreferences) {
                    val listener = android.content.SharedPreferences.OnSharedPreferenceChangeListener { prefs, key ->
                        if (key == "shelf_mode") shelfMode = prefs.getBoolean(key, false)
                    }
                    libraryUiPreferences.registerOnSharedPreferenceChangeListener(listener)
                    onDispose { libraryUiPreferences.unregisterOnSharedPreferenceChangeListener(listener) }
                }
                // Without games the library only says so, and needs its side menu for that.
                var libraryEmpty by remember { mutableStateOf(false) }
                val shelfShown = shelfMode && !libraryEmpty && !com.sbro.emucorev.core.vita.NativeLibraryMode.available(context)
                AdaptiveShell(
                    selected = PrimaryDestination.Library,
                    immersiveContent = shelfShown,
                    onNavigateSetup = {
                        navController.navigate(ROUTE_SETUP) { launchSingleTop = true }
                    },
                    onNavigateLibrary = { },
                    onNavigateGameManager = { navigateGameManager(null) },
                    onNavigatePlayTime = { navigatePlayTime(null) },
                    onNavigateAchievements = navigateAchievementsRoot,
                    onNavigateSaveStates = { navController.navigate(saveStatesRoute()) { launchSingleTop = true } },
                    onNavigateSaveData = {
                        navController.navigate(saveManagerRoute()) { launchSingleTop = true }
                    },
                    onNavigateSearch = {
                        navController.navigate(ROUTE_CATALOG) { launchSingleTop = true }
                    },
                    onNavigateSettings = {
                        navController.navigate(settingsRoute()) { launchSingleTop = true }
                    },
                    onNavigateProfile = navigateProfile,
                    onNavigateDiscord = navigateDiscord,

                    onNavigateCheatManager = { navController.navigate(ROUTE_CHEAT_MANAGER) { launchSingleTop = true } },
                    onNavigateFeedback = navigateFeedback,
                    onInstallFirmware = null,
                    onInstallContent = openInstallChoiceDialog
                ) { openDrawer ->
                    val swipes by remember(preferences) { preferences.homeSwipesFlow }.collectAsState(initial = preferences.homeSwipes)
                    val tv = LocalTvUiEnvironment.current.enabled
                    val openVitaMode = LocalOpenVitaMode.current
                    val swiped = { target: DrawerItemId? ->
                        when (target) {
                            DrawerItemId.APP_SETTINGS -> ({ navController.navigate(settingsRoute()) { launchSingleTop = true } })
                            DrawerItemId.VITA_MODE -> openVitaMode
                            DrawerItemId.GAME_MANAGER -> ({ navigateGameManager(null) })
                            DrawerItemId.ACHIEVEMENTS -> navigateAchievementsRoot
                            DrawerItemId.CATALOG_SEARCH -> ({ navController.navigate(ROUTE_CATALOG) { launchSingleTop = true } })
                            DrawerItemId.SAVE_STATES -> ({ navController.navigate(saveStatesRoute()) { launchSingleTop = true } })
                            DrawerItemId.PLAY_TIME -> ({ navigatePlayTime(null) })
                            DrawerItemId.PROFILE -> navigateProfile
                            else -> null
                        }.takeIf { swipes.on && !shelfShown && !tv }
                    }
                    HomeSwipeArea(onLeft = swiped(swipes.left), onRight = swiped(swipes.right), drawer = openDrawer != null) {
                        LibraryScreen(
                            onOpenTranslations = { titleId -> navController.navigate(translationsRoute(titleId)) { launchSingleTop = true } },
                            shelfMode = shelfShown,
                            onLibraryEmpty = { libraryEmpty = it },
                            onShelfModeChanged = {
                                shelfMode = it
                                libraryUiPreferences.edit().putBoolean("shelf_mode", it).commit()
                                if (it && com.sbro.emucorev.core.vita.NativeLibraryMode.available(context)) {
                                    context.startActivity(com.sbro.emucorev.core.vita.NativeLibraryMode.intent(context))
                                }
                            },
                            onLaunchGame = launchInstalledGame,
                            onOpenSaveManager = { titleId ->
                                navController.navigate(saveManagerRoute(titleId)) { launchSingleTop = true }
                            },
                            onOpenSaveStates = { titleId ->
                                navController.navigate(saveStatesRoute(titleId)) { launchSingleTop = true }
                            },
                            onOpenGameManager = { titleId -> navigateGameManager(titleId) },
                            onOpenPlayTime = { titleId -> navigatePlayTime(titleId) },
                            onOpenAchievements = { titleId -> navigateAchievements(titleId) },
                            onOpenProSettings = {
                                navController.navigate(settingsRoute(SettingsTab.Pro)) { launchSingleTop = true }
                            },
                            onMenuClick = openDrawer,
                            onInstallGame = openInstallChoiceDialog
                        )
                    }
                }
            }
            composable(
                ROUTE_CATALOG
            ) {
                val navigateHome = {
                    navController.navigate(ROUTE_LIBRARY) {
                        launchSingleTop = true
                        popUpTo(ROUTE_LIBRARY) { inclusive = false }
                    }
                }
                AdaptiveShell(
                    selected = PrimaryDestination.Search,
                    onNavigateSetup = {
                        navController.navigate(ROUTE_SETUP) { launchSingleTop = true }
                    },
                    onNavigateLibrary = {
                        navController.navigate(ROUTE_LIBRARY) { launchSingleTop = true }
                    },
                    onNavigateGameManager = { navigateGameManager(null) },
                    onNavigatePlayTime = { navigatePlayTime(null) },
                    onNavigateAchievements = navigateAchievementsRoot,
                    onNavigateSaveStates = { navController.navigate(saveStatesRoute()) { launchSingleTop = true } },
                    onNavigateSaveData = {
                        navController.navigate(saveManagerRoute()) { launchSingleTop = true }
                    },
                    onNavigateSearch = { },
                    onNavigateSettings = {
                        navController.navigate(settingsRoute()) { launchSingleTop = true }
                    },
                    onNavigateProfile = navigateProfile,
                    onNavigateDiscord = navigateDiscord,

                    onNavigateCheatManager = { navController.navigate(ROUTE_CHEAT_MANAGER) { launchSingleTop = true } },
                    onNavigateFeedback = navigateFeedback,
                    onBackClick = navigateHome,
                    onInstallFirmware = null,
                    onInstallContent = openInstallChoiceDialog
                ) {
                    CatalogScreen(
                        onGameClick = { igdbId -> navController.navigate("$ROUTE_CATALOG_DETAIL_PREFIX/$igdbId") },
                        onBackClick = navigateHome
                    )
                }
            }
            composable(ROUTE_SETTINGS) {
                val navigateHome = {
                    navController.navigate(ROUTE_LIBRARY) {
                        launchSingleTop = true
                        popUpTo(ROUTE_LIBRARY) { inclusive = false }
                    }
                }
                AdaptiveShell(
                    selected = PrimaryDestination.Settings,
                    onNavigateSetup = {
                        navController.navigate(ROUTE_SETUP) { launchSingleTop = true }
                    },
                    onNavigateLibrary = {
                        navController.navigate(ROUTE_LIBRARY) { launchSingleTop = true }
                    },
                    onNavigateGameManager = { navigateGameManager(null) },
                    onNavigatePlayTime = { navigatePlayTime(null) },
                    onNavigateAchievements = navigateAchievementsRoot,
                    onNavigateSaveStates = { navController.navigate(saveStatesRoute()) { launchSingleTop = true } },
                    onNavigateSaveData = {
                        navController.navigate(saveManagerRoute()) { launchSingleTop = true }
                    },
                    onNavigateSearch = {
                        navController.navigate(ROUTE_CATALOG) { launchSingleTop = true }
                    },
                    onNavigateSettings = { },
                    onNavigateProfile = navigateProfile,
                    onNavigateDiscord = navigateDiscord,

                    onNavigateCheatManager = { navController.navigate(ROUTE_CHEAT_MANAGER) { launchSingleTop = true } },
                    onNavigateFeedback = navigateFeedback,
                    onBackClick = navigateHome,
                    onInstallFirmware = null,
                    onInstallContent = openInstallChoiceDialog
                ) {
                    SettingsScreen(
                        initialTab = SettingsTab.General,
                        onBackClick = navigateHome,
                        onOpenLanguageSettings = {
                            navController.navigate(ROUTE_APP_LANGUAGE) { launchSingleTop = true }
                        },
                        onOpenVitaLanguageSettings = {
                            navController.navigate(ROUTE_VITA_LANGUAGE) { launchSingleTop = true }
                        },
                    onOpenFileManager = {
                        navController.navigate(ROUTE_FILE_MANAGER) { launchSingleTop = true }
                    },
                    onOpenGpuDriverSettings = {
                        navController.navigate(ROUTE_GPU_DRIVER) { launchSingleTop = true }
                    },
                    onOpenDiscord = navigateDiscord,
                    onOpenTouchLayoutEditor = {
                        navController.navigate(ROUTE_TOUCH_LAYOUT_EDITOR_GLOBAL) { launchSingleTop = true }
                    },
                        viewModel = settingsViewModel
                    )
                }
            }
            composable(ROUTE_SETTINGS_WITH_TAB) { entry ->
                val navigateHome = {
                    navController.navigate(ROUTE_LIBRARY) {
                        launchSingleTop = true
                        popUpTo(ROUTE_LIBRARY) { inclusive = false }
                    }
                }
                AdaptiveShell(
                    selected = PrimaryDestination.Settings,
                    onNavigateSetup = {
                        navController.navigate(ROUTE_SETUP) { launchSingleTop = true }
                    },
                    onNavigateLibrary = {
                        navController.navigate(ROUTE_LIBRARY) { launchSingleTop = true }
                    },
                    onNavigateGameManager = { navigateGameManager(null) },
                    onNavigatePlayTime = { navigatePlayTime(null) },
                    onNavigateAchievements = navigateAchievementsRoot,
                    onNavigateSaveStates = { navController.navigate(saveStatesRoute()) { launchSingleTop = true } },
                    onNavigateSaveData = {
                        navController.navigate(saveManagerRoute()) { launchSingleTop = true }
                    },
                    onNavigateSearch = {
                        navController.navigate(ROUTE_CATALOG) { launchSingleTop = true }
                    },
                    onNavigateSettings = { },
                    onNavigateProfile = navigateProfile,
                    onNavigateDiscord = navigateDiscord,

                    onNavigateCheatManager = { navController.navigate(ROUTE_CHEAT_MANAGER) { launchSingleTop = true } },
                    onNavigateFeedback = navigateFeedback,
                    onBackClick = navigateHome,
                    onInstallFirmware = null,
                    onInstallContent = openInstallChoiceDialog
                ) {
                    SettingsScreen(
                        initialTab = settingsTabFromRoute(entry.arguments?.getString("tab")),
                        onBackClick = navigateHome,
                        onOpenLanguageSettings = {
                            navController.navigate(ROUTE_APP_LANGUAGE) { launchSingleTop = true }
                        },
                        onOpenVitaLanguageSettings = {
                            navController.navigate(ROUTE_VITA_LANGUAGE) { launchSingleTop = true }
                        },
                    onOpenFileManager = {
                        navController.navigate(ROUTE_FILE_MANAGER) { launchSingleTop = true }
                    },
                    onOpenGpuDriverSettings = {
                        navController.navigate(ROUTE_GPU_DRIVER) { launchSingleTop = true }
                    },
                    onOpenDiscord = navigateDiscord,
                    onOpenTouchLayoutEditor = {
                        navController.navigate(ROUTE_TOUCH_LAYOUT_EDITOR_GLOBAL) { launchSingleTop = true }
                    },
                        viewModel = settingsViewModel
                    )
                }
            }
            page(ROUTE_APP_LANGUAGE) {
                AppLanguageScreen(
                    onBackClick = { navController.popBackStack() },
                    viewModel = settingsViewModel
                )
            }
            page(ROUTE_VITA_LANGUAGE) {
                VitaLanguageScreen(
                    onBackClick = { navController.popBackStack() },
                    viewModel = settingsViewModel
                )
            }
            page(ROUTE_FILE_MANAGER) {
                FileManagerScreen(onBackClick = { navController.popBackStack() })
            }
            page(ROUTE_GPU_DRIVER) {
                GpuDriverScreen(
                    onBackClick = { navController.popBackStack() },
                    viewModel = settingsViewModel
                )
            }
            page(ROUTE_GPU_DRIVER_WITH_TITLE) { entry ->
                GpuDriverScreen(
                    onBackClick = { navController.popBackStack() },
                    targetTitleId = entry.arguments?.getString("titleId"),
                    viewModel = settingsViewModel
                )
            }
            composable(ROUTE_CHEAT_MANAGER) {
                val navigateHome = {
                    navController.navigate(ROUTE_LIBRARY) {
                        launchSingleTop = true
                        popUpTo(ROUTE_LIBRARY) { inclusive = false }
                    }
                }
                AdaptiveShell(
                    selected = PrimaryDestination.CheatManager,
                    onNavigateSetup = {
                        navController.navigate(ROUTE_SETUP) { launchSingleTop = true }
                    },
                    onNavigateLibrary = {
                        navController.navigate(ROUTE_LIBRARY) { launchSingleTop = true }
                    },
                    onNavigateGameManager = { navigateGameManager(null) },
                    onNavigatePlayTime = { navigatePlayTime(null) },
                    onNavigateAchievements = navigateAchievementsRoot,
                    onNavigateSaveStates = { navController.navigate(saveStatesRoute()) { launchSingleTop = true } },
                    onNavigateSaveData = {
                        navController.navigate(saveManagerRoute()) { launchSingleTop = true }
                    },
                    onNavigateCheatManager = { },
                    onNavigateSearch = {
                        navController.navigate(ROUTE_CATALOG) { launchSingleTop = true }
                    },
                    onNavigateSettings = {
                        navController.navigate(settingsRoute()) { launchSingleTop = true }
                    },
                    onNavigateProfile = navigateProfile,
                    onNavigateDiscord = navigateDiscord,

                    onNavigateFeedback = navigateFeedback,
                    onBackClick = navigateHome,
                    onInstallFirmware = null,
                    onInstallContent = openInstallChoiceDialog
                ) { openDrawer ->
                    CheatManagerScreen(onBackClick = navigateHome, onMenuClick = openDrawer)
                }
            }
            composable(ROUTE_SAVE_MANAGER) {
                val navigateHome = {
                    navController.navigate(ROUTE_LIBRARY) {
                        launchSingleTop = true
                        popUpTo(ROUTE_LIBRARY) { inclusive = false }
                    }
                }
                AdaptiveShell(
                    selected = PrimaryDestination.SaveData,
                    onNavigateSetup = {
                        navController.navigate(ROUTE_SETUP) { launchSingleTop = true }
                    },
                    onNavigateLibrary = {
                        navController.navigate(ROUTE_LIBRARY) { launchSingleTop = true }
                    },
                    onNavigateGameManager = { navigateGameManager(null) },
                    onNavigatePlayTime = { navigatePlayTime(null) },
                    onNavigateAchievements = navigateAchievementsRoot,
                    onNavigateSaveStates = { navController.navigate(saveStatesRoute()) { launchSingleTop = true } },
                    onNavigateSaveData = { },
                    onNavigateSearch = {
                        navController.navigate(ROUTE_CATALOG) { launchSingleTop = true }
                    },
                    onNavigateSettings = {
                        navController.navigate(settingsRoute()) { launchSingleTop = true }
                    },
                    onNavigateProfile = navigateProfile,
                    onNavigateDiscord = navigateDiscord,

                    onNavigateCheatManager = { navController.navigate(ROUTE_CHEAT_MANAGER) { launchSingleTop = true } },
                    onNavigateFeedback = navigateFeedback,
                    onBackClick = navigateHome,
                    onInstallFirmware = null,
                    onInstallContent = openInstallChoiceDialog
                ) {
                    SaveDataScreen(
                        focusTitleId = null,
                        onBackClick = navigateHome
                    )
                }
            }
            page(ROUTE_SAVE_MANAGER_WITH_TITLE) { entry ->
                SaveDataScreen(
                    focusTitleId = entry.arguments?.getString("titleId"),
                    onBackClick = { navController.popBackStack() }
                )
            }
            composable(ROUTE_SAVE_STATES) {
                val navigateHome = {
                    navController.navigate(ROUTE_LIBRARY) {
                        launchSingleTop = true
                        popUpTo(ROUTE_LIBRARY) { inclusive = false }
                    }
                }
                AdaptiveShell(
                    selected = PrimaryDestination.SaveStates,
                    onNavigateSetup = {
                        navController.navigate(ROUTE_SETUP) { launchSingleTop = true }
                    },
                    onNavigateLibrary = {
                        navController.navigate(ROUTE_LIBRARY) { launchSingleTop = true }
                    },
                    onNavigateGameManager = { navigateGameManager(null) },
                    onNavigatePlayTime = { navigatePlayTime(null) },
                    onNavigateAchievements = navigateAchievementsRoot,
                    onNavigateSaveStates = { },
                    onNavigateSaveData = { navController.navigate(saveManagerRoute()) { launchSingleTop = true } },
                    onNavigateSearch = {
                        navController.navigate(ROUTE_CATALOG) { launchSingleTop = true }
                    },
                    onNavigateSettings = {
                        navController.navigate(settingsRoute()) { launchSingleTop = true }
                    },
                    onNavigateProfile = navigateProfile,
                    onNavigateCheatManager = { navController.navigate(ROUTE_CHEAT_MANAGER) { launchSingleTop = true } },
                    onNavigateFeedback = navigateFeedback,
                    onBackClick = navigateHome,
                    onInstallFirmware = null,
                    onInstallContent = openInstallChoiceDialog
                ) {
                    SaveStatesScreen(
                        focusTitleId = null,
                        onBackClick = navigateHome
                    )
                }
            }
            page(ROUTE_SAVE_STATES_WITH_TITLE) { entry ->
                SaveStatesScreen(
                    focusTitleId = entry.arguments?.getString("titleId"),
                    onBackClick = { navController.popBackStack() }
                )
            }
            composable(ROUTE_PLAY_TIME) {
                val navigateHome = {
                    navController.navigate(ROUTE_LIBRARY) {
                        launchSingleTop = true
                        popUpTo(ROUTE_LIBRARY) { inclusive = false }
                    }
                }
                AdaptiveShell(
                    selected = PrimaryDestination.PlayTime,
                    onNavigateSetup = {
                        navController.navigate(ROUTE_SETUP) { launchSingleTop = true }
                    },
                    onNavigateLibrary = {
                        navController.navigate(ROUTE_LIBRARY) { launchSingleTop = true }
                    },
                    onNavigateGameManager = { navigateGameManager(null) },
                    onNavigatePlayTime = { },
                    onNavigateAchievements = navigateAchievementsRoot,
                    onNavigateSaveStates = { navController.navigate(saveStatesRoute()) { launchSingleTop = true } },
                    onNavigateSaveData = {
                        navController.navigate(saveManagerRoute()) { launchSingleTop = true }
                    },
                    onNavigateSearch = {
                        navController.navigate(ROUTE_CATALOG) { launchSingleTop = true }
                    },
                    onNavigateSettings = {
                        navController.navigate(settingsRoute()) { launchSingleTop = true }
                    },
                    onNavigateProfile = navigateProfile,
                    onNavigateDiscord = navigateDiscord,

                    onNavigateCheatManager = { navController.navigate(ROUTE_CHEAT_MANAGER) { launchSingleTop = true } },
                    onNavigateFeedback = navigateFeedback,
                    onBackClick = navigateHome,
                    onInstallFirmware = null,
                    onInstallContent = openInstallChoiceDialog
                ) { openDrawer ->
                    PlayTimeScreen(
                        onMenuClick = openDrawer,
                        onBackClick = navigateHome
                    )
                }
            }
            composable(ROUTE_ACHIEVEMENTS) {
                val navigateHome = {
                    navController.navigate(ROUTE_LIBRARY) {
                        launchSingleTop = true
                        popUpTo(ROUTE_LIBRARY) { inclusive = false }
                    }
                }
                AdaptiveShell(
                    selected = PrimaryDestination.Achievements,
                    onNavigateSetup = {
                        navController.navigate(ROUTE_SETUP) { launchSingleTop = true }
                    },
                    onNavigateLibrary = {
                        navController.navigate(ROUTE_LIBRARY) { launchSingleTop = true }
                    },
                    onNavigateGameManager = { navigateGameManager(null) },
                    onNavigatePlayTime = { navigatePlayTime(null) },
                    onNavigateAchievements = { },
                    onNavigateSaveStates = { navController.navigate(saveStatesRoute()) { launchSingleTop = true } },
                    onNavigateSaveData = {
                        navController.navigate(saveManagerRoute()) { launchSingleTop = true }
                    },
                    onNavigateSearch = {
                        navController.navigate(ROUTE_CATALOG) { launchSingleTop = true }
                    },
                    onNavigateSettings = {
                        navController.navigate(settingsRoute()) { launchSingleTop = true }
                    },
                    onNavigateProfile = navigateProfile,
                    onNavigateDiscord = navigateDiscord,

                    onNavigateCheatManager = { navController.navigate(ROUTE_CHEAT_MANAGER) { launchSingleTop = true } },
                    onNavigateFeedback = navigateFeedback,
                    onBackClick = navigateHome,
                    onInstallFirmware = null,
                    onInstallContent = openInstallChoiceDialog
                ) { openDrawer ->
                    AchievementsScreen(
                        onMenuClick = openDrawer,
                        onBackClick = navigateHome
                    )
                }
            }
            page(ROUTE_ACHIEVEMENTS_WITH_TITLE) { entry ->
                AchievementsScreen(
                    focusTitleId = entry.arguments?.getString("titleId"),
                    onMenuClick = null,
                    onBackClick = { navController.popBackStack() }
                )
            }
            page(ROUTE_PLAY_TIME_WITH_TITLE) { entry ->
                PlayTimeScreen(
                    focusTitleId = entry.arguments?.getString("titleId"),
                    onMenuClick = null,
                    onBackClick = { navController.popBackStack() }
                )
            }
            composable(ROUTE_PROFILE) {
                val navigateHome = {
                    navController.navigate(ROUTE_LIBRARY) {
                        launchSingleTop = true
                        popUpTo(ROUTE_LIBRARY) { inclusive = false }
                    }
                }
                AdaptiveShell(
                    selected = PrimaryDestination.Profile,
                    onNavigateSetup = {
                        navController.navigate(ROUTE_SETUP) { launchSingleTop = true }
                    },
                    onNavigateLibrary = {
                        navController.navigate(ROUTE_LIBRARY) { launchSingleTop = true }
                    },
                    onNavigateGameManager = { navigateGameManager(null) },
                    onNavigatePlayTime = { navigatePlayTime(null) },
                    onNavigateAchievements = navigateAchievementsRoot,
                    onNavigateSaveStates = { navController.navigate(saveStatesRoute()) { launchSingleTop = true } },
                    onNavigateSaveData = {
                        navController.navigate(saveManagerRoute()) { launchSingleTop = true }
                    },
                    onNavigateSearch = {
                        navController.navigate(ROUTE_CATALOG) { launchSingleTop = true }
                    },
                    onNavigateSettings = {
                        navController.navigate(settingsRoute()) { launchSingleTop = true }
                    },
                    onNavigateProfile = { },
                    onNavigateDiscord = navigateDiscord,
                    onNavigateCheatManager = { navController.navigate(ROUTE_CHEAT_MANAGER) { launchSingleTop = true } },
                    onNavigateFeedback = navigateFeedback,
                    onBackClick = navigateHome,
                    onInstallFirmware = null,
                    onInstallContent = openInstallChoiceDialog
                ) { openDrawer ->
                    ProfileScreen(
                        onBackClick = navigateHome,
                        onMenuClick = openDrawer,
                        onOpenGameDetails = { igdbId -> navController.navigate("$ROUTE_CATALOG_DETAIL_PREFIX/$igdbId") },
                        onOpenMyLists = navigateMyLists,
                        onOpenTrophies = { titleId -> navigateAchievements(titleId) },
                        onOpenProSettings = {
                            navController.navigate(settingsRoute(SettingsTab.Pro)) { launchSingleTop = true }
                        }
                    )
                }
            }
            composable(ROUTE_MY_LISTS) {
                val navigateHome = {
                    navController.navigate(ROUTE_LIBRARY) {
                        launchSingleTop = true
                        popUpTo(ROUTE_LIBRARY) { inclusive = false }
                    }
                }
                AdaptiveShell(
                    selected = PrimaryDestination.MyLists,
                    onNavigateSetup = {
                        navController.navigate(ROUTE_SETUP) { launchSingleTop = true }
                    },
                    onNavigateLibrary = {
                        navController.navigate(ROUTE_LIBRARY) { launchSingleTop = true }
                    },
                    onNavigateGameManager = { navigateGameManager(null) },
                    onNavigatePlayTime = { navigatePlayTime(null) },
                    onNavigateAchievements = navigateAchievementsRoot,
                    onNavigateSaveData = {
                        navController.navigate(saveManagerRoute()) { launchSingleTop = true }
                    },
                    onNavigateSearch = {
                        navController.navigate(ROUTE_CATALOG) { launchSingleTop = true }
                    },
                    onNavigateSettings = {
                        navController.navigate(settingsRoute()) { launchSingleTop = true }
                    },
                    onNavigateProfile = navigateProfile,
                    onNavigateDiscord = navigateDiscord,

                    onNavigateCheatManager = { navController.navigate(ROUTE_CHEAT_MANAGER) { launchSingleTop = true } },
                    onNavigateFeedback = navigateFeedback,
                    onBackClick = navigateHome,
                    onInstallFirmware = null,
                    onInstallContent = openInstallChoiceDialog
                ) { openDrawer ->
                    MyListsScreen(
                        onBackClick = navigateHome,
                        onMenuClick = openDrawer,
                        onGameClick = { igdbId -> navController.navigate("$ROUTE_CATALOG_DETAIL_PREFIX/$igdbId") }
                    )
                }
            }
            composable(ROUTE_DISCORD) {
                AdaptiveShell(
                    selected = PrimaryDestination.Discord,
                    onNavigateSetup = {
                        navController.navigate(ROUTE_SETUP) { launchSingleTop = true }
                    },
                    onNavigateLibrary = {
                        navController.navigate(ROUTE_LIBRARY) { launchSingleTop = true }
                    },
                    onNavigateGameManager = { navigateGameManager(null) },
                    onNavigatePlayTime = { navigatePlayTime(null) },
                    onNavigateAchievements = navigateAchievementsRoot,
                    onNavigateSaveData = {
                        navController.navigate(saveManagerRoute()) { launchSingleTop = true }
                    },
                    onNavigateSearch = {
                        navController.navigate(ROUTE_CATALOG) { launchSingleTop = true }
                    },
                    onNavigateSettings = {
                        navController.navigate(settingsRoute()) { launchSingleTop = true }
                    },
                    onNavigateProfile = navigateProfile,
                    onNavigateDiscord = { },
                    onNavigateCheatManager = { navController.navigate(ROUTE_CHEAT_MANAGER) { launchSingleTop = true } },
                    onNavigateFeedback = navigateFeedback,
                    onBackClick = { navController.popBackStack() },
                    onInstallFirmware = null,
                    onInstallContent = openInstallChoiceDialog
                ) { _ ->
                    DiscordScreen(onBackClick = { navController.popBackStack() })
                }
            }
            composable(ROUTE_FEEDBACK) {
                AdaptiveShell(
                    selected = PrimaryDestination.Feedback,
                    onNavigateSetup = {
                        navController.navigate(ROUTE_SETUP) { launchSingleTop = true }
                    },
                    onNavigateLibrary = {
                        navController.navigate(ROUTE_LIBRARY) { launchSingleTop = true }
                    },
                    onNavigateGameManager = { navigateGameManager(null) },
                    onNavigatePlayTime = { navigatePlayTime(null) },
                    onNavigateAchievements = navigateAchievementsRoot,
                    onNavigateSaveStates = { navController.navigate(saveStatesRoute()) { launchSingleTop = true } },
                    onNavigateSaveData = {
                        navController.navigate(saveManagerRoute()) { launchSingleTop = true }
                    },
                    onNavigateSearch = {
                        navController.navigate(ROUTE_CATALOG) { launchSingleTop = true }
                    },
                    onNavigateSettings = {
                        navController.navigate(settingsRoute()) { launchSingleTop = true }
                    },
                    onNavigateProfile = navigateProfile,
                    onNavigateDiscord = navigateDiscord,

                    onNavigateCheatManager = { navController.navigate(ROUTE_CHEAT_MANAGER) { launchSingleTop = true } },
                    onNavigateFeedback = {},
                    onBackClick = { navController.popBackStack() },
                    onInstallFirmware = null,
                    onInstallContent = null
                ) {
                    FeedbackScreen(onBackClick = { navController.popBackStack() })
                }
            }
            composable(
                ROUTE_HUB,
                arguments = listOf(
                    androidx.navigation.navArgument("tab") {
                        type = androidx.navigation.NavType.StringType
                        nullable = true
                        defaultValue = null
                    },
                    androidx.navigation.navArgument("storeTab") {
                        type = androidx.navigation.NavType.StringType
                        nullable = true
                        defaultValue = null
                    }
                )
            ) { hubBackStackEntry ->
                val hubTab = hubBackStackEntry.arguments?.getString("tab")
                val hubStoreTab = hubBackStackEntry.arguments?.getString("storeTab")
                val detailBackStack = androidx.compose.runtime.saveable.rememberSaveable(
                    saver = androidx.compose.runtime.saveable.listSaver(
                        save = { it.toList() },
                        restore = { androidx.compose.runtime.snapshots.SnapshotStateList<String>().also { list -> list.addAll(it) } }
                    )
                ) {
                    androidx.compose.runtime.mutableStateListOf<String>()
                }
                val closeDetail = {
                    if (detailBackStack.isNotEmpty()) detailBackStack.removeAt(detailBackStack.lastIndex)
                }
                val openDetail: (String) -> Unit = { contentId ->
                    if (detailBackStack.lastOrNull() != contentId) detailBackStack.add(contentId)
                }
                androidx.activity.compose.BackHandler(enabled = detailBackStack.isNotEmpty(), onBack = closeDetail)
                Box(modifier = Modifier.fillMaxSize()) {
                    TvUnderPage(covered = detailBackStack.isNotEmpty()) {
                    AdaptiveShell(
                        selected = PrimaryDestination.Hub,
                        onNavigateSetup = {
                            navController.navigate(ROUTE_SETUP) { launchSingleTop = true }
                        },
                        onNavigateLibrary = {
                            navController.navigate(ROUTE_LIBRARY) { launchSingleTop = true }
                        },
                        onNavigateGameManager = { navigateGameManager(null) },
                        onNavigatePlayTime = { navigatePlayTime(null) },
                        onNavigateAchievements = navigateAchievementsRoot,
                        onNavigateSaveStates = { navController.navigate(saveStatesRoute()) { launchSingleTop = true } },
                        onNavigateSaveData = {
                            navController.navigate(saveManagerRoute()) { launchSingleTop = true }
                        },
                        onNavigateSearch = {
                            navController.navigate(ROUTE_CATALOG) { launchSingleTop = true }
                        },
                        onNavigateSettings = {
                            navController.navigate(settingsRoute()) { launchSingleTop = true }
                        },
                        onNavigateProfile = navigateProfile,
                        onNavigateDiscord = navigateDiscord,
                        onNavigateCheatManager = { navController.navigate(ROUTE_CHEAT_MANAGER) { launchSingleTop = true } },
                        onNavigateFeedback = navigateFeedback,
                        onBackClick = { navController.popBackStack() },
                        onInstallFirmware = null,
                        onInstallContent = null
                    ) {
                        com.sbro.emucorev.ui.hub.HubScreen(
                            onBackClick = { navController.popBackStack() },
                            onOpenArticle = openDetail,
                            onOpenStoreItem = { id ->
                                navController.navigate("$ROUTE_STORE_ITEM/${Uri.encode(id)}") { launchSingleTop = true }
                            },
                            onOpenInstalled = {
                                navController.navigate(ROUTE_STORE_INSTALLED) { launchSingleTop = true }
                            },
                            initialTab = hubTab,
                            initialStoreTab = hubStoreTab,
                            backEnabled = detailBackStack.isEmpty()
                        )
                    }
                    }
                    androidx.compose.animation.AnimatedVisibility(
                        visible = detailBackStack.isNotEmpty(),
                        enter = androidx.compose.animation.slideInHorizontally(
                            animationSpec = tween(screenMillis(260), easing = EaseOut),
                            initialOffsetX = { it / 5 }
                        ) + fadeIn(animationSpec = tween(screenMillis(180))),
                        exit = androidx.compose.animation.slideOutHorizontally(
                            animationSpec = tween(screenMillis(220), easing = EaseIn),
                            targetOffsetX = { it / 5 }
                        ) + fadeOut(animationSpec = tween(screenMillis(180)))
                    ) {
                        detailBackStack.lastOrNull()?.let { contentId ->
                            TvPage {
                                com.sbro.emucorev.ui.hub.detail.HubDetailScreen(
                                    contentId = contentId,
                                    onBackClick = closeDetail,
                                    onOpenArticle = openDetail
                                )
                            }
                        }
                    }
                }
            }
            page(ROUTE_STORE_INSTALLED) {
                com.sbro.emucorev.ui.store.StoreInstalledScreen(
                    onBackClick = { navController.popBackStack() },
                    onOpenItem = { id ->
                        navController.navigate("$ROUTE_STORE_ITEM/${Uri.encode(id)}") { launchSingleTop = true }
                    }
                )
            }
            page("$ROUTE_STORE_ITEM/{id}") { backStackEntry ->
                com.sbro.emucorev.ui.store.StoreItemScreen(
                    itemId = backStackEntry.arguments?.getString("id").orEmpty(),
                    onBackClick = { navController.popBackStack() },
                    onOpenItem = { id -> navController.navigate("$ROUTE_STORE_ITEM/${Uri.encode(id)}") }
                )
            }
            composable(ROUTE_TRANSLATIONS) {
                AdaptiveShell(
                    selected = PrimaryDestination.Translations,
                    onNavigateSetup = {
                        navController.navigate(ROUTE_SETUP) { launchSingleTop = true }
                    },
                    onNavigateLibrary = {
                        navController.navigate(ROUTE_LIBRARY) { launchSingleTop = true }
                    },
                    onNavigateGameManager = { navigateGameManager(null) },
                    onNavigatePlayTime = { navigatePlayTime(null) },
                    onNavigateAchievements = navigateAchievementsRoot,
                    onNavigateSaveStates = { navController.navigate(saveStatesRoute()) { launchSingleTop = true } },
                    onNavigateSaveData = {
                        navController.navigate(saveManagerRoute()) { launchSingleTop = true }
                    },
                    onNavigateSearch = {
                        navController.navigate(ROUTE_CATALOG) { launchSingleTop = true }
                    },
                    onNavigateSettings = {
                        navController.navigate(settingsRoute()) { launchSingleTop = true }
                    },
                    onNavigateProfile = navigateProfile,
                    onNavigateDiscord = navigateDiscord,
                    onNavigateCheatManager = { navController.navigate(ROUTE_CHEAT_MANAGER) { launchSingleTop = true } },
                    onNavigateFeedback = navigateFeedback,
                    onBackClick = { navController.popBackStack() },
                    onInstallFirmware = null,
                    onInstallContent = openInstallChoiceDialog
                ) { openDrawer ->
                    TranslationManagerScreen(titleId = null, onBackClick = { navController.popBackStack() }, onMenuClick = openDrawer)
                }
            }
            page(ROUTE_TRANSLATIONS_WITH_TITLE) { entry ->
                TranslationManagerScreen(
                    titleId = entry.arguments?.getString("titleId"),
                    onBackClick = { navController.popBackStack() }
                )
            }
            composable(ROUTE_PROJECTS) {
                AdaptiveShell(
                    selected = PrimaryDestination.Projects,
                    onNavigateSetup = {
                        navController.navigate(ROUTE_SETUP) { launchSingleTop = true }
                    },
                    onNavigateLibrary = {
                        navController.navigate(ROUTE_LIBRARY) { launchSingleTop = true }
                    },
                    onNavigateGameManager = { navigateGameManager(null) },
                    onNavigatePlayTime = { navigatePlayTime(null) },
                    onNavigateAchievements = navigateAchievementsRoot,
                    onNavigateSaveStates = { navController.navigate(saveStatesRoute()) { launchSingleTop = true } },
                    onNavigateSaveData = {
                        navController.navigate(saveManagerRoute()) { launchSingleTop = true }
                    },
                    onNavigateSearch = {
                        navController.navigate(ROUTE_CATALOG) { launchSingleTop = true }
                    },
                    onNavigateSettings = {
                        navController.navigate(settingsRoute()) { launchSingleTop = true }
                    },
                    onNavigateProfile = navigateProfile,
                    onNavigateDiscord = navigateDiscord,
                    onNavigateCheatManager = { navController.navigate(ROUTE_CHEAT_MANAGER) { launchSingleTop = true } },
                    onNavigateFeedback = navigateFeedback,
                    onBackClick = { navController.popBackStack() },
                    onInstallFirmware = null,
                    onInstallContent = null
                ) {
                    OurProjectsScreen(onBackClick = { navController.popBackStack() })
                }
            }
            composable(ROUTE_GAME_MANAGER) {
                val navigateHome = {
                    navController.navigate(ROUTE_LIBRARY) {
                        launchSingleTop = true
                        popUpTo(ROUTE_LIBRARY) { inclusive = false }
                    }
                }
                AdaptiveShell(
                    selected = PrimaryDestination.GameManager,
                    onNavigateSetup = {
                        navController.navigate(ROUTE_SETUP) { launchSingleTop = true }
                    },
                    onNavigateLibrary = {
                        navController.navigate(ROUTE_LIBRARY) { launchSingleTop = true }
                    },
                    onNavigateGameManager = { },
                    onNavigatePlayTime = { navigatePlayTime(null) },
                    onNavigateAchievements = navigateAchievementsRoot,
                    onNavigateSaveStates = { navController.navigate(saveStatesRoute()) { launchSingleTop = true } },
                    onNavigateSaveData = {
                        navController.navigate(saveManagerRoute()) { launchSingleTop = true }
                    },
                    onNavigateSearch = {
                        navController.navigate(ROUTE_CATALOG) { launchSingleTop = true }
                    },
                    onNavigateSettings = {
                        navController.navigate(settingsRoute()) { launchSingleTop = true }
                    },
                    onNavigateProfile = navigateProfile,
                    onNavigateDiscord = navigateDiscord,

                    onNavigateCheatManager = { navController.navigate(ROUTE_CHEAT_MANAGER) { launchSingleTop = true } },
                    onNavigateFeedback = navigateFeedback,
                    onBackClick = navigateHome,
                    onInstallFirmware = null,
                    onInstallContent = openInstallChoiceDialog
                ) { openDrawer ->
                    GameManagerScreen(
                        onMenuClick = openDrawer,
                        onBackClick = navigateHome,
                        onOpenTouchLayoutEditor = { titleId ->
                            navController.navigate(touchLayoutEditorGameRoute(titleId)) { launchSingleTop = true }
                        },
                        onOpenGpuDriverManager = {
                            navController.navigate(gpuDriverRoute(it)) { launchSingleTop = true }
                        }
                    )
                }
            }
            page(ROUTE_GAME_MANAGER_WITH_TITLE) { entry ->
                GameManagerScreen(
                    initialTitleId = entry.arguments?.getString("titleId"),
                    onMenuClick = null,
                    onBackClick = { navController.popBackStack() },
                    onOpenTouchLayoutEditor = { titleId ->
                        navController.navigate(touchLayoutEditorGameRoute(titleId)) { launchSingleTop = true }
                    },
                    onOpenGpuDriverManager = {
                        navController.navigate(gpuDriverRoute(it)) { launchSingleTop = true }
                    }
                )
            }
            page(
                "$ROUTE_DETAIL_PREFIX/{titleId}"
            ) { entry ->
                GameDetailScreen(
                    titleId = entry.arguments?.getString("titleId"),
                    igdbId = null,
                    onBack = { navController.popBackStack() },
                    onOpenSaveManager = { titleId ->
                        navController.navigate(saveManagerRoute(titleId)) { launchSingleTop = true }
                    },
                    onOpenSaveStates = { titleId ->
                        navController.navigate(saveStatesRoute(titleId)) { launchSingleTop = true }
                    },
                    onOpenTranslations = { titleId -> navController.navigate(translationsRoute(titleId)) { launchSingleTop = true } },
                    onInstallDlc = { titleId -> openDlcInstall("", titleId) }
                )
            }
            page(
                "$ROUTE_CATALOG_DETAIL_PREFIX/{igdbId}"
            ) { entry ->
                GameDetailScreen(
                    titleId = null,
                    igdbId = entry.arguments?.getString("igdbId")?.toLongOrNull(),
                    onBack = { navController.popBackStack() }
                )
            }
        }
    }
    }

    if (preparingLaunch) {
        Box(Modifier.fillMaxSize(), contentAlignment = Alignment.BottomCenter) {
            LinearProgressIndicator(modifier = Modifier.fillMaxWidth())
        }
    }

    if (showInstallChoiceDialog) {
        InstallGameChoiceDialog(
            zrif = installChoiceZrif,
            onZrifChange = { installChoiceZrif = it },
            onDismiss = {
                showInstallChoiceDialog = false
                installChoiceZrif = ""
            },
            onInstallArchive = {
                showInstallChoiceDialog = false
                installChoiceZrif = ""
                openContentInstall()
            },
            onRepairArchive = {
                showInstallChoiceDialog = false
                installChoiceZrif = ""
                openRepairContentInstall()
            },
            onInstallLicense = openLicenseInstall,
            onInstallPkg = { zrif ->
                showInstallChoiceDialog = false
                installChoiceZrif = ""
                openPkgInstall(zrif)
            },
            onInstallDlc = { zrif ->
                showInstallChoiceDialog = false
                installChoiceZrif = ""
                openDlcInstall(zrif, null)
            }
        )
    }

    SetupInstallDialog(
        uiState = installUiState,
        onDismiss = installViewModel::dismissDialog,
        onCancel = installViewModel::cancelArchivePreparation
    )

    ArchivePackageSelectionDialog(
        state = archivePackageSelection,
        onSelect = installViewModel::chooseArchivePackage,
        onCancel = installViewModel::cancelArchivePackageChoice
    )

    if (
        showWelcomeDialog &&
        preferences.onboardingCompleted &&
        (currentRoute == ROUTE_LIBRARY || currentRoute == ROUTE_HOME)
    ) {
        ProWelcomeDialog(
            onContinue = {
                preferences.welcomeDialogShown = true
                showWelcomeDialog = false
            }
        )
    }

    ProReminderHost(
        isHomeVisible = !showWelcomeDialog &&
            preferences.onboardingCompleted &&
            (currentRoute == ROUTE_LIBRARY || currentRoute == ROUTE_HOME)
    )


}

/** A route that opens over the whole screen, without the menu beside it. */
private fun NavGraphBuilder.page(
    route: String,
    content: @Composable (NavBackStackEntry) -> Unit
) = composable(route) { entry -> TvPage { content(entry) } }

private fun appScreenEnterTransition(): EnterTransition {
    return appScreenPopEnterTransition()
}

private fun appScreenExitTransition(): ExitTransition {
    return ExitTransition.None
}

private fun screenMillis(usual: Int): Int = AppMotion.millis(MotionKind.SCREENS, usual)

private fun appScreenPopEnterTransition(): EnterTransition {
    return fadeIn(animationSpec = tween(screenMillis(260), delayMillis = screenMillis(70), easing = EaseOut)) +
        scaleIn(initialScale = 0.96f, animationSpec = tween(screenMillis(260), delayMillis = screenMillis(70), easing = EaseOut))
}

private fun appScreenPopExitTransition(): ExitTransition {
    return fadeOut(animationSpec = tween(screenMillis(110), easing = EaseIn)) +
        scaleOut(targetScale = 1.0f, animationSpec = tween(screenMillis(110), easing = EaseIn))
}
