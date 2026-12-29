// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.onboarding

import androidx.compose.material.icons.rounded.CloudDownload
import com.sbro.emucorev.core.FirmwareKind
import com.sbro.emucorev.ui.pro.ProPurchasePanel
import androidx.compose.material.icons.rounded.SdStorage
import androidx.compose.material.icons.rounded.SystemUpdateAlt
import androidx.compose.ui.text.style.TextAlign
import com.sbro.emucorev.core.VitaStorageLocation
import androidx.compose.foundation.layout.heightIn
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.activity.compose.BackHandler
import androidx.compose.animation.AnimatedContent
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.slideInHorizontally
import androidx.compose.animation.togetherWith
import androidx.compose.animation.core.animateDpAsState
import androidx.compose.animation.core.tween
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.focusGroup
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.IntrinsicSize
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.rounded.ArrowBack
import androidx.compose.material.icons.automirrored.rounded.ArrowForward
import androidx.compose.material.icons.rounded.CheckCircle
import androidx.compose.material.icons.rounded.Close
import androidx.compose.material.icons.rounded.FolderOpen
import androidx.compose.material.icons.rounded.Memory
import androidx.compose.material.icons.rounded.SaveAlt
import androidx.compose.material.icons.rounded.Star
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusProperties
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalWindowInfo
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.sbro.emucorev.R
import com.sbro.emucorev.core.DocumentPathResolver
import com.sbro.emucorev.ui.common.tvChosen
import com.sbro.emucorev.ui.common.tvFocusGroup
import com.sbro.emucorev.ui.theme.neon.neonShape
import com.sbro.emucorev.ui.theme.style.Button
import com.sbro.emucorev.ui.theme.style.LinearProgressIndicator
import com.sbro.emucorev.ui.theme.style.OutlinedButton
import com.sbro.emucorev.ui.theme.style.Surface
import com.sbro.emucorev.ui.theme.style.TextButton
import kotlinx.coroutines.delay
import kotlin.time.Duration.Companion.milliseconds

internal class TvOnboardingState(
    val page: Int,
    val totalPages: Int,
    val canComplete: Boolean,
    val storageLocations: List<VitaStorageLocation>,
    val storageChanging: Boolean,
    val firmwareInstalled: Boolean,
    val fontsInstalled: Boolean,
    val download: FirmwareDownloadState
) {
    fun installed(kind: FirmwareKind) = if (kind == FirmwareKind.Base) firmwareInstalled else fontsInstalled
}

internal class TvOnboardingActions(
    val onPage: (Int) -> Unit,
    val onFinish: () -> Unit,
    val onChooseFirmware: () -> Unit,
    val onDownload: (FirmwareKind) -> Unit,
    val onCancelDownload: () -> Unit,
    val onStorage: (String) -> Unit
)

/**
 * The first steps on a TV: everything of a page is on the screen at once, large enough to read from a sofa, and
 * one bar at the bottom leads through the pages. Only what there is to choose takes the focus before that bar.
 */
@Composable
internal fun TvOnboarding(uiState: TvOnboardingState, actions: TvOnboardingActions, modifier: Modifier = Modifier) {
    val page = uiState.page
    val last = uiState.totalPages - 1
    val content = remember(uiState.totalPages) { List(uiState.totalPages) { FocusRequester() } }
    val primary = remember { FocusRequester() }
    BackHandler(enabled = page > 0) { actions.onPage(page - 1) }

    // Where a page starts: at its choice if there is one to make, else at the button that goes on.
    val latest by rememberUpdatedState(uiState)
    val windowFocused = LocalWindowInfo.current.isWindowFocused
    // At the very first start the page is there before its window has the focus.
    var placed by remember { mutableIntStateOf(-1) }
    LaunchedEffect(page, windowFocused) {
        if (!windowFocused || placed == page) return@LaunchedEffect
        val choice = page == PAGE_SETUP && !latest.canComplete
        repeat(12) {
            delay(40.milliseconds)
            val focused = runCatching { (if (choice) content[page] else primary).requestFocus() }.getOrDefault(false)
            if (focused) {
                placed = page
                return@LaunchedEffect
            }
        }
    }

    Column(modifier.padding(horizontal = 24.dp).padding(top = 12.dp, bottom = 8.dp)) {
        AnimatedContent(
            targetState = page,
            transitionSpec = {
                val forward = if (targetState > initialState) 1 else -1
                (fadeIn(tween(260)) + slideInHorizontally(tween(320)) { forward * it / 10 }) togetherWith fadeOut(tween(120))
            },
            modifier = Modifier.fillMaxWidth().weight(1f),
            label = "tv-onboarding-page"
        ) { shown ->
            Box(
                Modifier
                    .fillMaxSize()
                    .focusRequester(content[shown])
                    .focusProperties { onExit = { if (requestedFocusDirection == androidx.compose.ui.focus.FocusDirection.Down) primary.requestFocus() } }
                    .tvFocusGroup()
            ) {
                when (shown) {
                    PAGE_SETUP -> SetupPage(uiState, actions)
                    PAGE_PRO -> ProPage()
                    else -> PicturePage(shown)
                }
            }
        }
        Spacer(Modifier.height(12.dp))
        Row(
            Modifier
                .fillMaxWidth()
                .height(52.dp)
                .focusProperties { onExit = { if (requestedFocusDirection == androidx.compose.ui.focus.FocusDirection.Up) { val _ = content[page].requestFocus() } } }
                .focusGroup(),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Row(Modifier.weight(1f), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                repeat(uiState.totalPages) { PageDot(selected = it == page) }
            }
            if (page > 0) {
                OutlinedButton(
                    onClick = { actions.onPage(page - 1) },
                    modifier = Modifier.height(48.dp).widthIn(min = 132.dp),
                    shape = neonShape(16.dp),
                    border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.35f)),
                    contentPadding = PaddingValues(horizontal = 20.dp)
                ) {
                    Icon(Icons.AutoMirrored.Rounded.ArrowBack, contentDescription = null, modifier = Modifier.size(20.dp))
                    Spacer(Modifier.width(8.dp))
                    Text(stringResource(R.string.onboarding_back), style = MaterialTheme.typography.titleMedium)
                }
                Spacer(Modifier.width(16.dp))
            }
            Button(
                onClick = { if (page < last) actions.onPage(page + 1) else actions.onFinish() },
                enabled = page < last || uiState.canComplete,
                modifier = Modifier.height(48.dp).widthIn(min = 156.dp).focusRequester(primary),
                shape = neonShape(16.dp),
                contentPadding = PaddingValues(horizontal = 24.dp)
            ) {
                Text(
                    stringResource(if (page < last) R.string.onboarding_next else R.string.onboarding_get_started),
                    style = MaterialTheme.typography.titleMedium.copy(fontWeight = FontWeight.Bold)
                )
                Spacer(Modifier.width(8.dp))
                Icon(Icons.AutoMirrored.Rounded.ArrowForward, contentDescription = null, modifier = Modifier.size(20.dp))
            }
        }
    }
}

private const val PAGE_PRO = 3
private const val PAGE_SETUP = 4

@Composable
private fun PageDot(selected: Boolean) {
    val width by animateDpAsState(if (selected) 28.dp else 10.dp, tween(300), label = "tv-onboarding-dot")
    Box(
        Modifier
            .size(width = width, height = 10.dp)
            .clip(CircleShape)
            .background(
                if (selected) MaterialTheme.colorScheme.primary
                else MaterialTheme.colorScheme.onSurfaceVariant.copy(alpha = 0.3f)
            )
    )
}

/** The animated picture on the left, what it is about on the right. */
@Composable
private fun PictureLayout(scene: OnboardingScene, title: String, text: String, below: @Composable ColumnScope.() -> Unit = {}) {
    Row(
        Modifier.fillMaxSize(),
        horizontalArrangement = Arrangement.spacedBy(40.dp),
        verticalAlignment = Alignment.CenterVertically
    ) {
        BoxWithConstraints(Modifier.weight(1.12f).fillMaxHeight(), contentAlignment = Alignment.Center) {
            OnboardingSceneCard(scene = scene, exactWidth = minOf(maxWidth, maxHeight * 1.6f))
        }
        Column(Modifier.weight(1f)) {
            Heading(title, text)
            below()
        }
    }
}

@Composable
private fun Heading(title: String, text: String) {
    Text(
        title,
        style = MaterialTheme.typography.displaySmall.copy(fontWeight = FontWeight.Bold),
        color = MaterialTheme.colorScheme.onBackground
    )
    if (text.isEmpty()) return
    Spacer(Modifier.height(10.dp))
    Text(text, style = MaterialTheme.typography.titleMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
}

@Composable
private fun PicturePage(page: Int) {
    when (page) {
        0 -> PictureLayout(OnboardingScene.Vita, stringResource(R.string.onboarding_page_1_title), stringResource(R.string.onboarding_page_1_body))
        1 -> PictureLayout(OnboardingScene.Games, stringResource(R.string.onboarding_page_2_title), stringResource(R.string.onboarding_page_2_body))
        else -> PictureLayout(OnboardingScene.Catalog, stringResource(R.string.onboarding_page_3_title), stringResource(R.string.onboarding_page_3_body))
    }
}

@Composable
private fun ProPage() {
    PictureLayout(OnboardingScene.Pro, stringResource(R.string.onboarding_pro_title), text = "") {
        Spacer(Modifier.height(20.dp))
        ProPurchasePanel(showFeatures = false, compact = true, source = "onboarding")
    }
}

/** A heading over cards that stand side by side and are equally tall. */
@Composable
private fun CardsPage(title: String, text: String, below: @Composable ColumnScope.() -> Unit = {}, cards: @Composable RowScope.() -> Unit) {
    Column(Modifier.fillMaxSize(), verticalArrangement = Arrangement.Center) {
        Heading(title, text)
        Spacer(Modifier.height(24.dp))
        Row(Modifier.fillMaxWidth().height(IntrinsicSize.Max), horizontalArrangement = Arrangement.spacedBy(18.dp), content = cards)
        below()
    }
}

@Composable
private fun SetupPage(uiState: TvOnboardingState, actions: TvOnboardingActions) {
    var choosingStorage by rememberSaveable { mutableStateOf(false) }
    CardsPage(
        title = stringResource(R.string.onboarding_page_4_title),
        text = stringResource(R.string.onboarding_page_4_body),
        below = {
            Text(
                stringResource(R.string.onboarding_firmware_info_body),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier.padding(top = 12.dp)
            )
        }
    ) {
        FirmwareCard(
            kind = FirmwareKind.Base,
            icon = Icons.Rounded.Memory,
            title = stringResource(R.string.onboarding_firmware_title),
            text = stringResource(R.string.onboarding_firmware_desc),
            uiState = uiState,
            actions = actions
        )
        FirmwareCard(
            kind = FirmwareKind.Update,
            icon = Icons.Rounded.SystemUpdateAlt,
            title = stringResource(R.string.onboarding_firmware_update_title),
            text = stringResource(R.string.onboarding_firmware_update_desc),
            uiState = uiState,
            actions = actions
        )
        val place = uiState.storageLocations.withIndex().firstOrNull { it.value.selected }
        SetupCard(
            icon = Icons.Rounded.SdStorage,
            title = stringResource(R.string.onboarding_storage_title),
            text = place?.let { storageLocationLabel(it.value, it.index) }.orEmpty(),
            status = if (uiState.storageChanging) stringResource(R.string.settings_storage_migrating) else stringResource(R.string.onboarding_status_ready),
            statusColor = if (uiState.storageChanging) MaterialTheme.colorScheme.primary else Ready
        ) {
            CardButton(
                text = stringResource(R.string.onboarding_storage_choose_title),
                icon = null,
                enabled = !uiState.storageChanging,
                onClick = { choosingStorage = true }
            )
        }
    }
    OnboardingStorageDialog(
        visible = choosingStorage,
        storageLocations = uiState.storageLocations,
        enabled = !uiState.storageChanging,
        onSelected = {
            actions.onStorage(it.rootPath)
            choosingStorage = false
        },
        onDismiss = { choosingStorage = false }
    )
}

private val Ready = Color(0xFF2FAE74)

@Composable
private fun RowScope.FirmwareCard(
    kind: FirmwareKind,
    icon: ImageVector,
    title: String,
    text: String,
    uiState: TvOnboardingState,
    actions: TvOnboardingActions
) {
    val installed = uiState.installed(kind)
    val download = uiState.download
    val running = download.status == FirmwareDownloadStatus.Running
    val downloading = running && download.kind == kind
    val news = firmwareDownloadStatusText(kind, download)
    SetupCard(
        icon = icon,
        title = title,
        text = text,
        status = when {
            installed -> stringResource(R.string.onboarding_status_ready)
            news != null -> news
            else -> stringResource(if (kind == FirmwareKind.Base) R.string.onboarding_status_install_firmware else R.string.onboarding_status_install_firmware_update)
        },
        statusColor = when {
            installed -> Ready
            download.kind == kind && download.status == FirmwareDownloadStatus.Failed -> MaterialTheme.colorScheme.error
            else -> MaterialTheme.colorScheme.primary
        },
        progress = if (downloading) download.progress else null
    ) {
        if (!installed) {
            CardButton(
                text = stringResource(if (downloading) R.string.onboarding_firmware_cancel_download else R.string.onboarding_firmware_download),
                icon = if (downloading) Icons.Rounded.Close else Icons.Rounded.CloudDownload,
                enabled = (!running || downloading) && !uiState.storageChanging,
                chosen = kind == FirmwareKind.Base || uiState.firmwareInstalled,
                onClick = { if (downloading) actions.onCancelDownload() else actions.onDownload(kind) }
            )
        }
        CardButton(
            text = stringResource(R.string.tv_files_title_file),
            icon = Icons.Rounded.FolderOpen,
            enabled = !downloading && !uiState.storageChanging,
            onClick = actions.onChooseFirmware
        )
    }
}

@Composable
private fun CardButton(text: String, icon: ImageVector?, enabled: Boolean, chosen: Boolean = false, onClick: () -> Unit) {
    OutlinedButton(
        onClick = onClick,
        enabled = enabled,
        modifier = Modifier.fillMaxWidth().heightIn(min = 46.dp).tvChosen(chosen),
        shape = neonShape(14.dp),
        contentPadding = PaddingValues(horizontal = 14.dp, vertical = 6.dp)
    ) {
        if (icon != null) {
            Icon(icon, contentDescription = null, modifier = Modifier.size(20.dp))
            Spacer(Modifier.width(8.dp))
        }
        Text(text, style = MaterialTheme.typography.titleSmall, maxLines = 2, overflow = TextOverflow.Ellipsis, textAlign = TextAlign.Center)
    }
}

@Composable
private fun RowScope.SetupCard(
    icon: ImageVector,
    title: String,
    text: String,
    status: String,
    statusColor: Color,
    progress: Float? = null,
    buttons: @Composable ColumnScope.() -> Unit
) {
    Surface(
        modifier = Modifier.weight(1f).fillMaxHeight(),
        shape = neonShape(24.dp),
        color = MaterialTheme.colorScheme.surface.copy(alpha = 0.92f),
        tonalElevation = 2.dp,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.4f))
    ) {
        Column(Modifier.fillMaxHeight().padding(18.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                Box(
                    Modifier
                        .size(44.dp)
                        .clip(neonShape(14.dp))
                        .background(MaterialTheme.colorScheme.primary.copy(alpha = 0.12f)),
                    contentAlignment = Alignment.Center
                ) {
                    Icon(icon, contentDescription = null, tint = MaterialTheme.colorScheme.primary, modifier = Modifier.size(24.dp))
                }
                Text(title, style = MaterialTheme.typography.titleMedium.copy(fontWeight = FontWeight.Bold), color = MaterialTheme.colorScheme.onSurface)
            }
            Text(text, style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
            Spacer(Modifier.weight(1f))
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Box(Modifier.size(8.dp).clip(CircleShape).background(statusColor))
                Text(status, style = MaterialTheme.typography.titleSmall, color = statusColor)
            }
            progress?.let { LinearProgressIndicator(progress = { it }, modifier = Modifier.fillMaxWidth()) }
            buttons()
        }
    }
}
