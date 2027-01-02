// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.achievements

import com.sbro.emucorev.ui.common.SwipedPages
import com.sbro.emucorev.ui.common.SwipedPageList
import com.sbro.emucorev.ui.common.ProvideGamepadShoulderActions
import com.sbro.emucorev.ui.common.PagedTabsState
import com.sbro.emucorev.ui.common.PagedTabStrip
import com.sbro.emucorev.ui.common.CollapsingHeaderState
import com.sbro.emucorev.ui.common.CollapsingHeaderLayout
import com.sbro.emucorev.core.LocalTvUiEnvironment
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.runtime.snapshotFlow
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.saveable.Saver
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.Stable
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.foundation.lazy.LazyListScope
import com.sbro.emucorev.ui.theme.style.rememberWaitingClock
import com.sbro.emucorev.core.AppMotion
import com.sbro.emucorev.ui.common.tvFocusGroup
import com.sbro.emucorev.ui.common.FadingLazyRow
import com.sbro.emucorev.ui.theme.neon.neonChipShape
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.asPaddingValues
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsIgnoringVisibility
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.shape.CircleShape
import com.sbro.emucorev.ui.theme.neon.neonShape

import com.sbro.emucorev.ui.theme.neon.neonPillShape
import androidx.compose.animation.core.RepeatMode
import androidx.compose.animation.core.animateFloat
import androidx.compose.animation.core.infiniteRepeatable
import androidx.compose.animation.core.rememberInfiniteTransition
import androidx.compose.animation.core.tween
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.CheckCircle
import androidx.compose.material.icons.rounded.EmojiEvents
import androidx.compose.material.icons.rounded.Info
import androidx.compose.material.icons.rounded.Language
import androidx.compose.material.icons.rounded.Lock
import androidx.compose.material.icons.rounded.Refresh
import androidx.compose.material.icons.rounded.WorkspacePremium
import com.sbro.emucorev.ui.theme.style.FilterChip
import androidx.compose.material3.Icon
import com.sbro.emucorev.ui.theme.style.IconButton
import androidx.compose.material3.MaterialTheme
import com.sbro.emucorev.ui.theme.style.LinearProgressIndicator
import com.sbro.emucorev.ui.theme.style.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.rotate
import androidx.compose.ui.draw.scale
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.viewmodel.compose.viewModel
import com.sbro.emucorev.R
import com.sbro.emucorev.data.AchievementAssistResult
import com.sbro.emucorev.data.VitaTrophy
import com.sbro.emucorev.data.VitaTrophyGrade
import com.sbro.emucorev.data.VitaTrophyGroup
import com.sbro.emucorev.data.VitaTrophySet
import com.sbro.emucorev.ui.common.LocalImage
import com.sbro.emucorev.ui.common.GameCoverArt
import com.sbro.emucorev.ui.common.controllerFocus
import com.sbro.emucorev.ui.common.premiumFilterChipColors
import com.sbro.emucorev.ui.common.ScreenTopBar
import com.sbro.emucorev.ui.common.StickyTabHeader
import com.sbro.emucorev.ui.common.rememberStickyTabHeaderPinned
import com.sbro.emucorev.ui.common.stickyTabTopInset
import com.sbro.emucorev.ui.common.PremiumLoadingAnimation
import com.sbro.emucorev.ui.theme.ScreenContentBottomPadding
import com.sbro.emucorev.ui.theme.ScreenHorizontalPadding
import java.text.DateFormat
import java.util.Date
import com.sbro.emucorev.ui.common.FadingLazyColumn

@OptIn(ExperimentalLayoutApi::class, ExperimentalFoundationApi::class)
@Composable
fun AchievementsScreen(
    focusTitleId: String? = null,
    onMenuClick: (() -> Unit)? = null,
    onBackClick: (() -> Unit)? = null,
    viewModel: AchievementsViewModel = viewModel()
) {
    val uiState by viewModel.uiState.collectAsState()
    val topInset = WindowInsets.statusBarsIgnoringVisibility.asPaddingValues().calculateTopPadding()
    val stickyInset = stickyTabTopInset()
    val screenListState = rememberLazyListState()
    val gamesPinned = rememberStickyTabHeaderPinned(screenListState, "pinned-games")

    LaunchedEffect(focusTitleId) {
        if (!focusTitleId.isNullOrBlank()) {
            viewModel.refresh(focusTitleId)
        }
    }

    if (uiState.sets.isNotEmpty() && !LocalTvUiEnvironment.current.enabled) {
        AchievementPages(uiState, viewModel, onMenuClick, onBackClick)
        return
    }

    FadingLazyColumn(
        state = screenListState,
        modifier = Modifier
            .fillMaxSize()
            .background(MaterialTheme.colorScheme.background)
            .navigationBarsPadding()
            .padding(top = stickyInset),
        contentPadding = PaddingValues(
            top = (topInset - stickyInset).coerceAtLeast(0.dp),
            bottom = ScreenContentBottomPadding
        ),
        verticalArrangement = Arrangement.spacedBy(14.dp)
    ) {
        item {
            AchievementsTopBar(
                onMenuClick = onMenuClick,
                onBackClick = onBackClick,
                onRefreshClick = viewModel::refresh,
                isRefreshing = uiState.isLoading,
                modifier = Modifier.padding(horizontal = ScreenHorizontalPadding)
            )
        }

        if (uiState.isLoading) {
            item {
                Box(
                    modifier = Modifier
                        .fillMaxWidth()
                        .heightIn(min = 360.dp),
                    contentAlignment = Alignment.Center
                ) {
                    PremiumLoadingAnimation(size = 64.dp)
                }
            }
        } else if (uiState.sets.isEmpty()) {
            item {
                EmptyAchievementsState(
                    modifier = Modifier.padding(horizontal = ScreenHorizontalPadding)
                )
            }
        } else {
            stickyHeader(key = "pinned-games") {
                StickyTabHeader(showDivider = gamesPinned) {
                    TrophySetSelector(
                        sets = uiState.sets,
                        selectedCommunicationId = uiState.selectedSet?.communicationId,
                        onSelect = viewModel::selectSet
                    )
                }
            }

            uiState.selectedSet?.let { set ->
                item {
                    TrophySetHeader(
                        set = set,
                        modifier = Modifier.padding(horizontal = ScreenHorizontalPadding)
                    )
                }
                trophyGroups(set, uiState, viewModel)
            }
        }
    }
}

/** One list of trophies for each game: the trophies scroll, the games are swiped or chosen in the strip above. */
@Composable
internal fun AchievementPages(
    uiState: AchievementsUiState,
    viewModel: AchievementsViewModel,
    onMenuClick: (() -> Unit)?,
    onBackClick: (() -> Unit)?
) {
    val topInset = WindowInsets.statusBarsIgnoringVisibility.asPaddingValues().calculateTopPadding()
    val stickyInset = stickyTabTopInset()
    val sets = remember(uiState.sets) { uiState.sets.associateBy { it.communicationId } }
    val pages = rememberSaveable(saver = GamePagesState.saver) {
        GamePagesState(uiState.sets.map { it.communicationId }, uiState.selectedSet!!.communicationId)
    }
    val tabs = pages.tabs
    val scope = rememberCoroutineScope()
    val stripFocus = remember { FocusRequester() }
    LaunchedEffect(uiState.sets) {
        // Another list of games, or one that another screen asked for.
        tabs.update(uiState.sets.map { it.communicationId })
        uiState.selectedSet?.communicationId?.let { if (it != tabs.aimedAt) tabs.snapTo(it) }
    }
    LaunchedEffect(tabs) {
        snapshotFlow { tabs.settled }.collect { open ->
            tabs.rewindOthers(open)
            viewModel.selectSet(open)
        }
    }
    fun step(by: Int) {
        val all = tabs.tabs
        val _ = runCatching { stripFocus.requestFocus() }
        tabs.goTo(all[(all.indexOf(tabs.aimedAt).coerceAtLeast(0) + by + all.size) % all.size], scope)
    }
    ProvideGamepadShoulderActions(everywhere = true, onPrevious = { step(-1) }, onNext = { step(1) })
    CollapsingHeaderLayout(
        state = pages.bar,
        list = { tabs.list(tabs.current) },
        modifier = Modifier
            .fillMaxSize()
            .background(MaterialTheme.colorScheme.background)
            .navigationBarsPadding()
            .padding(top = stickyInset),
        bar = {
            AchievementsTopBar(
                onMenuClick = onMenuClick,
                onBackClick = onBackClick,
                onRefreshClick = viewModel::refresh,
                isRefreshing = uiState.isLoading,
                modifier = Modifier
                    .padding(horizontal = ScreenHorizontalPadding)
                    .padding(top = (topInset - stickyInset).coerceAtLeast(0.dp), bottom = 8.dp)
            )
        },
        strip = {
            StickyTabHeader(showDivider = pages.bar.pinned) {
                PagedTabStrip(
                    state = tabs,
                    onSelected = { tabs.goTo(it, scope) },
                    label = { sets[it]?.gameTitle.orEmpty() },
                    icon = { Icons.Rounded.WorkspacePremium },
                    selectedTabFocusRequester = stripFocus,
                    modifier = Modifier.padding(vertical = 6.dp),
                    maxLabelWidth = 190.dp
                )
            }
        },
        pages = {
            SwipedPages(tabs) { id, pageModifier ->
                SwipedPageList(
                    list = tabs.list(id),
                    modifier = pageModifier,
                    contentPadding = PaddingValues(top = 8.dp, bottom = ScreenContentBottomPadding),
                    verticalArrangement = Arrangement.spacedBy(14.dp)
                ) {
                    val set = sets[id] ?: return@SwipedPageList
                    item(key = "set") { TrophySetHeader(set, Modifier.padding(horizontal = ScreenHorizontalPadding)) }
                    trophyGroups(set, uiState, viewModel)
                }
            }
        }
    )
}

/** Which game is open and how far its list is scrolled; outlives a turn of the screen. */
@Stable
private class GamePagesState(ids: List<String>, open: String, scroll: IntArray? = null, barGone: Float = 0f) {
    val tabs = PagedTabsState(ids, open, scroll)
    val bar = CollapsingHeaderState(barGone)

    companion object {
        val saver = Saver<GamePagesState, ArrayList<Any>>(
            save = {
                val open = it.tabs.aimedAt
                val list = it.tabs.list(open)
                arrayListOf(ArrayList(it.tabs.tabs), open, list.firstVisibleItemIndex, list.firstVisibleItemScrollOffset, it.bar.gone)
            },
            restore = { saved ->
                val ids = (saved[0] as List<*>).filterIsInstance<String>()
                GamePagesState(ids, saved[1] as String, intArrayOf(saved[2] as Int, saved[3] as Int), saved[4] as Float)
            }
        )
    }
}

private fun LazyListScope.trophyGroups(set: VitaTrophySet, uiState: AchievementsUiState, viewModel: AchievementsViewModel) {
    set.groups.forEach { group ->
        item(key = "${set.communicationId}-${group.id}") {
            TrophyGroupCard(
                set = set,
                group = group,
                assistStates = uiState.trophyAssist,
                canTranslate = !uiState.targetLanguageTag.startsWith("en", ignoreCase = true),
                onTranslate = viewModel::requestTranslation,
                onHint = viewModel::requestHint,
                modifier = Modifier.padding(horizontal = ScreenHorizontalPadding)
            )
        }
    }
}

@Composable
private fun AchievementsTopBar(
    onMenuClick: (() -> Unit)?,
    onBackClick: (() -> Unit)?,
    onRefreshClick: () -> Unit,
    isRefreshing: Boolean,
    modifier: Modifier = Modifier
) {
    ScreenTopBar(
        title = stringResource(R.string.achievements_title),
        showNeonDivider = true,
        onBackClick = onBackClick,
        onMenuClick = onMenuClick,
        modifier = modifier,
        actions = {
            IconButton(onClick = onRefreshClick, enabled = !isRefreshing) {
                if (isRefreshing) CircularProgressIndicator(Modifier.size(20.dp), strokeWidth = 2.dp)
                else Icon(
                    imageVector = Icons.Rounded.Refresh,
                    contentDescription = stringResource(R.string.library_refresh),
                    tint = MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
        }
    )
}

@Composable
private fun TrophySetSelector(
    sets: List<VitaTrophySet>,
    selectedCommunicationId: String?,
    onSelect: (String) -> Unit
) {
    Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
        Text(
            text = stringResource(R.string.achievements_choose_game),
            style = MaterialTheme.typography.titleLarge.copy(fontWeight = FontWeight.SemiBold),
            color = MaterialTheme.colorScheme.onBackground,
            modifier = Modifier.padding(horizontal = ScreenHorizontalPadding)
        )
        FadingLazyRow(
            modifier = Modifier.tvFocusGroup(),
            horizontalArrangement = Arrangement.spacedBy(10.dp),
            contentPadding = PaddingValues(horizontal = ScreenHorizontalPadding)
        ) {
            items(sets, key = { it.communicationId }) { set ->
                val selected = set.communicationId.equals(selectedCommunicationId, ignoreCase = true)
                FilterChip(
                    shape = neonChipShape(),
                    selected = selected,
                    onClick = { onSelect(set.communicationId) },
                    colors = premiumFilterChipColors(),
                    label = {
                        Text(
                            text = set.gameTitle,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                            modifier = Modifier.widthIn(max = 190.dp)
                        )
                    },
                    leadingIcon = {
                        Icon(Icons.Rounded.WorkspacePremium, contentDescription = null)
                    }
                )
            }
        }
    }
}

@Composable
private fun TrophySetHeader(
    set: VitaTrophySet,
    modifier: Modifier = Modifier
) {
    val progress = if (set.trophyCount > 0) set.unlockedCount / set.trophyCount.toFloat() else 0f
    Surface(
        modifier = modifier.fillMaxWidth(),
        shape = neonShape(28.dp),
        color = MaterialTheme.colorScheme.surface,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.55f))
    ) {
        Row(
            modifier = Modifier.padding(20.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(14.dp)
        ) {
            Surface(
                modifier = Modifier.size(width = (76f * 2f / 3f).dp, height = 76.dp),
                shape = androidx.compose.ui.graphics.RectangleShape,
                color = androidx.compose.ui.graphics.Color.Transparent
            ) {
                GameCoverArt(
                    titleId = set.titleId,
                    fallbackIconPath = set.gameIconPath,
                    contentDescription = set.gameTitle,
                    fallbackTitle = set.gameTitle,
                    modifier = Modifier.fillMaxSize()
                )
            }
            Column(
                modifier = Modifier.weight(1f),
                verticalArrangement = Arrangement.spacedBy(7.dp)
            ) {
                Text(
                    text = set.setName,
                    style = MaterialTheme.typography.titleLarge.copy(fontWeight = FontWeight.SemiBold),
                    maxLines = 2,
                    overflow = TextOverflow.Ellipsis
                )
                if (set.setDetail.isNotBlank()) {
                    Text(
                        text = set.setDetail,
                        style = MaterialTheme.typography.bodyMedium,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        maxLines = 2,
                        overflow = TextOverflow.Ellipsis
                    )
                }
                LinearProgressIndicator(
                    progress = { progress.coerceIn(0f, 1f) },
                    modifier = Modifier.fillMaxWidth(),
                    color = MaterialTheme.colorScheme.primary,
                    trackColor = MaterialTheme.colorScheme.surfaceVariant
                )
                Text(
                    text = stringResource(R.string.achievements_progress_count, set.unlockedCount, set.trophyCount),
                    style = MaterialTheme.typography.labelLarge,
                    color = MaterialTheme.colorScheme.primary
                )
            }
        }
    }
}

@Composable
private fun TrophyGroupCard(
    set: VitaTrophySet,
    group: VitaTrophyGroup,
    assistStates: Map<String, TrophyAssistUiState>,
    canTranslate: Boolean,
    onTranslate: (VitaTrophySet, VitaTrophy) -> Unit,
    onHint: (VitaTrophySet, VitaTrophy) -> Unit,
    modifier: Modifier = Modifier
) {
    Surface(
        modifier = modifier.fillMaxWidth(),
        shape = neonShape(28.dp),
        color = MaterialTheme.colorScheme.surface,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.onSurface.copy(alpha = 0.08f))
    ) {
        Column(
            modifier = Modifier.padding(20.dp),
            verticalArrangement = Arrangement.spacedBy(16.dp)
        ) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                Column(modifier = Modifier.weight(1f)) {
                    Text(
                        text = group.name,
                        style = MaterialTheme.typography.titleMedium.copy(fontWeight = FontWeight.SemiBold),
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis
                    )
                    if (group.detail.isNotBlank()) {
                        Text(
                            text = group.detail,
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis
                        )
                    }
                }
                Text(
                    text = stringResource(
                        R.string.achievements_progress_count,
                        group.trophies.count { it.unlocked },
                        group.trophies.size
                    ),
                    style = MaterialTheme.typography.labelLarge,
                    color = MaterialTheme.colorScheme.primary
                )
            }
            Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
                group.trophies.forEach { trophy ->
                    val assistKey = "${set.communicationId}:${trophy.id}"
                    TrophyRow(
                        set = set,
                        trophy = trophy,
                        assistState = assistStates[assistKey] ?: TrophyAssistUiState(),
                        canTranslate = canTranslate,
                        onTranslate = onTranslate,
                        onHint = onHint
                    )
                }
            }
        }
    }
}

@Composable
private fun TrophyRow(
    set: VitaTrophySet,
    trophy: VitaTrophy,
    assistState: TrophyAssistUiState,
    canTranslate: Boolean,
    onTranslate: (VitaTrophySet, VitaTrophy) -> Unit,
    onHint: (VitaTrophySet, VitaTrophy) -> Unit
) {
    val hiddenLocked = trophy.hidden && !trophy.unlocked
    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = neonShape(26.dp),
        color = MaterialTheme.colorScheme.surface,
        border = BorderStroke(1.dp, if (trophy.unlocked) MaterialTheme.colorScheme.primary.copy(alpha = 0.25f)
            else MaterialTheme.colorScheme.onSurface.copy(alpha = 0.08f))
    ) {
        Column(
            modifier = Modifier.padding(18.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(16.dp)
            ) {
                Surface(
                    modifier = Modifier
                        .size(76.dp)
                        .clip(neonShape(20.dp)),
                    shape = neonShape(20.dp),
                    color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.45f),
                    border = if (trophy.unlocked) BorderStroke(1.dp, MaterialTheme.colorScheme.primary.copy(alpha = 0.5f)) else null
                ) {
                    if (hiddenLocked) {
                        Icon(
                            imageVector = Icons.Rounded.Lock,
                            contentDescription = null,
                            tint = MaterialTheme.colorScheme.onSurfaceVariant,
                            modifier = Modifier.padding(15.dp)
                        )
                    } else {
                        LocalImage(
                            path = trophy.iconPath,
                            contentDescription = trophy.name.ifBlank { stringResource(R.string.achievements_trophy) },
                            fallbackLabel = trophy.name.ifBlank { "?" },
                            modifier = Modifier.fillMaxSize()
                        )
                    }
                }
                Column(
                    modifier = Modifier.weight(1f),
                    verticalArrangement = Arrangement.spacedBy(3.dp)
                ) {
                    Text(
                        text = if (hiddenLocked) stringResource(R.string.achievements_hidden_trophy) else trophy.name.ifBlank { stringResource(R.string.achievements_trophy) },
                        style = MaterialTheme.typography.titleMedium.copy(fontWeight = FontWeight.Bold),
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                        color = MaterialTheme.colorScheme.onSurface.copy(alpha = if (trophy.unlocked) 1f else 0.6f)
                    )
                    Text(
                        text = if (hiddenLocked) {
                            stringResource(R.string.achievements_hidden_trophy_body)
                        } else {
                            trophy.detail
                        },
                        style = MaterialTheme.typography.bodyMedium,
                        maxLines = 4,
                        overflow = TextOverflow.Ellipsis,
                        color = MaterialTheme.colorScheme.onSurfaceVariant.copy(alpha = if (trophy.unlocked) 1f else 0.6f)
                    )
                    trophy.unlockedAtEpochSeconds?.let { epochSeconds ->
                        Text(
                            text = stringResource(
                                R.string.achievements_unlocked_at,
                                DateFormat.getDateTimeInstance(DateFormat.MEDIUM, DateFormat.SHORT).format(Date(epochSeconds * 1000L))
                            ),
                            style = MaterialTheme.typography.labelSmall,
                            color = MaterialTheme.colorScheme.primary
                        )
                    }
                }
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(8.dp)
                ) {
                    if (trophy.unlocked) {
                        TrophyUnlockedMark()
                    }
                    TrophyGradePill(grade = trophy.grade, unlocked = trophy.unlocked)
                }
            }
            if (!hiddenLocked) {
                TrophyAssistActions(
                    canTranslate = canTranslate,
                    translationLoading = assistState.translationLoading,
                    hintLoading = assistState.hintLoading,
                    onTranslate = { onTranslate(set, trophy) },
                    onHint = { onHint(set, trophy) },
                    modifier = Modifier.fillMaxWidth()
                )
                TrophyAssistContent(assistState = assistState)
            }
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun TrophyAssistActions(
    canTranslate: Boolean,
    translationLoading: Boolean,
    hintLoading: Boolean,
    onTranslate: () -> Unit,
    onHint: () -> Unit,
    modifier: Modifier = Modifier
) {
    FlowRow(
        modifier = modifier.fillMaxWidth(),
        itemVerticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(8.dp, Alignment.End),
        verticalArrangement = Arrangement.spacedBy(6.dp)
    ) {
        AssistActionChip(
            text = stringResource(R.string.achievements_how_to_unlock),
            icon = Icons.Rounded.Info,
            loading = hintLoading,
            onClick = onHint
        )
        if (canTranslate) {
            TranslateIconButton(
                loading = translationLoading,
                onClick = onTranslate
            )
        }
    }
}

@Composable
private fun TranslateIconButton(
    loading: Boolean,
    onClick: () -> Unit
) {
    val transition = rememberInfiniteTransition(label = "achievement-translate-loading")
    val rotation by transition.animateFloat(
        initialValue = 0f,
        targetValue = if (loading) 360f else 0f,
        animationSpec = infiniteRepeatable(
            animation = tween(durationMillis = 950),
            repeatMode = RepeatMode.Restart
        ),
        label = "achievement-translate-rotation"
    )
    // With the animations off the sign of work still has to turn.
    val waiting = if (loading && AppMotion.off) rememberWaitingClock(0.95f) else null
    val pulse by transition.animateFloat(
        initialValue = 0.92f,
        targetValue = if (loading) 1.08f else 0.92f,
        animationSpec = infiniteRepeatable(
            animation = tween(durationMillis = 620),
            repeatMode = RepeatMode.Reverse
        ),
        label = "achievement-translate-pulse"
    )
    Surface(
        modifier = Modifier
            .size(30.dp)
            .scale(if (loading) pulse else 1f)
            .controllerFocus(shape = CircleShape, enabled = !loading)
            .clip(CircleShape)
            .clickable(enabled = !loading, onClick = onClick),
        shape = CircleShape,
        color = MaterialTheme.colorScheme.primary,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.primary.copy(alpha = 0.35f))
    ) {
        Box(
            modifier = Modifier.fillMaxSize(),
            contentAlignment = Alignment.Center
        ) {
            Icon(
                imageVector = Icons.Rounded.Language,
                contentDescription = stringResource(R.string.achievements_translate),
                tint = MaterialTheme.colorScheme.onPrimary,
                modifier = Modifier
                    .size(18.dp)
                    .rotate(if (!loading) 0f else waiting?.let { it.value / 0.95f * 360f } ?: rotation)
            )
        }
    }
}

@Composable
private fun AssistActionChip(
    text: String,
    icon: androidx.compose.ui.graphics.vector.ImageVector,
    loading: Boolean,
    onClick: () -> Unit
) {
    Surface(
        shape = neonPillShape(),
        color = MaterialTheme.colorScheme.surfaceContainerHigh,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.35f)),
        modifier = Modifier
            .controllerFocus(shape = neonPillShape(), enabled = !loading)
            .clip(neonPillShape())
            .clickable(enabled = !loading, onClick = onClick)
    ) {
        Row(
            modifier = Modifier.padding(horizontal = 10.dp, vertical = 6.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(6.dp)
        ) {
            Icon(
                imageVector = icon,
                contentDescription = null,
                tint = MaterialTheme.colorScheme.primary,
                modifier = Modifier.size(16.dp)
            )
            Text(
                text = text,
                style = MaterialTheme.typography.labelMedium.copy(fontWeight = FontWeight.SemiBold),
                color = MaterialTheme.colorScheme.onSurface,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis
            )
        }
    }
}

@Composable
private fun TrophyAssistContent(assistState: TrophyAssistUiState) {
    if (assistState.hintLoading || assistState.translationLoading) {
        TrophyAssistSkeleton(modifier = Modifier.padding(top = 8.dp))
    }
    assistState.hint?.let { result ->
        TrophyAssistResultBlock(
            label = result.title.ifBlank { stringResource(R.string.achievements_hint_title) },
            result = result,
            modifier = Modifier.padding(top = 8.dp)
        )
    }
    assistState.translation?.let { result ->
        TrophyAssistResultBlock(
            label = stringResource(R.string.achievements_translation_title),
            result = result,
            modifier = Modifier.padding(top = 8.dp)
        )
    }
    if (assistState.hasError && !assistState.hintLoading && !assistState.translationLoading) {
        Text(
            text = stringResource(R.string.achievements_assist_error),
            style = MaterialTheme.typography.labelSmall,
            color = MaterialTheme.colorScheme.error,
            modifier = Modifier.padding(top = 8.dp)
        )
    }
}

@Composable
private fun TrophyAssistResultBlock(
    label: String,
    result: AchievementAssistResult,
    modifier: Modifier = Modifier
) {
    Column(
        modifier = modifier.fillMaxWidth(),
        verticalArrangement = Arrangement.spacedBy(3.dp)
    ) {
        Text(
            text = label,
            style = MaterialTheme.typography.labelLarge.copy(fontWeight = FontWeight.Bold),
            color = MaterialTheme.colorScheme.primary
        )
        if (result.title.isNotBlank() && result.title != label) {
            Text(
                text = result.title,
                style = MaterialTheme.typography.bodyMedium.copy(fontWeight = FontWeight.SemiBold),
                color = MaterialTheme.colorScheme.onSurface
            )
        }
        Text(
            text = result.body,
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant
        )
    }
}

@Composable
private fun TrophyAssistSkeleton(modifier: Modifier = Modifier) {
    Column(
        modifier = modifier.fillMaxWidth(),
        verticalArrangement = Arrangement.spacedBy(7.dp)
    ) {
        ShimmerLine(width = 118.dp)
        ShimmerLine(widthFraction = 0.94f)
        ShimmerLine(widthFraction = 0.78f)
        ShimmerLine(widthFraction = 0.56f)
    }
}

@Composable
private fun ShimmerLine(
    modifier: Modifier = Modifier,
    width: androidx.compose.ui.unit.Dp? = null,
    widthFraction: Float = 1f
) {
    val transition = rememberInfiniteTransition(label = "achievement-assist-shimmer")
    val shift by transition.animateFloat(
        initialValue = 0f,
        targetValue = 900f,
        animationSpec = infiniteRepeatable(
            animation = tween(AppMotion.loopMillis(1100)),
            repeatMode = RepeatMode.Restart
        ),
        label = "achievement-assist-shimmer-shift"
    )
    val base = MaterialTheme.colorScheme.surfaceContainerHigh.copy(alpha = 0.58f)
    val highlight = MaterialTheme.colorScheme.onSurface.copy(alpha = 0.10f)
    val lineModifier = if (width != null) {
        modifier.width(width)
    } else {
        modifier.fillMaxWidth(widthFraction.coerceIn(0.1f, 1f))
    }
    Box(
        modifier = lineModifier
            .height(11.dp)
            .clip(neonPillShape())
            .background(
                Brush.linearGradient(
                    colors = listOf(base, highlight, base),
                    start = Offset(shift - 900f, 0f),
                    end = Offset(shift, 0f)
                )
            )
    )
}

@Composable
private fun TrophyUnlockedMark() {
    val color = Color(0xFF34D27A)
    Surface(
        modifier = Modifier.size(26.dp),
        shape = CircleShape,
        color = color.copy(alpha = 0.16f),
        border = BorderStroke(1.dp, color.copy(alpha = 0.42f))
    ) {
        Box(
            modifier = Modifier.fillMaxSize(),
            contentAlignment = Alignment.Center
        ) {
            Icon(
                imageVector = Icons.Rounded.CheckCircle,
                contentDescription = null,
                tint = color,
                modifier = Modifier.size(17.dp)
            )
        }
    }
}

@Composable
private fun TrophyGradePill(
    grade: VitaTrophyGrade,
    unlocked: Boolean
) {
    val color = if (!unlocked) {
        MaterialTheme.colorScheme.outline
    } else {
        when (grade) {
            VitaTrophyGrade.Platinum -> Color(0xFF7AD8FF)
            VitaTrophyGrade.Gold -> Color(0xFFE1AA28)
            VitaTrophyGrade.Silver -> Color(0xFFB9C1CB)
            VitaTrophyGrade.Bronze -> Color(0xFFB8794A)
            VitaTrophyGrade.Unknown -> MaterialTheme.colorScheme.primary
        }
    }
    Surface(
        shape = CircleShape,
        color = color.copy(alpha = if (unlocked) 0.18f else 0.10f),
        border = BorderStroke(1.dp, color.copy(alpha = 0.55f))
    ) {
        Text(
            text = when (grade) {
                VitaTrophyGrade.Platinum -> "P"
                VitaTrophyGrade.Gold -> "G"
                VitaTrophyGrade.Silver -> "S"
                VitaTrophyGrade.Bronze -> "B"
                VitaTrophyGrade.Unknown -> "-"
            },
            style = MaterialTheme.typography.labelLarge.copy(fontWeight = FontWeight.Bold),
            color = color,
            modifier = Modifier.padding(horizontal = 10.dp, vertical = 6.dp)
        )
    }
}

@Composable
private fun EmptyAchievementsState(modifier: Modifier = Modifier) {
    Surface(
        modifier = modifier
            .fillMaxWidth()
            .heightIn(min = 220.dp),
        shape = neonShape(24.dp),
        color = MaterialTheme.colorScheme.surface,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.55f))
    ) {
        Column(
            modifier = Modifier.padding(22.dp),
            verticalArrangement = Arrangement.Center,
            horizontalAlignment = Alignment.CenterHorizontally
        ) {
            Icon(
                imageVector = Icons.Rounded.EmojiEvents,
                contentDescription = null,
                tint = MaterialTheme.colorScheme.primary,
                modifier = Modifier.size(42.dp)
            )
            Text(
                text = stringResource(R.string.achievements_empty_title),
                style = MaterialTheme.typography.titleLarge.copy(fontWeight = FontWeight.SemiBold),
                textAlign = TextAlign.Center,
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(top = 14.dp)
            )
            Text(
                text = stringResource(R.string.achievements_empty_body),
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                textAlign = TextAlign.Center,
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(top = 8.dp)
            )
        }
    }
}
