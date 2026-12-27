// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.navigation

import androidx.compose.ui.focus.focusProperties
import androidx.compose.ui.focus.FocusDirection
import androidx.compose.foundation.focusGroup
import android.view.KeyEvent as AndroidKeyEvent
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.clickable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.interaction.collectIsFocusedAsState
import androidx.compose.ui.input.key.onPreviewKeyEvent
import androidx.compose.ui.text.style.TextOverflow
import android.annotation.SuppressLint
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.focusable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.asPaddingValues
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.navigationBars
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsIgnoringVisibility
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import com.sbro.emucorev.core.LocalTvUiEnvironment
import com.sbro.emucorev.tv.TvMenuItem
import com.sbro.emucorev.tv.TvMenuSection
import com.sbro.emucorev.tv.TvShell
import com.sbro.emucorev.tv.rememberTvFilesMenuItem
import com.sbro.emucorev.ui.theme.neon.neonShape
import com.sbro.emucorev.ui.theme.neon.neonShapeCorners
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.AccountCircle
import androidx.compose.material.icons.rounded.Apps
import androidx.compose.material.icons.rounded.AutoFixHigh
import androidx.compose.material.icons.rounded.EmojiEvents
import androidx.compose.material.icons.rounded.Feedback
import androidx.compose.material.icons.rounded.Forum
import androidx.compose.material.icons.rounded.Games
import androidx.compose.material.icons.rounded.History
import androidx.compose.material.icons.rounded.Inventory2
import androidx.compose.material.icons.rounded.QueryStats
import androidx.compose.material.icons.rounded.Refresh
import androidx.compose.material.icons.rounded.Save
import androidx.compose.material.icons.rounded.Newspaper
import androidx.compose.material.icons.rounded.Search
import androidx.compose.material.icons.rounded.Settings
import androidx.compose.material.icons.rounded.SettingsEthernet
import androidx.compose.material.icons.rounded.SystemUpdateAlt
import androidx.compose.material.icons.rounded.Translate
import androidx.compose.material.icons.rounded.Tune
import androidx.compose.material.icons.rounded.VideogameAsset
import androidx.compose.material3.DrawerValue
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ModalDrawerSheet
import androidx.compose.material3.ModalNavigationDrawer
import com.sbro.emucorev.ui.theme.style.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.rememberDrawerState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import com.sbro.emucorev.R
import com.sbro.emucorev.core.CHEATS_ENABLED
import com.sbro.emucorev.core.ProPurchaseManager
import com.sbro.emucorev.data.DrawerVisualStyle
import com.sbro.emucorev.ui.common.rememberDebouncedClick
import com.sbro.emucorev.ui.theme.LocalCustomizationSettings
import com.sbro.emucorev.ui.theme.shouldUseExpandedShell
import kotlinx.coroutines.launch
import com.sbro.emucorev.ui.common.fadingVerticalScroll
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.foundation.gestures.LocalBringIntoViewSpec
import androidx.compose.foundation.gestures.BringIntoViewSpec
import androidx.compose.foundation.ExperimentalFoundationApi

enum class PrimaryDestination {
    Home, Setup, Library, MyLists, GameManager, PlayTime, Achievements, SaveData, SaveStates, Translations, CheatManager, Search, Settings, Profile, Discord, Feedback, Projects, Hub
}

/** Opens the "Our other projects" screen from the drawer; null hides the drawer entry. */
val LocalOpenProjects = staticCompositionLocalOf<(() -> Unit)?> { null }

/** Opens the Hub (news and Store) from the drawer; null hides the drawer entry. */
val LocalOpenHub = staticCompositionLocalOf<(() -> Unit)?> { null }

/** Opens the manager of translations from the drawer; null hides the drawer entry. */
val LocalOpenTranslations = staticCompositionLocalOf<(() -> Unit)?> { null }

/** Starts the PS Vita mode (the console's own Home); null in a build without it, which hides the drawer entry. */
val LocalOpenVitaMode = staticCompositionLocalOf<(() -> Unit)?> { null }

private enum class MobileLeadingAction {
    Drawer,
    Back
}

private val LocalDrawerVisualStyle = staticCompositionLocalOf { DrawerVisualStyle.CLASSIC }

@OptIn(ExperimentalLayoutApi::class)
@SuppressLint("ConfigurationScreenWidthHeight")
@Composable
fun AdaptiveShell(
    selected: PrimaryDestination,
    immersiveContent: Boolean = false,
    onNavigateSetup: () -> Unit,
    onNavigateLibrary: () -> Unit,
    onNavigateGameManager: () -> Unit,
    onNavigatePlayTime: () -> Unit,
    onNavigateAchievements: () -> Unit,
    onNavigateSaveData: () -> Unit,
    onNavigateSaveStates: () -> Unit = {},
    onNavigateCheatManager: () -> Unit,
    onNavigateSearch: () -> Unit,
    onNavigateSettings: () -> Unit,
    onNavigateProfile: () -> Unit = {},
    onNavigateDiscord: () -> Unit = {},

    onNavigateFeedback: () -> Unit = {},
    onBackClick: (() -> Unit)? = null,
    onInstallFirmware: (() -> Unit)? = null,
    onInstallContent: (() -> Unit)? = null,
    onRefreshLibrary: (() -> Unit)? = null,
    content: @Composable ((() -> Unit)?) -> Unit
) {
    val drawerVisualStyle = LocalCustomizationSettings.current.drawerVisualStyle
    if (LocalTvUiEnvironment.current.enabled) {
        val context = LocalContext.current
        val proState by remember(context) { ProPurchaseManager.getInstance(context) }.state.collectAsState()
        val openProjects = LocalOpenProjects.current
        val openHub = LocalOpenHub.current
        val openVitaMode = LocalOpenVitaMode.current
        val openTranslations = LocalOpenTranslations.current
        fun item(icon: ImageVector, label: String, destination: PrimaryDestination?, onClick: (() -> Unit)?) =
            onClick?.let { TvMenuItem(icon, label, selected = destination == selected, onClick = it) }
        TvShell(
            sections = listOf(
                TvMenuSection(
                    stringResource(R.string.shell_quick_actions),
                    listOfNotNull(
                        item(Icons.Rounded.Games, stringResource(R.string.nav_library), PrimaryDestination.Library, onNavigateLibrary),
                        item(Icons.Rounded.VideogameAsset, stringResource(R.string.nav_vita_mode), null, openVitaMode),
                        item(Icons.Rounded.SettingsEthernet, stringResource(R.string.nav_setup), PrimaryDestination.Setup, onNavigateSetup),
                        item(Icons.Rounded.Search, stringResource(R.string.nav_catalog), PrimaryDestination.Search, onNavigateSearch),
                        item(Icons.Rounded.Newspaper, stringResource(R.string.hub_title), PrimaryDestination.Hub, openHub),
                        item(Icons.Rounded.EmojiEvents, stringResource(R.string.nav_achievements), PrimaryDestination.Achievements, onNavigateAchievements),
                        item(Icons.Rounded.AccountCircle, stringResource(R.string.nav_profile), PrimaryDestination.Profile, onNavigateProfile),
                        item(Icons.Rounded.Forum, stringResource(R.string.discord_title), PrimaryDestination.Discord, onNavigateDiscord)
                    )
                ),
                TvMenuSection(
                    stringResource(R.string.shell_setup_section),
                    listOfNotNull(
                        item(Icons.Rounded.SystemUpdateAlt, stringResource(R.string.shell_install_firmware), null, onInstallFirmware),
                        item(Icons.Rounded.Inventory2, stringResource(R.string.shell_install_content), null, onInstallContent),
                        item(Icons.Rounded.Refresh, stringResource(R.string.library_refresh), null, onRefreshLibrary),
                        rememberTvFilesMenuItem()
                    )
                ),
                TvMenuSection(
                    stringResource(R.string.shell_tools_section),
                    listOfNotNull(
                        item(Icons.Rounded.Tune, stringResource(R.string.nav_game_manager), PrimaryDestination.GameManager, onNavigateGameManager),
                        item(Icons.Rounded.QueryStats, stringResource(R.string.nav_play_time), PrimaryDestination.PlayTime, onNavigatePlayTime),
                        item(Icons.Rounded.Save, stringResource(R.string.nav_save_manager), PrimaryDestination.SaveData, onNavigateSaveData),
                        item(Icons.Rounded.History, stringResource(R.string.nav_save_states), PrimaryDestination.SaveStates, onNavigateSaveStates),
                        item(Icons.Rounded.AutoFixHigh, stringResource(R.string.nav_cheat_manager), PrimaryDestination.CheatManager, onNavigateCheatManager.takeIf { CHEATS_ENABLED }),
                        item(Icons.Rounded.Translate, stringResource(R.string.translations_title), PrimaryDestination.Translations, openTranslations)
                    )
                ),
                TvMenuSection(
                    stringResource(R.string.shell_app_section),
                    listOfNotNull(
                        item(Icons.Rounded.Settings, stringResource(R.string.nav_settings), PrimaryDestination.Settings, onNavigateSettings),
                        item(Icons.Rounded.Apps, stringResource(R.string.projects_title), PrimaryDestination.Projects, openProjects),
                        item(Icons.Rounded.Feedback, stringResource(R.string.feedback_title), PrimaryDestination.Feedback, onNavigateFeedback)
                    )
                )
            ),
            menuEnabled = !immersiveContent,
            logo = if (proState.isProUnlocked) R.drawable.ic_drawer_app_pro else R.drawable.ic_drawer_app,
            itemShape = neonShape(if (drawerVisualStyle == DrawerVisualStyle.COMPACT) 12.dp else 18.dp),
            content = { content(null) }
        )
        return
    }
    val navContent: @Composable () -> Unit = {
        SideNavigation(
            selected = selected,
            onNavigateSetup = onNavigateSetup,
            onNavigateLibrary = onNavigateLibrary,
            onNavigateGameManager = onNavigateGameManager,
            onNavigatePlayTime = onNavigatePlayTime,
            onNavigateAchievements = onNavigateAchievements,
            onNavigateSaveData = onNavigateSaveData,
            onNavigateSaveStates = onNavigateSaveStates,
            onNavigateCheatManager = onNavigateCheatManager,
            onNavigateSearch = onNavigateSearch,
            onNavigateSettings = onNavigateSettings,
            onNavigateProfile = onNavigateProfile,
            onNavigateDiscord = onNavigateDiscord,

            onNavigateFeedback = onNavigateFeedback,
            onInstallFirmware = onInstallFirmware,
            onInstallContent = onInstallContent,
            onRefreshLibrary = onRefreshLibrary,
            drawerVisualStyle = drawerVisualStyle,
            onCloseDrawer = { }
        )
    }
    val configuration = LocalConfiguration.current
    val isWide = configuration.shouldUseExpandedShell()

    if (isWide) {
        Row(
            modifier = Modifier
                .fillMaxSize()
                .background(MaterialTheme.colorScheme.background)
        ) {
            Box(
                modifier = Modifier
                    .fillMaxHeight()
                    .width(
                        if (immersiveContent) 0.dp else when (drawerVisualStyle) {
                            DrawerVisualStyle.COMPACT -> 272.dp
                            DrawerVisualStyle.CONSOLE -> 348.dp
                            else -> 320.dp
                        }
                    )
                    .padding(start = if (immersiveContent) 0.dp else 12.dp, top = 12.dp, bottom = 12.dp)
            ) {
                if (!immersiveContent) navContent()
            }
            Box(
                modifier = Modifier
                    .weight(1f)
                    .fillMaxHeight()
            ) {
                content(null)
            }
        }
    } else {
        CompactAdaptiveShell(
            selected = selected,
            immersiveContent = immersiveContent,
            onNavigateSetup = onNavigateSetup,
            onNavigateLibrary = onNavigateLibrary,
            onNavigateGameManager = onNavigateGameManager,
            onNavigatePlayTime = onNavigatePlayTime,
            onNavigateAchievements = onNavigateAchievements,
            onNavigateSaveData = onNavigateSaveData,
            onNavigateSaveStates = onNavigateSaveStates,
            onNavigateCheatManager = onNavigateCheatManager,
            onNavigateSearch = onNavigateSearch,
            onNavigateSettings = onNavigateSettings,
            onNavigateProfile = onNavigateProfile,
            onNavigateDiscord = onNavigateDiscord,

            onNavigateFeedback = onNavigateFeedback,
            onBackClick = onBackClick,
            onInstallFirmware = onInstallFirmware,
            onInstallContent = onInstallContent,
            onRefreshLibrary = onRefreshLibrary,
            drawerVisualStyle = drawerVisualStyle,
            content = content
        )
    }
}

@OptIn(ExperimentalLayoutApi::class)
@SuppressLint("ConfigurationScreenWidthHeight")
@Composable
private fun CompactAdaptiveShell(
    selected: PrimaryDestination,
    immersiveContent: Boolean,
    onNavigateSetup: () -> Unit,
    onNavigateLibrary: () -> Unit,
    onNavigateGameManager: () -> Unit,
    onNavigatePlayTime: () -> Unit,
    onNavigateAchievements: () -> Unit,
    onNavigateSaveData: () -> Unit,
    onNavigateSaveStates: () -> Unit,
    onNavigateCheatManager: () -> Unit,
    onNavigateSearch: () -> Unit,
    onNavigateSettings: () -> Unit,
    onNavigateProfile: () -> Unit,
    onNavigateDiscord: () -> Unit,
    onNavigateFeedback: () -> Unit,
    onBackClick: (() -> Unit)?,
    onInstallFirmware: (() -> Unit)?,
    onInstallContent: (() -> Unit)?,
    onRefreshLibrary: (() -> Unit)?,
    drawerVisualStyle: DrawerVisualStyle,
    content: @Composable ((() -> Unit)?) -> Unit
) {
    val configuration = LocalConfiguration.current
    val statusPadding = WindowInsets.statusBarsIgnoringVisibility.asPaddingValues().calculateTopPadding()
    val isLandscapeCompact = configuration.screenWidthDp > configuration.screenHeightDp
    val drawerWidthFraction = when {
        drawerVisualStyle == DrawerVisualStyle.COMPACT && isLandscapeCompact -> 0.40f
        drawerVisualStyle == DrawerVisualStyle.COMPACT -> 0.66f
        drawerVisualStyle == DrawerVisualStyle.CONSOLE && isLandscapeCompact -> 0.58f
        drawerVisualStyle == DrawerVisualStyle.CONSOLE -> 0.82f
        isLandscapeCompact -> 0.54f
        else -> 0.74f
    }
    val drawerTopPadding = maxOf(statusPadding, 32.dp)
    val drawerState = rememberDrawerState(initialValue = DrawerValue.Closed)
    val scope = rememberCoroutineScope()

    val mobileLeadingAction = if (selected != PrimaryDestination.Home && onBackClick != null) {
        MobileLeadingAction.Back
    } else {
        MobileLeadingAction.Drawer
    }
    val leadingActionClick = when (mobileLeadingAction) {
        MobileLeadingAction.Drawer -> rememberDebouncedClick {
            scope.launch {
                if (drawerState.isClosed) drawerState.open() else drawerState.close()
            }
        }
        MobileLeadingAction.Back -> {
            { onBackClick?.invoke(); Unit }
        }
    }

    LaunchedEffect(selected, mobileLeadingAction) {
        if (drawerState.isOpen) drawerState.close()
    }

    BackHandler(enabled = drawerState.isOpen) {
        scope.launch { drawerState.close() }
    }

    ModalNavigationDrawer(
        drawerState = drawerState,
        gesturesEnabled = !immersiveContent && mobileLeadingAction == MobileLeadingAction.Drawer,
        scrimColor = MaterialTheme.colorScheme.scrim.copy(alpha = 0.42f),
        drawerContent = {
            ModalDrawerSheet(
                modifier = Modifier
                    .fillMaxHeight()
                    .fillMaxWidth(drawerWidthFraction)
                    .widthIn(min = 292.dp, max = 360.dp),
                drawerShape = when (drawerVisualStyle) {
                    DrawerVisualStyle.COMPACT -> neonShapeCorners(topEnd = 12.dp, bottomEnd = 12.dp)
                    DrawerVisualStyle.GLASS -> neonShapeCorners(topEnd = 38.dp, bottomEnd = 38.dp)
                    DrawerVisualStyle.CONSOLE -> neonShape(0.dp)
                    DrawerVisualStyle.CLASSIC -> neonShapeCorners(topEnd = 30.dp, bottomEnd = 30.dp)
                },
                drawerContainerColor = when (drawerVisualStyle) {
                    DrawerVisualStyle.GLASS -> MaterialTheme.colorScheme.surface.copy(alpha = 0.88f)
                    DrawerVisualStyle.CONSOLE -> MaterialTheme.colorScheme.surfaceContainerLowest
                    else -> MaterialTheme.colorScheme.surface
                },
                drawerContentColor = MaterialTheme.colorScheme.onSurface,
                drawerTonalElevation = 6.dp,
                windowInsets = WindowInsets(0, 0, 0, 0)
            ) {
                SideNavigation(
                    selected = selected,
                    onNavigateSetup = onNavigateSetup,
                    onNavigateLibrary = onNavigateLibrary,
                    onNavigateGameManager = onNavigateGameManager,
                    onNavigatePlayTime = onNavigatePlayTime,
                    onNavigateAchievements = onNavigateAchievements,
                    onNavigateSaveData = onNavigateSaveData,
                    onNavigateSaveStates = onNavigateSaveStates,
            onNavigateCheatManager = onNavigateCheatManager,
                    onNavigateSearch = onNavigateSearch,
                    onNavigateSettings = onNavigateSettings,
                    onNavigateProfile = onNavigateProfile,
            onNavigateDiscord = onNavigateDiscord,

                    onNavigateFeedback = onNavigateFeedback,
                    onInstallFirmware = onInstallFirmware,
                    onInstallContent = onInstallContent,
                    onRefreshLibrary = onRefreshLibrary,
                    drawerVisualStyle = drawerVisualStyle,
                    wrapInSurface = false,
                    topInset = drawerTopPadding,
                    onCloseDrawer = { scope.launch { drawerState.snapTo(DrawerValue.Closed) } }
                )
            }
        }
    ) {
        Box(modifier = Modifier.fillMaxSize()) {
            content(
                if (mobileLeadingAction == MobileLeadingAction.Drawer) leadingActionClick else null
            )
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun SideNavigation(
    selected: PrimaryDestination,
    onNavigateSetup: () -> Unit,
    onNavigateLibrary: () -> Unit,
    onNavigateGameManager: () -> Unit,
    onNavigatePlayTime: () -> Unit,
    onNavigateAchievements: () -> Unit,
    onNavigateSaveData: () -> Unit,
    onNavigateSaveStates: () -> Unit,
    onNavigateCheatManager: () -> Unit,
    onNavigateSearch: () -> Unit,
    onNavigateSettings: () -> Unit,
    onNavigateProfile: () -> Unit,
    onNavigateDiscord: () -> Unit,
    onNavigateFeedback: () -> Unit,
    onInstallFirmware: (() -> Unit)?,
    onInstallContent: (() -> Unit)?,
    onRefreshLibrary: (() -> Unit)?,
    drawerVisualStyle: DrawerVisualStyle,
    wrapInSurface: Boolean = true,
    topInset: Dp = WindowInsets.statusBarsIgnoringVisibility.asPaddingValues().calculateTopPadding(),
    onCloseDrawer: () -> Unit
) {
    val context = LocalContext.current
    val proManager = remember(context) { ProPurchaseManager.getInstance(context) }
    val proState by proManager.state.collectAsState()
    val drawerInset = when (drawerVisualStyle) {
        DrawerVisualStyle.COMPACT -> 12.dp
        DrawerVisualStyle.CONSOLE -> 22.dp
        else -> 18.dp
    }
    val drawerBottomInset = WindowInsets.navigationBars.asPaddingValues().calculateBottomPadding()
    val drawerBottomPadding = drawerInset + if (wrapInSurface) {
        drawerBottomInset
    } else {
        maxOf(drawerBottomInset, 18.dp)
    }

    val navigateLibrary = rememberDebouncedClick {
        onCloseDrawer()
        onNavigateLibrary()
    }
    val navigateSetup = rememberDebouncedClick {
        onCloseDrawer()
        onNavigateSetup()
    }
    val navigateSearch = rememberDebouncedClick {
        onCloseDrawer()
        onNavigateSearch()
    }
    val navigateGameManager = rememberDebouncedClick {
        onCloseDrawer()
        onNavigateGameManager()
    }
    val navigatePlayTime = rememberDebouncedClick {
        onCloseDrawer()
        onNavigatePlayTime()
    }
    val navigateAchievements = rememberDebouncedClick {
        onCloseDrawer()
        onNavigateAchievements()
    }
    val navigateSaveData = rememberDebouncedClick {
        onCloseDrawer()
        onNavigateSaveData()
    }
    val navigateSaveStates = rememberDebouncedClick {
        onCloseDrawer()
        onNavigateSaveStates()
    }
    val navigateCheatManager = rememberDebouncedClick {
        onCloseDrawer()
        onNavigateCheatManager()
    }
    val navigateSettings = rememberDebouncedClick {
        onCloseDrawer()
        onNavigateSettings()
    }
    val navigateProfile = rememberDebouncedClick {
        onCloseDrawer()
        onNavigateProfile()
    }
    val navigateDiscord = rememberDebouncedClick {
        onCloseDrawer()
        onNavigateDiscord()
    }
    val openProjects = LocalOpenProjects.current
    val navigateProjects = openProjects?.let {
        rememberDebouncedClick {
            onCloseDrawer()
            it()
        }
    }
    val openTranslations = LocalOpenTranslations.current
    val navigateTranslations = openTranslations?.let {
        rememberDebouncedClick {
            onCloseDrawer()
            it()
        }
    }
    val openVitaMode = LocalOpenVitaMode.current
    val startVitaMode = openVitaMode?.let {
        rememberDebouncedClick {
            onCloseDrawer()
            it()
        }
    }
    val openHub = LocalOpenHub.current
    val navigateHub = openHub?.let {
        rememberDebouncedClick {
            onCloseDrawer()
            it()
        }
    }
    val navigateFeedback = rememberDebouncedClick {
        onCloseDrawer()
        onNavigateFeedback()
    }
    val installFirmware = onInstallFirmware?.let {
        rememberDebouncedClick {
            onCloseDrawer()
            it()
        }
    }
    val installContent = onInstallContent?.let {
        rememberDebouncedClick {
            onCloseDrawer()
            it()
        }
    }
    val refreshLibrary = onRefreshLibrary?.let {
        rememberDebouncedClick {
            onCloseDrawer()
            it()
        }
    }
    val hasSetupActions = installFirmware != null || installContent != null
    val hasLibraryActions = refreshLibrary != null
    val hasToolsActions = true

    // With a remote or a gamepad, focus scrolls the drawer only until the focused row touches the edge, so the
    // last row sat flush against the bottom with its padding out of view. Rows come into view with a margin
    // instead, which also reveals the padding at either end.
    val focusMargin = with(LocalDensity.current) { (drawerInset + drawerBottomInset + 16.dp).toPx() }
    val drawerBringIntoView = remember(focusMargin) { MarginBringIntoViewSpec(focusMargin) }
    val content: @Composable () -> Unit = {
        Column(
            modifier = Modifier
                .fillMaxHeight()
                .fadingVerticalScroll(rememberScrollState())
                .padding(
                    start = drawerInset,
                    end = drawerInset,
                    top = drawerInset + topInset + 4.dp,
                    bottom = drawerBottomPadding
                ),
            verticalArrangement = Arrangement.spacedBy(14.dp)
        ) {
            Row(
                modifier = Modifier.padding(start = 6.dp, end = 6.dp),
                verticalAlignment = Alignment.CenterVertically
            ) {
                Image(
                    painter = painterResource(
                        if (proState.isProUnlocked) {
                            R.drawable.ic_drawer_app_pro
                        } else {
                            R.drawable.ic_drawer_app
                        }
                    ),
                    contentDescription = null,
                    modifier = Modifier
                        .size(52.dp)
                        .clip(CircleShape)
                )
                Text(
                    text = stringResource(R.string.app_name_emucorev),
                    style = MaterialTheme.typography.headlineSmall,
                    color = MaterialTheme.colorScheme.onSurface,
                    modifier = Modifier
                        .weight(1f)
                        .padding(start = 14.dp)
                )
            }
            DrawerSectionTitle(stringResource(R.string.shell_quick_actions))
            ShellItem(
                icon = Icons.Rounded.Games,
                label = stringResource(R.string.nav_library),
                selected = selected == PrimaryDestination.Library,
                onClick = navigateLibrary
            )
            if (startVitaMode != null) {
                ShellAction(
                    icon = Icons.Rounded.VideogameAsset,
                    label = stringResource(R.string.nav_vita_mode),
                    onClick = startVitaMode
                )
            }
            ShellItem(
                icon = Icons.Rounded.SettingsEthernet,
                label = stringResource(R.string.nav_setup),
                selected = selected == PrimaryDestination.Setup,
                onClick = navigateSetup
            )
            ShellItem(
                icon = Icons.Rounded.Search,
                label = stringResource(R.string.nav_catalog),
                selected = selected == PrimaryDestination.Search,
                onClick = navigateSearch
            )
            if (navigateHub != null) {
                ShellItem(
                    icon = Icons.Rounded.Newspaper,
                    label = stringResource(R.string.hub_title),
                    selected = selected == PrimaryDestination.Hub,
                    onClick = navigateHub
                )
            }
            ShellItem(
                icon = Icons.Rounded.EmojiEvents,
                label = stringResource(R.string.nav_achievements),
                selected = selected == PrimaryDestination.Achievements,
                onClick = navigateAchievements
            )
            ShellItem(
                icon = Icons.Rounded.AccountCircle,
                label = stringResource(R.string.nav_profile),
                selected = selected == PrimaryDestination.Profile,
                onClick = navigateProfile
            )
            ShellItem(
                icon = Icons.Rounded.Forum,
                label = stringResource(R.string.discord_title),
                selected = selected == PrimaryDestination.Discord,
                onClick = navigateDiscord
            )

            if (hasSetupActions) {
                HorizontalDivider(
                    thickness = 1.dp,
                    color = MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.45f)
                )
                DrawerSectionTitle(stringResource(R.string.shell_setup_section))
                if (installFirmware != null) {
                    ShellAction(
                        icon = Icons.Rounded.SystemUpdateAlt,
                        label = stringResource(R.string.shell_install_firmware),
                        onClick = installFirmware
                    )
                }
                if (installContent != null) {
                    ShellAction(
                        icon = Icons.Rounded.Inventory2,
                        label = stringResource(R.string.shell_install_content),
                        onClick = installContent
                    )
                }
            }

            if (hasLibraryActions) {
                HorizontalDivider(
                    thickness = 1.dp,
                    color = MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.45f)
                )
                DrawerSectionTitle(stringResource(R.string.shell_library_section))
                ShellAction(
                    icon = Icons.Rounded.Refresh,
                    label = stringResource(R.string.library_refresh),
                    onClick = refreshLibrary
                )
            }

            if (hasToolsActions) {
                HorizontalDivider(
                    thickness = 1.dp,
                    color = MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.45f)
                )
                DrawerSectionTitle(stringResource(R.string.shell_tools_section))
                ShellItem(
                    icon = Icons.Rounded.Tune,
                    label = stringResource(R.string.nav_game_manager),
                    selected = selected == PrimaryDestination.GameManager,
                    onClick = navigateGameManager
                )
                ShellItem(
                    icon = Icons.Rounded.QueryStats,
                    label = stringResource(R.string.nav_play_time),
                    selected = selected == PrimaryDestination.PlayTime,
                    onClick = navigatePlayTime
                )
                ShellItem(
                    icon = Icons.Rounded.Save,
                    label = stringResource(R.string.nav_save_manager),
                    selected = selected == PrimaryDestination.SaveData,
                    onClick = navigateSaveData
                )
                ShellItem(
                    icon = Icons.Rounded.History,
                    label = stringResource(R.string.nav_save_states),
                    selected = selected == PrimaryDestination.SaveStates,
                    onClick = navigateSaveStates
                )
                if (CHEATS_ENABLED) {
                    ShellItem(
                        icon = Icons.Rounded.AutoFixHigh,
                        label = stringResource(R.string.nav_cheat_manager),
                        selected = selected == PrimaryDestination.CheatManager,
                        onClick = navigateCheatManager
                    )
                }
                if (navigateTranslations != null) {
                    ShellItem(
                        icon = Icons.Rounded.Translate,
                        label = stringResource(R.string.translations_title),
                        selected = selected == PrimaryDestination.Translations,
                        onClick = navigateTranslations
                    )
                }
            }

            HorizontalDivider(
                thickness = 1.dp,
                color = MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.45f)
            )
            DrawerSectionTitle(stringResource(R.string.shell_app_section))
            ShellItem(
                icon = Icons.Rounded.Settings,
                label = stringResource(R.string.nav_settings),
                selected = selected == PrimaryDestination.Settings,
                onClick = navigateSettings
            )
            if (navigateProjects != null) {
                ShellItem(
                    icon = Icons.Rounded.Apps,
                    label = stringResource(R.string.projects_title),
                    selected = selected == PrimaryDestination.Projects,
                    onClick = navigateProjects
                )
            }
            ShellItem(
                icon = Icons.Rounded.Feedback,
                label = stringResource(R.string.feedback_title),
                selected = selected == PrimaryDestination.Feedback,
                onClick = navigateFeedback
            )
        }
    }

    CompositionLocalProvider(
        LocalDrawerVisualStyle provides drawerVisualStyle,
        LocalBringIntoViewSpec provides drawerBringIntoView
    ) {
        if (wrapInSurface) {
            Surface(
                // Beside the page, so only sideways: up and down from the page must not end up here.
                modifier = Modifier
                    .fillMaxHeight()
                    .focusProperties {
                        onEnter = {
                            if (requestedFocusDirection == FocusDirection.Up || requestedFocusDirection == FocusDirection.Down) {
                                cancelFocusChange()
                            }
                        }
                    }
                    .focusGroup(),
                shape = when (drawerVisualStyle) {
                    DrawerVisualStyle.COMPACT -> neonShape(14.dp)
                    DrawerVisualStyle.GLASS -> neonShape(36.dp)
                    DrawerVisualStyle.CONSOLE -> neonShape(8.dp)
                    DrawerVisualStyle.CLASSIC -> neonShape(30.dp)
                },
                color = when (drawerVisualStyle) {
                    DrawerVisualStyle.GLASS -> MaterialTheme.colorScheme.surface.copy(alpha = 0.86f)
                    DrawerVisualStyle.CONSOLE -> MaterialTheme.colorScheme.surfaceContainerLowest
                    else -> MaterialTheme.colorScheme.surface
                },
                tonalElevation = if (drawerVisualStyle == DrawerVisualStyle.COMPACT) 0.dp else 2.dp
            ) {
                content()
            }
        } else {
            content()
        }
    }
}



/** An action row in the drawer: the same row as a destination, so every entry has one look. */
@Composable
private fun ShellAction(
    modifier: Modifier = Modifier,
    icon: ImageVector,
    label: String,
    destructive: Boolean = false,
    onClick: () -> Unit
) {
    ShellItem(modifier = modifier, icon = icon, label = label, selected = false, destructive = destructive, onClick = onClick)
}

/** A section heading in the drawer; one style for every section. */
@Composable
private fun DrawerSectionTitle(text: String) {
    Text(
        text = text,
        style = MaterialTheme.typography.labelLarge,
        color = MaterialTheme.colorScheme.onSurfaceVariant,
        modifier = Modifier.padding(horizontal = 4.dp)
    )
}

@Composable
private fun ShellItem(
    modifier: Modifier = Modifier,
    icon: ImageVector,
    label: String,
    selected: Boolean,
    destructive: Boolean = false,
    onClick: () -> Unit
) {
    val style = LocalDrawerVisualStyle.current
    val shape = when (style) {
        DrawerVisualStyle.COMPACT -> neonShape(9.dp)
        DrawerVisualStyle.GLASS -> neonShape(22.dp)
        DrawerVisualStyle.CONSOLE -> neonShape(6.dp)
        DrawerVisualStyle.CLASSIC -> neonShape(18.dp)
    }
    val interactionSource = remember { MutableInteractionSource() }
    val isFocused by interactionSource.collectIsFocusedAsState()
    val border = if (isFocused) {
        BorderStroke(2.dp, MaterialTheme.colorScheme.primary.copy(alpha = 0.95f))
    } else {
        BorderStroke(1.dp, MaterialTheme.colorScheme.onSurface.copy(alpha = 0.05f))
    }
    Surface(
        modifier = modifier
            .fillMaxWidth()
            .activateDrawerItemOnGamepad(onClick)
            .clickable(
                interactionSource = interactionSource,
                indication = null,
                onClick = onClick
            )
            .focusable(interactionSource = interactionSource),
        shape = shape,
        color = when {
            selected && style == DrawerVisualStyle.CONSOLE -> MaterialTheme.colorScheme.primaryContainer
            selected -> MaterialTheme.colorScheme.primary.copy(alpha = if (style == DrawerVisualStyle.GLASS) 0.22f else 0.16f)
            style == DrawerVisualStyle.COMPACT -> MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.06f)
            style == DrawerVisualStyle.GLASS -> MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.26f)
            style == DrawerVisualStyle.CONSOLE -> MaterialTheme.colorScheme.surfaceContainerHigh
            else -> MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.18f)
        },
        border = border
    ) {
        Row(
            modifier = Modifier
                .clip(shape)
                .padding(
                    horizontal = if (style == DrawerVisualStyle.COMPACT) 12.dp else 16.dp,
                    vertical = when (style) {
                        DrawerVisualStyle.COMPACT -> 10.dp
                        DrawerVisualStyle.CONSOLE -> 16.dp
                        else -> 12.dp
                    }
                ),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Icon(
                imageVector = icon,
                contentDescription = null,
                tint = when {
                    destructive -> MaterialTheme.colorScheme.error
                    selected -> MaterialTheme.colorScheme.primary
                    else -> MaterialTheme.colorScheme.onSurfaceVariant
                },
                modifier = Modifier.size(if (style == DrawerVisualStyle.CONSOLE) 22.dp else 20.dp)
            )
            Text(
                text = label,
                style = when (style) {
                    DrawerVisualStyle.COMPACT -> MaterialTheme.typography.labelLarge
                    DrawerVisualStyle.CONSOLE -> MaterialTheme.typography.titleMedium
                    else -> MaterialTheme.typography.titleSmall
                },
                color = when {
                    destructive -> MaterialTheme.colorScheme.error
                    selected -> MaterialTheme.colorScheme.primary
                    else -> MaterialTheme.colorScheme.onSurface
                },
                maxLines = 2,
                overflow = TextOverflow.Ellipsis,
                modifier = Modifier
                    .weight(1f)
                    .padding(start = 12.dp)
            )
        }
    }
}

private fun Modifier.activateDrawerItemOnGamepad(onClick: () -> Unit): Modifier {
    return onPreviewKeyEvent { keyEvent ->
        val nativeEvent = keyEvent.nativeKeyEvent
        if (nativeEvent.action != AndroidKeyEvent.ACTION_DOWN || nativeEvent.repeatCount != 0) {
            return@onPreviewKeyEvent false
        }
        when (nativeEvent.keyCode) {
            AndroidKeyEvent.KEYCODE_BUTTON_A,
            AndroidKeyEvent.KEYCODE_BUTTON_1,
            AndroidKeyEvent.KEYCODE_DPAD_CENTER,
            AndroidKeyEvent.KEYCODE_ENTER,
            AndroidKeyEvent.KEYCODE_NUMPAD_ENTER -> {
                onClick()
                true
            }
            else -> false
        }
    }
}

/** Brings a focused row into view [margin] px clear of the edge, instead of flush against it. */
@OptIn(ExperimentalFoundationApi::class)
private class MarginBringIntoViewSpec(private val margin: Float) : BringIntoViewSpec {
    override fun calculateScrollDistance(offset: Float, size: Float, containerSize: Float): Float {
        val start = offset - margin
        val end = offset + size + margin
        return when {
            start >= 0f && end <= containerSize -> 0f
            // Taller than the window with its margins: line up its top.
            end - start > containerSize -> start
            start < 0f -> start
            else -> end - containerSize
        }
    }
}
