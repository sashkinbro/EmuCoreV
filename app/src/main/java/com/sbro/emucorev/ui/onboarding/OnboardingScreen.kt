// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

@file:OptIn(androidx.compose.foundation.layout.ExperimentalLayoutApi::class)

package com.sbro.emucorev.ui.onboarding

import com.sbro.emucorev.core.motionPageFling
import com.sbro.emucorev.core.AppMotion
import com.sbro.emucorev.core.TvUiMetrics
import androidx.compose.material.icons.rounded.CheckCircle
import androidx.compose.material.icons.rounded.PhoneAndroid
import androidx.compose.material.icons.rounded.SdStorage
import androidx.compose.foundation.interaction.MutableInteractionSource
import com.sbro.emucorev.core.LocalTvUiEnvironment
import com.sbro.emucorev.ui.common.gamepadFocusableCard
import com.sbro.emucorev.ui.common.SettingsStyledDialog
import com.sbro.emucorev.ui.common.controllerFocus
import com.sbro.emucorev.ui.theme.neon.neonButtonShape
import com.sbro.emucorev.ui.theme.neon.neonChipShape
import android.widget.Toast
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.core.RepeatMode
import androidx.compose.animation.core.animateFloat
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.infiniteRepeatable
import androidx.compose.animation.core.rememberInfiniteTransition
import androidx.compose.animation.core.tween
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.scaleIn
import androidx.compose.animation.scaleOut
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsIgnoringVisibility
import androidx.compose.foundation.layout.union
import androidx.compose.foundation.layout.displayCutout
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.layout.WindowInsetsSides
import androidx.compose.foundation.layout.asPaddingValues
import androidx.compose.foundation.layout.navigationBars
import androidx.compose.foundation.layout.only
import com.sbro.emucorev.ui.common.fadingVerticalScroll
import androidx.compose.foundation.pager.HorizontalPager
import androidx.compose.foundation.pager.rememberPagerState
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import com.sbro.emucorev.ui.theme.neon.neonShape

import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.rounded.ArrowBack
import androidx.compose.material.icons.automirrored.rounded.ArrowForward
import androidx.compose.material.icons.rounded.CloudDownload
import androidx.compose.material.icons.rounded.Info
import androidx.compose.material.icons.rounded.Memory
import androidx.compose.material.icons.rounded.SystemUpdateAlt
import com.sbro.emucorev.ui.theme.style.Button
import androidx.compose.material3.ButtonDefaults
import com.sbro.emucorev.ui.theme.style.CircularProgressIndicator
import com.sbro.emucorev.ui.theme.style.FilterChip
import androidx.compose.material3.FilterChipDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import com.sbro.emucorev.ui.theme.style.LinearProgressIndicator
import com.sbro.emucorev.ui.theme.style.OutlinedButton
import com.sbro.emucorev.ui.theme.style.Surface
import androidx.compose.material3.Text
import com.sbro.emucorev.ui.theme.style.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.sbro.emucorev.ui.common.AppDialog as Dialog
import androidx.compose.ui.window.DialogProperties
import androidx.lifecycle.viewmodel.compose.viewModel
import com.sbro.emucorev.R
import com.sbro.emucorev.core.FirmwareInstallPreflight
import com.sbro.emucorev.core.FirmwareKind
import com.sbro.emucorev.core.FirmwareSources
import com.sbro.emucorev.core.VitaStorageLocation
import com.sbro.emucorev.ui.common.rememberDebouncedClick
import com.sbro.emucorev.ui.pro.ProBenefitCards
import com.sbro.emucorev.ui.pro.ProPurchasePanel
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

// Onboarding is a full-screen flow: wider side margins than list screens so cards and the Back/Next buttons never touch the
// screen edges, and nav buttons hug their label (the stock 24 dp content padding made them much wider than the text).
private val OnboardingHorizontalPadding = 20.dp
private val OnboardingNavButtonPadding = PaddingValues(start = 14.dp, top = 8.dp, end = 14.dp, bottom = 8.dp)

@Composable
fun OnboardingScreen(
    onComplete: () -> Unit,
    firmwareInstalled: Boolean,
    firmwareUpdateInstalled: Boolean,
    onInstallFirmware: () -> Unit,
    onInstallFirmwareUpdate: () -> Unit,
    firmwareDownloadViewModel: FirmwareDownloadViewModel = viewModel(),
    viewModel: OnboardingViewModel = viewModel()
) {
    val context = LocalContext.current
    val uiState by viewModel.uiState.collectAsState()
    val downloadState by firmwareDownloadViewModel.state.collectAsState()
    val pagerState = rememberPagerState(pageCount = { uiState.totalPages })
    val scope = rememberCoroutineScope()
    var isCompleting by remember { mutableStateOf(false) }
    val folderPickerFailedMessage = stringResource(R.string.folder_picker_failed)

    val television = LocalTvUiEnvironment.current.enabled
    LaunchedEffect(uiState.currentPage) {
        if (!television && pagerState.currentPage != uiState.currentPage) {
            pagerState.animateScrollToPage(uiState.currentPage)
        }
    }
    LaunchedEffect(pagerState.currentPage) {
        if (!television && pagerState.currentPage != uiState.currentPage) {
            viewModel.setCurrentPage(pagerState.currentPage)
        }
    }
    LaunchedEffect(uiState.storageErrorMessage) {
        if (uiState.storageErrorMessage != null) {
            Toast.makeText(context, folderPickerFailedMessage, Toast.LENGTH_SHORT).show()
            viewModel.consumeStorageError()
        }
    }

    val installFirmwareClick = rememberDebouncedClick(onClick = onInstallFirmware)
    val installFirmwareUpdateClick = rememberDebouncedClick(onClick = onInstallFirmwareUpdate)
    val goToPage: (Int) -> Unit = { page ->
        val targetPage = page.coerceIn(0, uiState.totalPages - 1)
        scope.launch {
            pagerState.animateScrollToPage(targetPage)
            viewModel.setCurrentPage(targetPage)
        }
    }
    val backClick = { goToPage(pagerState.currentPage - 1) }
    val nextClick = { goToPage(pagerState.currentPage + 1) }
    val canComplete = uiState.canContinue &&
        firmwareInstalled &&
        firmwareUpdateInstalled &&
        !uiState.storageChangeInProgress
    val completeClick = rememberDebouncedClick {
        if (isCompleting || !canComplete) return@rememberDebouncedClick
        isCompleting = true
        scope.launch {
            delay((280 * AppMotion.scaleFactor).toLong())
            viewModel.completeOnboarding()
            onComplete()
        }
    }

    val contentAlpha by animateFloatAsState(
        targetValue = if (isCompleting) 0.34f else 1f,
        animationSpec = tween(280),
        label = "onboarding-content-alpha"
    )
    val contentOffset by animateFloatAsState(
        targetValue = if (isCompleting) -32f else 0f,
        animationSpec = tween(320),
        label = "onboarding-content-offset"
    )

    val backgroundMotion = rememberInfiniteTransition(label = "onboarding-background-motion")
    val isDarkTheme = MaterialTheme.colorScheme.background.luminance() < 0.5f
    val orbOneOffsetX by backgroundMotion.animateFloat(
        initialValue = -18f,
        targetValue = 42f,
        animationSpec = infiniteRepeatable(animation = tween(AppMotion.loopMillis(5200)), repeatMode = RepeatMode.Reverse),
        label = "orb-one-offset-x"
    )
    val orbOneOffsetY by backgroundMotion.animateFloat(
        initialValue = -12f,
        targetValue = 34f,
        animationSpec = infiniteRepeatable(animation = tween(AppMotion.loopMillis(6100)), repeatMode = RepeatMode.Reverse),
        label = "orb-one-offset-y"
    )
    val orbTwoOffsetX by backgroundMotion.animateFloat(
        initialValue = 20f,
        targetValue = -56f,
        animationSpec = infiniteRepeatable(animation = tween(AppMotion.loopMillis(6800)), repeatMode = RepeatMode.Reverse),
        label = "orb-two-offset-x"
    )
    val orbTwoOffsetY by backgroundMotion.animateFloat(
        initialValue = 0f,
        targetValue = 58f,
        animationSpec = infiniteRepeatable(animation = tween(AppMotion.loopMillis(5600)), repeatMode = RepeatMode.Reverse),
        label = "orb-two-offset-y"
    )

    val pageContent: @Composable (Int) -> Unit = { page ->
        when (page) {
            0 -> OnboardingHero(
                scene = OnboardingScene.Vita,
                title = stringResource(R.string.onboarding_page_1_title),
                subtitle = stringResource(R.string.onboarding_page_1_body)
            )
            1 -> OnboardingHero(
                scene = OnboardingScene.Games,
                title = stringResource(R.string.onboarding_page_2_title),
                subtitle = stringResource(R.string.onboarding_page_2_body)
            )
            2 -> OnboardingHero(
                scene = OnboardingScene.Catalog,
                title = stringResource(R.string.onboarding_page_3_title),
                subtitle = stringResource(R.string.onboarding_page_3_body)
            )
            3 -> OnboardingProContent()
            else -> OnboardingSetupContent(
                storagePath = uiState.storagePath,
                storageLocations = uiState.storageLocations,
                storageChangeInProgress = uiState.storageChangeInProgress,
                selectStorageLocation = viewModel::selectStorageLocation,
                firmwareInstalled = firmwareInstalled,
                firmwareUpdateInstalled = firmwareUpdateInstalled,
                installFirmware = installFirmwareClick,
                installFirmwareUpdate = installFirmwareUpdateClick,
                downloadState = downloadState,
                startFirmwareDownload = firmwareDownloadViewModel::start,
                cancelFirmwareDownload = firmwareDownloadViewModel::cancel
            )
        }
    }
    val navigation: @Composable (Modifier) -> Unit = { navigationModifier ->
        Column(
            modifier = navigationModifier,
            horizontalAlignment = Alignment.CenterHorizontally
        ) {
            OnboardingIndicator(
                currentPage = pagerState.currentPage,
                totalPages = uiState.totalPages
            )
            Spacer(modifier = Modifier.height(24.dp))
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                Box(modifier = Modifier.weight(1f), contentAlignment = Alignment.CenterStart) {
                    if (pagerState.currentPage > 0) {
                        OutlinedButton(
                            onClick = backClick,
                            shape = neonShape(12.dp),
                            contentPadding = OnboardingNavButtonPadding
                        ) {
                            Icon(Icons.AutoMirrored.Rounded.ArrowBack, contentDescription = null, modifier = Modifier.size(18.dp))
                            Spacer(modifier = Modifier.width(6.dp))
                            Text(stringResource(R.string.onboarding_back))
                        }
                    }
                }
                Spacer(modifier = Modifier.width(12.dp))
                // No weight: the button takes the width its label needs, so a long one is never squeezed.
                Box(contentAlignment = Alignment.CenterEnd) {
                    if (pagerState.currentPage < uiState.totalPages - 1) {
                        Button(
                            onClick = nextClick,
                            shape = neonShape(12.dp),
                            contentPadding = OnboardingNavButtonPadding
                        ) {
                            Text(stringResource(R.string.onboarding_next))
                            Spacer(modifier = Modifier.width(6.dp))
                            Icon(Icons.AutoMirrored.Rounded.ArrowForward, contentDescription = null, modifier = Modifier.size(18.dp))
                        }
                    } else {
                        Button(
                            onClick = completeClick,
                            enabled = canComplete,
                            shape = neonShape(12.dp),
                            contentPadding = OnboardingNavButtonPadding
                        ) {
                            Text(stringResource(R.string.onboarding_get_started))
                            Spacer(modifier = Modifier.width(6.dp))
                            Icon(Icons.AutoMirrored.Rounded.ArrowForward, contentDescription = null, modifier = Modifier.size(18.dp))
                        }
                    }
                }
            }
        }
    }
    // A phone on its side: the picture gets the left half at full height, like in EmuCoreX, and the text and the
    // buttons the right one. Tablets have room for one tall column, so they keep it.
    val configuration = LocalConfiguration.current
    val phoneLandscape = configuration.smallestScreenWidthDp < TabletSmallestWidthDp &&
        configuration.screenWidthDp > configuration.screenHeightDp

    Box(
        modifier = Modifier
            .fillMaxSize()
            .background(
                Brush.verticalGradient(
                    colors = listOf(
                        MaterialTheme.colorScheme.primaryContainer.copy(alpha = if (isDarkTheme) 0.58f else 0.72f),
                        MaterialTheme.colorScheme.background,
                        MaterialTheme.colorScheme.surfaceVariant.copy(alpha = if (isDarkTheme) 0.70f else 0.88f)
                    )
                )
            )
    ) {
        Box(
            modifier = Modifier
                .padding(start = 28.dp)
                .size(180.dp)
                .graphicsLayer {
                    translationX = orbOneOffsetX
                    translationY = orbOneOffsetY
                }
                .clip(CircleShape)
                .background(MaterialTheme.colorScheme.primary.copy(alpha = if (isDarkTheme) 0.13f else 0.10f))
        )
        Box(
            modifier = Modifier
                .align(Alignment.TopEnd)
                .padding(top = 96.dp, end = 20.dp)
                .size(140.dp)
                .graphicsLayer {
                    translationX = orbTwoOffsetX
                    translationY = orbTwoOffsetY
                }
                .clip(CircleShape)
                .background(MaterialTheme.colorScheme.tertiary.copy(alpha = if (isDarkTheme) 0.12f else 0.10f))
        )

        Box(
            modifier = Modifier
                .fillMaxSize()
                .imePadding()
                .graphicsLayer {
                    alpha = contentAlpha
                    translationY = contentOffset
                }
        ) {
            if (television) {
                TvOnboarding(
                    uiState = TvOnboardingState(
                        page = uiState.currentPage,
                        totalPages = uiState.totalPages,
                        canComplete = canComplete && !isCompleting,
                        storageLocations = uiState.storageLocations,
                        storageChanging = uiState.storageChangeInProgress,
                        firmwareInstalled = firmwareInstalled,
                        fontsInstalled = firmwareUpdateInstalled,
                        download = downloadState
                    ),
                    actions = TvOnboardingActions(
                        onPage = viewModel::setCurrentPage,
                        onFinish = completeClick,
                        onChooseFirmware = installFirmwareClick,
                        onDownload = firmwareDownloadViewModel::start,
                        onCancelDownload = firmwareDownloadViewModel::cancel,
                        onStorage = viewModel::selectStorageLocation
                    ),
                    modifier = Modifier.fillMaxSize().padding(
                        horizontal = TvUiMetrics.safeHorizontalDp(configuration.screenWidthDp).dp,
                        vertical = TvUiMetrics.safeVerticalDp(configuration.screenHeightDp).dp
                    )
                )
            } else if (phoneLandscape) {
                Box(
                    modifier = Modifier
                        .fillMaxSize()
                        .windowInsetsPadding(WindowInsets.navigationBars.union(WindowInsets.displayCutout).only(WindowInsetsSides.Horizontal))
                ) {
                    HorizontalPager(state = pagerState, flingBehavior = motionPageFling(pagerState), modifier = Modifier.fillMaxSize()) { page ->
                        val scene = when (page) {
                            0 -> OnboardingScene.Vita
                            1 -> OnboardingScene.Games
                            2 -> OnboardingScene.Catalog
                            ProPage -> OnboardingScene.Pro
                            else -> null
                        }
                        if (scene == null) {
                            Column(
                                modifier = Modifier
                                    .fillMaxSize()
                                    .navigationBarsPadding()
                                    .padding(bottom = LandscapeNavigationHeight)
                                    .fadingVerticalScroll(rememberScrollState(), edgeAlpha = 0f)
                                    .windowInsetsPadding(WindowInsets.statusBarsIgnoringVisibility)
                                    .padding(start = OnboardingHorizontalPadding, end = OnboardingHorizontalPadding, top = 12.dp, bottom = 16.dp),
                                horizontalAlignment = Alignment.CenterHorizontally
                            ) {
                                pageContent(page)
                            }
                        } else {
                            Row(
                                modifier = Modifier.fillMaxSize(),
                                horizontalArrangement = Arrangement.spacedBy(24.dp)
                            ) {
                                OnboardingLandscapePicture(
                                    scene = scene,
                                    title = if (page == ProPage) stringResource(R.string.onboarding_pro_title) else null,
                                    modifier = Modifier
                                        .weight(1.25f)
                                        .fillMaxSize()
                                        .padding(start = 24.dp)
                                )
                                Column(
                                    modifier = Modifier
                                        .weight(1f)
                                        .fillMaxSize()
                                        .navigationBarsPadding()
                                        .padding(bottom = LandscapeNavigationHeight)
                                        .fadingVerticalScroll(rememberScrollState(), edgeAlpha = 0f)
                                        .padding(horizontal = 24.dp),
                                    horizontalAlignment = Alignment.CenterHorizontally,
                                    verticalArrangement = Arrangement.Center
                                ) {
                                    if (page == ProPage) {
                                        ProPurchasePanel(
                                            modifier = Modifier.padding(vertical = 16.dp),
                                            showFeatures = false,
                                            compact = true,
                                            source = "onboarding"
                                        )
                                    } else {
                                        OnboardingLandscapeText(
                                            title = stringResource(
                                                when (page) {
                                                    0 -> R.string.onboarding_page_1_title
                                                    1 -> R.string.onboarding_page_2_title
                                                    else -> R.string.onboarding_page_3_title
                                                }
                                            ),
                                            text = stringResource(
                                                when (page) {
                                                    0 -> R.string.onboarding_page_1_body
                                                    1 -> R.string.onboarding_page_2_body
                                                    else -> R.string.onboarding_page_3_body
                                                }
                                            )
                                        )
                                    }
                                }
                            }
                        }
                    }
                    Row(
                        modifier = Modifier
                            .align(Alignment.BottomCenter)
                            .fillMaxWidth()
                            .navigationBarsPadding(),
                        horizontalArrangement = Arrangement.spacedBy(24.dp)
                    ) {
                        Spacer(modifier = Modifier.weight(1.25f))
                        navigation(
                            Modifier
                                .weight(1f)
                                .padding(start = 24.dp, end = 24.dp, bottom = 16.dp)
                        )
                    }
                }
            } else {
                // Pages take the space above the navigation, so long pages (setup) scroll and fade out
                // above the buttons instead of sliding underneath them.
                Column(modifier = Modifier.fillMaxSize()) {
                    HorizontalPager(
                        state = pagerState,
                        flingBehavior = motionPageFling(pagerState),
                        modifier = Modifier
                            .fillMaxWidth()
                            .weight(1f)
                    ) { page ->
                        val isSetupPage = page == uiState.totalPages - 1
                        val isPhone = LocalConfiguration.current.smallestScreenWidthDp < TabletSmallestWidthDp
                        Column(
                            modifier = Modifier
                                .fillMaxSize()
                                // The Pro page does not scroll: its picture gives way instead, so the buy button is
                                // always on screen. Everyone else scrolls when it is longer than the screen.
                                .then(if (page == ProPage && isPhone) Modifier else Modifier.fadingVerticalScroll(rememberScrollState(), edgeAlpha = 0f))
                                .windowInsetsPadding(WindowInsets.statusBarsIgnoringVisibility)
                                .windowInsetsPadding(WindowInsets.navigationBars.only(WindowInsetsSides.Horizontal))
                                .padding(
                                    start = OnboardingHorizontalPadding,
                                    end = OnboardingHorizontalPadding,
                                    top = when {
                                        isSetupPage -> 12.dp
                                        LocalConfiguration.current.screenHeightDp < CompactHeroHeightDp -> 16.dp
                                        page == ProPage && isPhone -> 24.dp
                                        else -> 48.dp
                                    },
                                    bottom = 16.dp
                                ),
                            verticalArrangement = if (isSetupPage) Arrangement.Top else Arrangement.Center,
                            horizontalAlignment = Alignment.CenterHorizontally
                        ) {
                            pageContent(page)
                        }
                    }

                    navigation(
                        Modifier
                            .fillMaxWidth()
                            .navigationBarsPadding()
                            .padding(horizontal = OnboardingHorizontalPadding, vertical = 20.dp)
                    )
                }
            }
        }

        AnimatedVisibility(
            visible = isCompleting,
            modifier = Modifier.align(Alignment.Center),
            enter = fadeIn(tween(180)) + scaleIn(initialScale = 0.96f, animationSpec = tween(220)),
            exit = fadeOut(tween(120)) + scaleOut(targetScale = 1.02f, animationSpec = tween(120))
        ) {
            Surface(
                shape = neonShape(28.dp),
                color = MaterialTheme.colorScheme.surface.copy(alpha = 0.96f),
                tonalElevation = 12.dp
            ) {
                Row(
                    modifier = Modifier.padding(horizontal = 22.dp, vertical = 18.dp),
                    horizontalArrangement = Arrangement.spacedBy(14.dp),
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    CircularProgressIndicator(
                        modifier = Modifier.size(22.dp),
                        strokeWidth = 2.5.dp
                    )
                    Text(
                        text = stringResource(R.string.onboarding_get_started),
                        style = MaterialTheme.typography.titleMedium,
                        color = MaterialTheme.colorScheme.onSurface
                    )
                }
            }
        }
    }
}

/** The Pro page's index in the pager. */
private const val ProPage = 3

/** From this smallest width on, a device is a tablet: it keeps the full Pro page (benefit cards, scrolling). */
private const val TabletSmallestWidthDp = 600

/** The Pro page on a tablet: the picture, the texts, the benefit cards and the purchase panel. */
@Composable
private fun OnboardingProContentTablet() {
    Column(
        modifier = Modifier.fillMaxWidth(),
        horizontalAlignment = Alignment.CenterHorizontally,
        verticalArrangement = Arrangement.spacedBy(14.dp)
    ) {
        OnboardingSceneCard(scene = OnboardingScene.Pro, modifier = Modifier.fillMaxWidth())
        Text(
            text = stringResource(R.string.onboarding_pro_title),
            style = MaterialTheme.typography.headlineLarge.copy(fontWeight = FontWeight.Bold),
            textAlign = TextAlign.Center
        )
        Text(
            text = stringResource(R.string.onboarding_pro_subtitle),
            style = MaterialTheme.typography.bodyLarge,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            textAlign = TextAlign.Center
        )
        // At least the old 640dp column on a phone (landscape included); on a tablet it follows the picture.
        val proWidth = maxOf(640.dp, onboardingContentMaxWidth())
        ProBenefitCards(modifier = Modifier.widthIn(max = proWidth))
        ProPurchasePanel(
            modifier = Modifier.widthIn(max = proWidth),
            showFeatures = false,
            source = "onboarding"
        )
    }
}

/**
 * The Pro page on a phone: a picture, the title and a short offer with the buy button. It never scrolls, because
 * many people do not scroll, and the button is the point of the page: the picture takes whatever height the title
 * and the offer leave over (a phone in landscape shows them side by side, see OnboardingScreen). The benefit cards
 * that used to sit between them are on the Pro screen in Settings.
 */
@Composable
private fun OnboardingProContent() {
    val configuration = LocalConfiguration.current
    if (configuration.smallestScreenWidthDp >= TabletSmallestWidthDp) {
        OnboardingProContentTablet()
        return
    }
    // At least the old 640dp column on a phone; on a tablet it follows the picture.
    val proWidth = maxOf(640.dp, onboardingContentMaxWidth())
    val title: @Composable () -> Unit = {
        Text(
            text = stringResource(R.string.onboarding_pro_title),
            style = MaterialTheme.typography.headlineMedium.copy(fontWeight = FontWeight.Bold),
            textAlign = TextAlign.Center
        )
    }
    Column(
        modifier = Modifier.fillMaxSize(),
        horizontalAlignment = Alignment.CenterHorizontally,
        verticalArrangement = Arrangement.spacedBy(14.dp, Alignment.CenterVertically)
    ) {
        // Not filling: the picture takes only the height it needs, so the whole page stays centred.
        OnboardingProPicture(modifier = Modifier.weight(1f, fill = false))
        title()
        ProPurchasePanel(
            modifier = Modifier.widthIn(max = proWidth),
            showFeatures = false,
            compact = true,
            source = "onboarding"
        )
    }
}

/** The Pro picture at the width the height left over allows, and not at all when that is too little to read. */
@Composable
private fun OnboardingProPicture(modifier: Modifier = Modifier) {
    BoxWithConstraints(modifier = modifier.fillMaxWidth(), contentAlignment = Alignment.Center) {
        val width = minOf(maxWidth, maxHeight * 1.6f, onboardingContentMaxWidth())
        if (width >= 100.dp) {
            OnboardingSceneCard(scene = OnboardingScene.Pro, exactWidth = width)
        }
    }
}

/** Height of the page dots and the buttons at the bottom of a landscape page, with their padding. */
private val LandscapeNavigationHeight = 104.dp

/**
 * The left half of a landscape page: the animated picture centred on the screen, as large as the height allows
 * while leaving a band above and below it, with an optional title centred in the lower band.
 * The band is kept on every page, so the picture has the same size and spot on all of them.
 */
@Composable
private fun OnboardingLandscapePicture(scene: OnboardingScene, title: String?, modifier: Modifier = Modifier) {
    BoxWithConstraints(modifier = modifier, contentAlignment = Alignment.Center) {
        val band = 88.dp
        val pictureHeight = minOf(maxWidth / 1.6f, maxHeight - band * 2).coerceAtLeast(120.dp)
        OnboardingSceneCard(scene = scene, exactWidth = pictureHeight * 1.6f)
        if (title != null) {
            Box(
                modifier = Modifier
                    .align(Alignment.BottomCenter)
                    .fillMaxWidth()
                    .height((maxHeight - pictureHeight) / 2)
                    // The picture stays centred on the whole screen, the title keeps clear of the navigation buttons.
                    .padding(bottom = WindowInsets.navigationBars.asPaddingValues().calculateBottomPadding()),
                contentAlignment = Alignment.Center
            ) {
                Text(
                    text = title,
                    style = MaterialTheme.typography.headlineSmall.copy(fontWeight = FontWeight.Bold),
                    color = MaterialTheme.colorScheme.onBackground,
                    textAlign = TextAlign.Center,
                    maxLines = 2,
                    modifier = Modifier.padding(horizontal = 8.dp)
                )
            }
        }
    }
}

/** Title and text in the right half of a landscape page, beside its animated picture. */
@Composable
private fun OnboardingLandscapeText(title: String, text: String) {
    Column(horizontalAlignment = Alignment.CenterHorizontally, modifier = Modifier.fillMaxWidth().padding(top = 24.dp)) {
        Text(
            text = title,
            style = MaterialTheme.typography.headlineMedium.copy(fontWeight = FontWeight.Bold, letterSpacing = (-0.3).sp),
            color = MaterialTheme.colorScheme.onBackground,
            textAlign = TextAlign.Center
        )
        Spacer(modifier = Modifier.height(12.dp))
        Text(
            text = text,
            style = MaterialTheme.typography.bodyLarge.copy(lineHeight = 26.sp),
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            textAlign = TextAlign.Center
        )
    }
}

@Composable
private fun OnboardingHero(
    scene: OnboardingScene,
    title: String,
    subtitle: String
) {
    // A phone in landscape is too short for the full hero: the body text ended up below the fold.
    val compact = LocalConfiguration.current.screenHeightDp < CompactHeroHeightDp
    Column(
        horizontalAlignment = Alignment.CenterHorizontally,
        modifier = Modifier.widthIn(max = if (compact) 640.dp else onboardingContentMaxWidth())
    ) {
        OnboardingSceneCard(scene = scene, modifier = Modifier.fillMaxWidth())
        Spacer(modifier = Modifier.height(if (compact) 14.dp else 28.dp))
        Text(
            text = title,
            style = (if (compact) MaterialTheme.typography.headlineMedium else MaterialTheme.typography.displaySmall).copy(
                fontWeight = FontWeight.Bold,
                letterSpacing = (-0.5).sp
            ),
            color = MaterialTheme.colorScheme.onBackground,
            textAlign = TextAlign.Center
        )
        Spacer(modifier = Modifier.height(if (compact) 8.dp else 16.dp))
        Text(
            text = subtitle,
            style = MaterialTheme.typography.bodyLarge.copy(lineHeight = 24.sp),
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            textAlign = TextAlign.Center,
            modifier = Modifier.padding(horizontal = 8.dp)
        )
    }
}

/** Below this screen height (a phone in landscape) the onboarding hero uses its compact layout. */
private const val CompactHeroHeightDp = 480

@Composable
private fun OnboardingSetupContent(
    storagePath: String,
    storageLocations: List<VitaStorageLocation>,
    storageChangeInProgress: Boolean,
    selectStorageLocation: (String) -> Unit,
    firmwareInstalled: Boolean,
    firmwareUpdateInstalled: Boolean,
    installFirmware: () -> Unit,
    installFirmwareUpdate: () -> Unit,
    downloadState: FirmwareDownloadState,
    startFirmwareDownload: (FirmwareKind) -> Unit,
    cancelFirmwareDownload: () -> Unit
) {
    val isDownloading = downloadState.status == FirmwareDownloadStatus.Running
    val downloadButton = stringResource(R.string.onboarding_firmware_download)
    val cancelDownloadButton = stringResource(R.string.onboarding_firmware_cancel_download)
    var firmwareInfoVisible by rememberSaveable { mutableStateOf(false) }
    var storagePickerVisible by rememberSaveable { mutableStateOf(false) }

    val baseDownloadStatus = firmwareDownloadStatusText(FirmwareKind.Base, downloadState)
    val updateDownloadStatus = firmwareDownloadStatusText(FirmwareKind.Update, downloadState)
    val baseDownloadProgress = downloadState.progress.takeIf {
        downloadState.kind == FirmwareKind.Base && downloadState.status == FirmwareDownloadStatus.Running
    }
    val updateDownloadProgress = downloadState.progress.takeIf {
        downloadState.kind == FirmwareKind.Update && downloadState.status == FirmwareDownloadStatus.Running
    }

    LaunchedEffect(downloadState.status) {
        if (downloadState.status == FirmwareDownloadStatus.Completed) {
            firmwareInfoVisible = false
        }
    }

    Column(
        horizontalAlignment = Alignment.CenterHorizontally
    ) {
        Text(
            text = stringResource(R.string.onboarding_page_4_title),
            style = MaterialTheme.typography.headlineLarge.copy(
                fontWeight = FontWeight.Bold,
                letterSpacing = 0.sp
            ),
            color = MaterialTheme.colorScheme.onBackground,
            textAlign = TextAlign.Center
        )
        Spacer(modifier = Modifier.height(8.dp))
        Text(
            text = stringResource(R.string.onboarding_page_4_body),
            style = MaterialTheme.typography.bodyLarge.copy(lineHeight = 23.sp),
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            textAlign = TextAlign.Center,
            modifier = Modifier.padding(horizontal = 6.dp)
        )
        Spacer(modifier = Modifier.height(18.dp))

        SetupCard(
            icon = Icons.Rounded.Memory,
            title = stringResource(R.string.onboarding_storage_title),
            description = storagePath,
            status = if (storageChangeInProgress) {
                stringResource(R.string.settings_storage_migrating)
            } else {
                stringResource(R.string.onboarding_status_ready)
            },
            statusColor = if (storageChangeInProgress) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.tertiary,
            onClick = { storagePickerVisible = true }
        )
        if (storageLocations.size > 1) {
            Spacer(modifier = Modifier.height(8.dp))
            androidx.compose.foundation.layout.FlowRow(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(8.dp, Alignment.CenterHorizontally),
                verticalArrangement = Arrangement.spacedBy(8.dp)
            ) {
                storageLocations.forEachIndexed { index, location ->
                    OnboardingStorageChip(
                        location = location,
                        index = index,
                        enabled = !storageChangeInProgress,
                        onSelected = { selectStorageLocation(location.rootPath) }
                    )
                }
            }
            Spacer(modifier = Modifier.height(8.dp))
            Text(
                text = stringResource(R.string.settings_storage_change_note),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                textAlign = TextAlign.Center,
                modifier = Modifier.padding(horizontal = 8.dp)
            )
        }

        Spacer(modifier = Modifier.height(9.dp))

        SetupCard(
            icon = Icons.Rounded.Memory,
            title = stringResource(R.string.onboarding_firmware_title),
            description = stringResource(R.string.onboarding_firmware_desc),
            status = if (firmwareInstalled) {
                stringResource(R.string.onboarding_status_ready)
            } else {
                stringResource(R.string.onboarding_status_install_firmware)
            },
            statusColor = if (firmwareInstalled) MaterialTheme.colorScheme.tertiary else MaterialTheme.colorScheme.primary,
            onClick = {
                firmwareInfoVisible = false
                installFirmware()
            },
            secondaryActionLabel = if (firmwareInstalled) null else if (baseDownloadProgress != null) cancelDownloadButton else downloadButton,
            secondaryActionEnabled = (!isDownloading || downloadState.kind == FirmwareKind.Base) && !storageChangeInProgress,
            onSecondaryAction = {
                if (baseDownloadProgress != null) cancelFirmwareDownload() else startFirmwareDownload(FirmwareKind.Base)
            },
            onInfoClick = { firmwareInfoVisible = true },
            downloadProgress = baseDownloadProgress,
            downloadStatus = baseDownloadStatus
        )

        Spacer(modifier = Modifier.height(9.dp))

        SetupCard(
            icon = Icons.Rounded.SystemUpdateAlt,
            title = stringResource(R.string.onboarding_firmware_update_title),
            description = stringResource(R.string.onboarding_firmware_update_desc),
            status = if (firmwareUpdateInstalled) {
                stringResource(R.string.onboarding_status_ready)
            } else {
                stringResource(R.string.onboarding_status_install_firmware_update)
            },
            statusColor = if (firmwareUpdateInstalled) MaterialTheme.colorScheme.tertiary else MaterialTheme.colorScheme.primary,
            onClick = {
                firmwareInfoVisible = false
                installFirmwareUpdate()
            },
            secondaryActionLabel = if (firmwareUpdateInstalled) null else if (updateDownloadProgress != null) cancelDownloadButton else downloadButton,
            secondaryActionEnabled = (!isDownloading || downloadState.kind == FirmwareKind.Update) && !storageChangeInProgress,
            onSecondaryAction = {
                if (updateDownloadProgress != null) cancelFirmwareDownload() else startFirmwareDownload(FirmwareKind.Update)
            },
            onInfoClick = { firmwareInfoVisible = true },
            downloadProgress = updateDownloadProgress,
            downloadStatus = updateDownloadStatus
        )

        FirmwareDownloadInfoDialog(
            visible = firmwareInfoVisible,
            onDismiss = { firmwareInfoVisible = false }
        )
        OnboardingStorageDialog(
            visible = storagePickerVisible,
            storageLocations = storageLocations,
            enabled = !storageChangeInProgress,
            onSelected = { location ->
                if (!storageChangeInProgress) {
                    selectStorageLocation(location.rootPath)
                    storagePickerVisible = false
                }
            },
            onDismiss = { storagePickerVisible = false }
        )
    }
}

@Composable
private fun OnboardingStorageChip(
    location: VitaStorageLocation,
    index: Int,
    enabled: Boolean = true,
    onSelected: () -> Unit
) {
    FilterChip(
        shape = neonChipShape(),
        selected = location.selected,
        enabled = enabled,
        onClick = onSelected,
        colors = FilterChipDefaults.filterChipColors(
            containerColor = MaterialTheme.colorScheme.surfaceContainerHigh,
            labelColor = MaterialTheme.colorScheme.onSurface,
            selectedContainerColor = MaterialTheme.colorScheme.secondaryContainer,
            selectedLabelColor = MaterialTheme.colorScheme.onSecondaryContainer
        ),
        label = { Text(storageLocationLabel(location, index)) }
    )
}

@Composable
internal fun OnboardingStorageDialog(
    visible: Boolean,
    storageLocations: List<VitaStorageLocation>,
    enabled: Boolean,
    onSelected: (VitaStorageLocation) -> Unit,
    onDismiss: () -> Unit
) {
    if (!visible) return
    SettingsStyledDialog(
        title = stringResource(R.string.onboarding_storage_choose_title),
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
internal fun storageLocationLabel(location: VitaStorageLocation, index: Int): String = when {
    location.removable -> stringResource(R.string.settings_storage_location_sd)
    index == 0 -> stringResource(R.string.settings_storage_location_internal)
    else -> stringResource(R.string.settings_storage_location_external)
}

@Composable
internal fun firmwareDownloadStatusText(
    kind: FirmwareKind,
    state: FirmwareDownloadState
): String? {
    if (state.kind != kind) return null
    return when (state.status) {
        FirmwareDownloadStatus.Running -> {
            val percent = (state.progress * 100f).toInt().coerceIn(0, 100)
            stringResource(R.string.onboarding_firmware_downloading, percent)
        }

        FirmwareDownloadStatus.Failed -> when {
            state.storageFull -> stringResource(
                R.string.install_dialog_firmware_no_space,
                (FirmwareInstallPreflight.requiredBytes(FirmwareSources.forKind(kind).sizeBytes) / (1024L * 1024L)).toInt()
            )
            state.corruptDownload -> stringResource(R.string.onboarding_firmware_download_corrupt)
            else -> stringResource(R.string.onboarding_firmware_download_failed)
        }
        else -> null
    }
}

@Composable
private fun SetupCard(
    icon: ImageVector,
    title: String,
    description: String,
    status: String,
    statusColor: Color,
    onClick: () -> Unit,
    secondaryActionLabel: String? = null,
    secondaryActionEnabled: Boolean = true,
    onSecondaryAction: (() -> Unit)? = null,
    onInfoClick: (() -> Unit)? = null,
    downloadProgress: Float? = null,
    downloadStatus: String? = null
) {
    val isDarkTheme = MaterialTheme.colorScheme.background.luminance() < 0.5f
    Surface(
        modifier = (Modifier
            .fillMaxWidth()
            .padding(vertical = 4.dp)).controllerFocus(shape = neonShape(32.dp)),
        shape = neonShape(32.dp),
        color = MaterialTheme.colorScheme.surface.copy(alpha = 0.88f),
        tonalElevation = 2.dp,
        onClick = onClick,
        border = androidx.compose.foundation.BorderStroke(
            1.dp,
            MaterialTheme.colorScheme.outlineVariant.copy(alpha = if (isDarkTheme) 0.45f else 0.7f)
        )
    ) {
        Column(modifier = Modifier.padding(horizontal = 20.dp, vertical = 20.dp)) {
            Row(
                verticalAlignment = Alignment.Top,
                horizontalArrangement = Arrangement.spacedBy(16.dp)
            ) {
                Box(
                    modifier = Modifier
                        .size(52.dp)
                        .clip(neonShape(16.dp))
                        .background(MaterialTheme.colorScheme.primary.copy(alpha = 0.08f)),
                    contentAlignment = Alignment.Center
                ) {
                    Icon(
                        imageVector = icon,
                        contentDescription = null,
                        tint = MaterialTheme.colorScheme.primary,
                        modifier = Modifier.size(26.dp)
                    )
                }

                Column(modifier = Modifier.weight(1f)) {
                    Text(
                        text = title,
                        style = MaterialTheme.typography.titleMedium.copy(fontWeight = FontWeight.Bold),
                        color = MaterialTheme.colorScheme.onSurface,
                        maxLines = 2
                    )
                    Spacer(modifier = Modifier.height(1.dp))
                    Text(
                        text = description,
                        style = MaterialTheme.typography.bodyMedium.copy(lineHeight = 21.sp),
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        maxLines = 3,
                        overflow = TextOverflow.Ellipsis
                    )
                }
            }

            Spacer(modifier = Modifier.height(14.dp))
            if (secondaryActionLabel != null && onSecondaryAction != null) {
                Column(
                    modifier = Modifier.fillMaxWidth(),
                    verticalArrangement = Arrangement.spacedBy(8.dp)
                ) {
                    StatusPill(
                        status = status,
                        statusColor = statusColor,
                        modifier = Modifier.fillMaxWidth()
                    )

                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.SpaceBetween,
                        verticalAlignment = Alignment.CenterVertically
                    ) {
                        if (onInfoClick != null) {
                            FirmwareInfoButton(onClick = onInfoClick)
                        } else {
                            Spacer(modifier = Modifier.width(48.dp))
                        }
                        Button(
                            shape = neonButtonShape(),
                            onClick = onSecondaryAction,
                            enabled = secondaryActionEnabled,
                            modifier = Modifier.align(Alignment.CenterVertically),
                            colors = ButtonDefaults.buttonColors(
                                containerColor = MaterialTheme.colorScheme.primary,
                                contentColor = MaterialTheme.colorScheme.onPrimary
                            )
                        ) {
                            Icon(
                                imageVector = Icons.Rounded.CloudDownload,
                                contentDescription = null,
                                modifier = Modifier.size(18.dp)
                            )
                            Spacer(modifier = Modifier.width(6.dp))
                            Text(secondaryActionLabel)
                        }
                    }
                }
            } else {
                StatusPill(
                    status = status,
                    statusColor = statusColor
                )
            }

            if (downloadProgress != null) {
                Spacer(modifier = Modifier.height(8.dp))
                downloadStatus?.let { statusText ->
                    Text(
                        text = statusText,
                        style = MaterialTheme.typography.bodySmall.copy(fontWeight = FontWeight.SemiBold),
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        modifier = Modifier.fillMaxWidth()
                    )
                    Spacer(modifier = Modifier.height(4.dp))
                }
                LinearProgressIndicator(
                    progress = { downloadProgress },
                    modifier = Modifier.fillMaxWidth()
                )
            } else if (downloadStatus != null) {
                Spacer(modifier = Modifier.height(8.dp))
                Text(
                    text = downloadStatus,
                    style = MaterialTheme.typography.bodySmall.copy(fontWeight = FontWeight.SemiBold),
                    color = MaterialTheme.colorScheme.error,
                    modifier = Modifier.fillMaxWidth()
                )
            }
        }
    }
}

@Composable
private fun FirmwareInfoButton(onClick: () -> Unit) {
    val pulse = rememberInfiniteTransition(label = "firmware-info-pulse")
    val scale by pulse.animateFloat(
        initialValue = 1f,
        targetValue = 1.08f,
        animationSpec = infiniteRepeatable(
            animation = tween(AppMotion.loopMillis(1200)),
            repeatMode = RepeatMode.Reverse
        ),
        label = "firmware-info-scale"
    )
    val alpha by pulse.animateFloat(
        initialValue = 0.10f,
        targetValue = 0.22f,
        animationSpec = infiniteRepeatable(
            animation = tween(AppMotion.loopMillis(1200)),
            repeatMode = RepeatMode.Reverse
        ),
        label = "firmware-info-alpha"
    )
    Surface(
        modifier = (Modifier.graphicsLayer {
            scaleX = scale
            scaleY = scale
        }).controllerFocus(shape = CircleShape),
        shape = CircleShape,
        color = MaterialTheme.colorScheme.primary.copy(alpha = alpha),
        contentColor = MaterialTheme.colorScheme.primary,
        onClick = onClick
    ) {
        Icon(
            imageVector = Icons.Rounded.Info,
            contentDescription = null,
            modifier = Modifier
                .padding(12.dp)
                .size(20.dp)
        )
    }
}

@Composable
private fun FirmwareDownloadInfoDialog(
    visible: Boolean,
    onDismiss: () -> Unit
) {
    if (!visible) return

    Dialog(
        onDismissRequest = onDismiss,
        properties = DialogProperties(usePlatformDefaultWidth = false)
    ) {
        BoxWithConstraints(
            modifier = Modifier
                .fillMaxSize()
                .padding(horizontal = 20.dp, vertical = 16.dp),
            contentAlignment = Alignment.Center
        ) {
            val scrollState = rememberScrollState()

            Surface(
                modifier = Modifier
                    .widthIn(max = 560.dp)
                    .fillMaxWidth()
                    .heightIn(max = maxHeight),
                shape = neonShape(28.dp),
                // Same flat surface as every other app dialog (no tonal tint).
                color = MaterialTheme.colorScheme.surface,
                shadowElevation = 12.dp,
                border = androidx.compose.foundation.BorderStroke(
                    1.dp,
                    MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.62f)
                )
            ) {
                Column(
                    modifier = Modifier
                        .fillMaxWidth()
                        .fadingVerticalScroll(scrollState)
                        .padding(24.dp),
                    horizontalAlignment = Alignment.CenterHorizontally
                ) {
                    Box(
                        modifier = Modifier
                            .size(52.dp)
                            .clip(CircleShape)
                            .background(MaterialTheme.colorScheme.primary.copy(alpha = 0.12f)),
                        contentAlignment = Alignment.Center
                    ) {
                        Icon(
                            imageVector = Icons.Rounded.Info,
                            contentDescription = null,
                            tint = MaterialTheme.colorScheme.primary,
                            modifier = Modifier.size(26.dp)
                        )
                    }
                    Spacer(modifier = Modifier.height(18.dp))
                    Text(
                        text = stringResource(R.string.onboarding_firmware_info_title),
                        style = MaterialTheme.typography.headlineSmall.copy(fontWeight = FontWeight.Bold),
                        color = MaterialTheme.colorScheme.onSurface,
                        textAlign = TextAlign.Center
                    )
                    Spacer(modifier = Modifier.height(12.dp))
                    Text(
                        text = stringResource(R.string.onboarding_firmware_info_body),
                        style = MaterialTheme.typography.bodyMedium.copy(lineHeight = 21.sp),
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        textAlign = TextAlign.Center,
                        modifier = Modifier.fillMaxWidth()
                    )
                    Spacer(modifier = Modifier.height(20.dp))
                    TextButton(onClick = onDismiss) {
                        Text(stringResource(R.string.install_dialog_close))
                    }
                }
            }
        }
    }
}

@Composable
private fun StatusPill(
    status: String,
    statusColor: Color,
    modifier: Modifier = Modifier
) {
    Surface(
        modifier = modifier,
        shape = CircleShape,
        color = statusColor.copy(alpha = 0.12f)
    ) {
        Row(
            modifier = Modifier.padding(horizontal = 12.dp, vertical = 6.dp),
            horizontalArrangement = Arrangement.spacedBy(6.dp),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Box(
                modifier = Modifier
                    .size(6.dp)
                    .clip(CircleShape)
                    .background(statusColor)
            )
            Text(
                text = status,
                style = MaterialTheme.typography.labelLarge.copy(fontWeight = FontWeight.SemiBold),
                color = statusColor,
                maxLines = 3,
                overflow = TextOverflow.Clip
            )
        }
    }
}

@Composable
private fun OnboardingIndicator(
    currentPage: Int,
    totalPages: Int
) {
    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        repeat(totalPages) { index ->
            val selected = index == currentPage
            val width by animateFloatAsState(
                targetValue = if (selected) 28f else 8f,
                animationSpec = tween(250),
                label = "onboarding-indicator"
            )
            Box(
                modifier = Modifier
                    .height(8.dp)
                    .width(width.dp)
                    .clip(CircleShape)
                    .background(
                        if (selected) MaterialTheme.colorScheme.primary
                        else MaterialTheme.colorScheme.onSurfaceVariant.copy(alpha = 0.25f)
                    )
            )
        }
    }
}
