// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.playtime

import androidx.compose.foundation.lazy.LazyListState
import com.sbro.emucorev.ui.common.formatPlayDuration
import com.sbro.emucorev.ui.common.FadingLazyRow
import com.sbro.emucorev.ui.theme.neon.NeonRed
import com.sbro.emucorev.ui.theme.neon.NeonYellow
import com.sbro.emucorev.ui.theme.neon.LocalNeonTheme
import androidx.compose.foundation.layout.wrapContentWidth
import androidx.compose.ui.unit.sp
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Brush
import com.sbro.emucorev.ui.common.controllerFocus
import com.sbro.emucorev.ui.theme.neon.neonChipShape
import androidx.compose.foundation.gestures.animateScrollBy
import androidx.compose.runtime.derivedStateOf
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import com.sbro.emucorev.tv.TvPageStart
import com.sbro.emucorev.ui.common.tvChosen
import com.sbro.emucorev.ui.common.tvFocusGroup
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.asPaddingValues
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsIgnoringVisibility
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.lazy.items
import com.sbro.emucorev.ui.theme.neon.neonPillShape
import com.sbro.emucorev.ui.theme.neon.neonShape
import com.sbro.emucorev.ui.theme.neon.neonShapeCorners
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.QueryStats
import androidx.compose.material.icons.rounded.Refresh
import androidx.compose.material.icons.rounded.Schedule
import androidx.compose.material.icons.rounded.SportsEsports
import com.sbro.emucorev.ui.theme.style.FilterChip
import androidx.compose.material3.FilterChipDefaults
import androidx.compose.material3.Icon
import com.sbro.emucorev.ui.theme.style.IconButton
import androidx.compose.material3.MaterialTheme
import com.sbro.emucorev.ui.theme.style.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.withFrameNanos
import com.sbro.emucorev.ui.settings.centeredTabScrollDelta
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.viewmodel.compose.viewModel
import com.sbro.emucorev.R
import com.sbro.emucorev.core.PlayTimeSession
import com.sbro.emucorev.ui.common.LocalImage
import com.sbro.emucorev.ui.common.GameCoverArt
import com.sbro.emucorev.ui.common.ScreenTopBar
import com.sbro.emucorev.ui.common.PremiumLoadingAnimation
import com.sbro.emucorev.ui.theme.CardContentPadding
import com.sbro.emucorev.ui.theme.ScreenContentBottomPadding
import com.sbro.emucorev.ui.theme.ScreenHorizontalPadding
import java.text.DateFormat
import java.util.Date
import com.sbro.emucorev.ui.common.FadingLazyColumn

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun PlayTimeScreen(
    focusTitleId: String? = null,
    onMenuClick: (() -> Unit)? = null,
    onBackClick: (() -> Unit)? = null,
    viewModel: PlayTimeViewModel = viewModel()
) {
    val uiState by viewModel.uiState.collectAsState()
    val topInset = WindowInsets.statusBarsIgnoringVisibility.asPaddingValues().calculateTopPadding()

    LaunchedEffect(focusTitleId) {
        viewModel.refresh(focusTitleId)
    }

    // A TV starts at the game the page was opened for.
    val selectorState = rememberLazyListState()
    val selectedFocus = remember { FocusRequester() }
    val selectedKey = uiState.gameStats.firstOrNull { it.titleId.equals(uiState.selectedTitleId, ignoreCase = true) }?.titleId
    val selectedShown by remember(selectedKey) {
        derivedStateOf { selectedKey == null || selectorState.layoutInfo.visibleItemsInfo.any { it.key == selectedKey } }
    }
    TvPageStart(loading = uiState.isLoading || !selectedShown) { selectedFocus.requestFocus() }

    FadingLazyColumn(
        modifier = Modifier
            .fillMaxSize()
            .background(MaterialTheme.colorScheme.background)
            .navigationBarsPadding(),
        contentPadding = PaddingValues(
            top = topInset,
            bottom = ScreenContentBottomPadding
        ),
        verticalArrangement = Arrangement.spacedBy(14.dp)
    ) {
        item {
            PlayTimeTopBar(
                onMenuClick = onMenuClick,
                onBackClick = onBackClick,
                onRefreshClick = { viewModel.refresh(uiState.selectedTitleId ?: focusTitleId) },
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
        } else {
            item {
                GameSelector(
                    games = uiState.gameStats,
                    selectedTitleId = uiState.selectedTitleId,
                    showAllGames = focusTitleId == null,
                    onSelect = viewModel::selectGame,
                    listState = selectorState,
                    selectedFocus = selectedFocus
                )
            }

            item {
                SummaryGrid(
                    uiState = uiState,
                    modifier = Modifier.padding(horizontal = ScreenHorizontalPadding)
                )
            }

            // Signed in, the profile can hold play time from other devices without any session on this one.
            if (uiState.visibleSessions.isEmpty() && (uiState.selectedTitleId != null || uiState.totalMs <= 0L)) {
                item {
                    EmptyPlayTimeState(
                        body = stringResource(
                            if (uiState.selectedTitleId == null) {
                                R.string.play_time_no_sessions_body
                            } else {
                                R.string.play_time_no_game_sessions_body
                            }
                        ),
                        modifier = Modifier.padding(horizontal = ScreenHorizontalPadding)
                    )
                }
            } else {
                if (uiState.selectedTitleId == null) {
                    item {
                        PlayTimeSection(
                            title = stringResource(R.string.play_time_daily_chart),
                            modifier = Modifier.padding(horizontal = ScreenHorizontalPadding)
                        ) {
                            DayChart(days = uiState.dayStats)
                        }
                    }
                    item {
                        PlayTimeSection(
                            title = stringResource(R.string.play_time_games_chart),
                            modifier = Modifier.padding(horizontal = ScreenHorizontalPadding)
                        ) {
                            GameTotalsChart(games = uiState.gameStats.filter { it.totalMs > 0L }.take(6))
                        }
                    }
                }
                if (uiState.visibleSessions.isNotEmpty()) item {
                    PlayTimeSection(
                        title = stringResource(R.string.play_time_recent_sessions),
                        modifier = Modifier.padding(horizontal = ScreenHorizontalPadding)
                    ) {
                        Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
                            // Totals cover the whole account; only a device-only log needs this hint.
                            if (uiState.source == PlayTimeSource.Profile && !uiState.hasProfileSessions) {
                                Text(
                                    text = stringResource(R.string.play_time_device_sessions_note),
                                    style = MaterialTheme.typography.bodySmall,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant
                                )
                            }
                            uiState.visibleSessions.take(18).forEach { session ->
                                SessionRow(session = session)
                            }
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun PlayTimeTopBar(
    onMenuClick: (() -> Unit)?,
    onBackClick: (() -> Unit)?,
    onRefreshClick: () -> Unit,
    modifier: Modifier = Modifier
) {
    ScreenTopBar(
        title = stringResource(R.string.play_time_title),
        onBackClick = onBackClick,
        onMenuClick = onMenuClick,
        modifier = modifier,
        actions = {
            IconButton(onClick = onRefreshClick) {
                Icon(
                    imageVector = Icons.Rounded.Refresh,
                    contentDescription = stringResource(R.string.library_refresh),
                    tint = MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
        }
    )
}

@Composable
private fun GameSelector(
    games: List<PlayTimeGameStats>,
    selectedTitleId: String?,
    showAllGames: Boolean,
    onSelect: (String?) -> Unit,
    listState: LazyListState,
    selectedFocus: FocusRequester
) {
    val gameIds = games.map { it.titleId }
    fun Modifier.chosen(chosen: Boolean) = if (chosen) tvChosen(true).focusRequester(selectedFocus) else this
    LaunchedEffect(selectedTitleId, gameIds, showAllGames) {
        if (gameIds.isEmpty() && !showAllGames) return@LaunchedEffect
        val gameIndex = gameIds.indexOfFirst { it.equals(selectedTitleId, ignoreCase = true) }
        val selectedIndex = if (gameIndex >= 0) gameIndex + (if (showAllGames) 1 else 0) else 0
        var selectedItem = listState.layoutInfo.visibleItemsInfo.firstOrNull { it.index == selectedIndex }
        if (selectedItem == null) {
            listState.scrollToItem(selectedIndex)
            withFrameNanos { }
            selectedItem = listState.layoutInfo.visibleItemsInfo.firstOrNull { it.index == selectedIndex }
        }
        selectedItem?.let { item ->
            val layout = listState.layoutInfo
            val delta = centeredTabScrollDelta(item.offset, item.size,
                layout.viewportStartOffset, layout.viewportEndOffset)
            if (kotlin.math.abs(delta) > 1f) listState.animateScrollBy(delta)
        }
    }
    Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
        Text(
            text = stringResource(R.string.play_time_filter_game),
            style = MaterialTheme.typography.titleLarge.copy(fontWeight = FontWeight.SemiBold),
            color = MaterialTheme.colorScheme.onBackground,
            modifier = Modifier.padding(horizontal = ScreenHorizontalPadding)
        )
        FadingLazyRow(
            modifier = Modifier.tvFocusGroup(),
            state = listState,
            horizontalArrangement = Arrangement.spacedBy(10.dp),
            contentPadding = PaddingValues(horizontal = ScreenHorizontalPadding)
        ) {
            if (showAllGames) {
                item {
                    FilterChip(
                        modifier = Modifier.chosen(selectedTitleId == null),
                        shape = neonChipShape(),
                        selected = selectedTitleId == null,
                        onClick = { onSelect(null) },
                        colors = FilterChipDefaults.filterChipColors(
                            selectedContainerColor = MaterialTheme.colorScheme.secondaryContainer,
                            selectedLabelColor = MaterialTheme.colorScheme.onSecondaryContainer
                        ),
                        label = { Text(stringResource(R.string.play_time_all_games)) },
                        leadingIcon = {
                            Icon(Icons.Rounded.QueryStats, contentDescription = null)
                        }
                    )
                }
            }
            items(games, key = { it.titleId }) { game ->
                GameSelectorCard(
                    game = game,
                    selected = game.titleId.equals(selectedTitleId, ignoreCase = true),
                    onClick = { onSelect(game.titleId) },
                    modifier = Modifier.chosen(game.titleId.equals(selectedTitleId, ignoreCase = true))
                )
            }
        }
    }
}

@Composable
private fun GameSelectorCard(
    game: PlayTimeGameStats,
    selected: Boolean,
    onClick: () -> Unit,
    modifier: Modifier = Modifier
) {
    Surface(
        modifier = modifier.controllerFocus(shape = neonShape(18.dp), outlined = selected),
        onClick = onClick,
        shape = neonShape(18.dp),
        color = if (selected) MaterialTheme.colorScheme.primaryContainer.copy(alpha = 0.55f) else MaterialTheme.colorScheme.surface,
        border = BorderStroke(
            if (selected) 2.dp else 1.dp,
            if (selected) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.58f)
        )
    ) {
        Row(
            modifier = Modifier.padding(10.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(10.dp)
        ) {
            Surface(
                modifier = Modifier.size(width = 46.dp, height = 69.dp),
                shape = androidx.compose.ui.graphics.RectangleShape,
                color = androidx.compose.ui.graphics.Color.Transparent
            ) {
                GameCoverArt(
                    titleId = game.titleId,
                    fallbackIconPath = game.iconPath,
                    contentDescription = game.title,
                    fallbackTitle = game.title,
                    modifier = Modifier.fillMaxSize()
                )
            }
            Column(modifier = Modifier.widthIn(min = 150.dp, max = 190.dp)) {
                Text(
                    text = game.title,
                    style = MaterialTheme.typography.labelLarge.copy(fontWeight = FontWeight.SemiBold),
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
                Text(
                    text = formatDuration(game.totalMs),
                    style = MaterialTheme.typography.labelMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
        }
    }
}

@Composable
private fun SummaryGrid(
    uiState: PlayTimeUiState,
    modifier: Modifier = Modifier
) {
    Row(
        modifier = modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.spacedBy(10.dp)
    ) {
        SummaryTile(
            label = stringResource(R.string.play_time_total_time),
            value = formatDuration(uiState.totalMs),
            modifier = Modifier.weight(1f)
        )
        SummaryTile(
            label = stringResource(R.string.play_time_sessions),
            value = uiState.sessionCount.toString(),
            modifier = Modifier.weight(1f)
        )
        SummaryTile(
            label = stringResource(R.string.play_time_games_played),
            value = uiState.gamesPlayedCount.toString(),
            modifier = Modifier.weight(1f)
        )
    }
}

@Composable
private fun SummaryTile(
    label: String,
    value: String,
    modifier: Modifier = Modifier
) {
    Surface(
        modifier = modifier.heightIn(min = 92.dp),
        shape = neonShape(20.dp),
        color = MaterialTheme.colorScheme.surface,
        tonalElevation = 2.dp,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.55f))
    ) {
        Column(
            modifier = Modifier.padding(14.dp),
            verticalArrangement = Arrangement.spacedBy(6.dp)
        ) {
            Icon(
                imageVector = Icons.Rounded.Schedule,
                contentDescription = null,
                tint = MaterialTheme.colorScheme.primary,
                modifier = Modifier.size(20.dp)
            )
            Text(
                text = value,
                style = MaterialTheme.typography.titleMedium.copy(fontWeight = FontWeight.Bold),
                color = MaterialTheme.colorScheme.onSurface,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis
            )
            Text(
                text = label,
                style = MaterialTheme.typography.labelSmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                maxLines = 2,
                overflow = TextOverflow.Ellipsis
            )
        }
    }
}

@Composable
private fun PlayTimeSection(
    title: String,
    modifier: Modifier = Modifier,
    content: @Composable () -> Unit
) {
    val neon = LocalNeonTheme.current
    Column(
        modifier = modifier,
        verticalArrangement = Arrangement.spacedBy(10.dp)
    ) {
        Text(
            text = if (neon) title.uppercase() else title,
            style = MaterialTheme.typography.titleLarge.copy(
                fontWeight = FontWeight.SemiBold,
                letterSpacing = if (neon) 1.2.sp else MaterialTheme.typography.titleLarge.letterSpacing
            ),
            color = if (neon) NeonYellow else MaterialTheme.colorScheme.onBackground
        )
        if (neon) {
            Box(
                modifier = Modifier.fillMaxWidth().height(1.dp).background(
                    Brush.horizontalGradient(listOf(NeonRed, NeonYellow, Color.Transparent))
                )
            )
        }
        Surface(
            modifier = Modifier.fillMaxWidth(),
            shape = neonShape(24.dp),
            color = MaterialTheme.colorScheme.surface,
            tonalElevation = 2.dp,
            border = if (neon) BorderStroke(1.dp, NeonYellow.copy(alpha = 0.14f)) else null
        ) {
            Column(
                modifier = Modifier.padding(CardContentPadding),
                verticalArrangement = Arrangement.spacedBy(12.dp)
            ) {
                content()
            }
        }
    }
}

@Composable
private fun DayChart(days: List<PlayTimeDayStats>) {
    val maxValue = days.maxOfOrNull { it.totalMs }?.coerceAtLeast(1L) ?: 1L
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .height(150.dp),
        horizontalArrangement = Arrangement.spacedBy(7.dp),
        verticalAlignment = Alignment.Bottom
    ) {
        days.forEachIndexed { index, day ->
            val fraction = (day.totalMs.toFloat() / maxValue.toFloat()).coerceIn(0f, 1f)
            Column(
                modifier = Modifier.weight(1f),
                horizontalAlignment = Alignment.CenterHorizontally,
                verticalArrangement = Arrangement.spacedBy(6.dp)
            ) {
                Box(
                    modifier = Modifier
                        .weight(1f)
                        .fillMaxWidth(),
                    contentAlignment = Alignment.BottomCenter
                ) {
                    Box(
                        modifier = Modifier
                            .fillMaxWidth(0.68f)
                            .fillMaxHeight(if (day.totalMs > 0L) fraction.coerceAtLeast(0.06f) else 0.02f)
                            .clip(neonShapeCorners(topStart = 7.dp, topEnd = 7.dp))
                            .background(
                                if (day.totalMs > 0L) MaterialTheme.colorScheme.primary
                                else MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.35f)
                            )
                    )
                }
                // Every other label keeps 14 dates readable on a phone; today always shows, and the date
                // next to it is left out so the wider "today" label never runs into it. The last label grows
                // leftwards instead of being cut off at the card's edge.
                val showLabel = index == days.lastIndex || ((days.lastIndex - index) % 2 == 0 && index < days.lastIndex - 2)
                Text(
                    text = if (showLabel) day.label.displayText() else "",
                    modifier = if (index == days.lastIndex) {
                        Modifier.wrapContentWidth(Alignment.End, unbounded = true)
                    } else {
                        Modifier
                    },
                    style = MaterialTheme.typography.labelSmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    maxLines = 1,
                    softWrap = false,
                    overflow = TextOverflow.Visible
                )
            }
        }
    }
}

@Composable
private fun GameTotalsChart(games: List<PlayTimeGameStats>) {
    if (games.isEmpty()) {
        Text(
            text = stringResource(R.string.play_time_no_sessions_body),
            color = MaterialTheme.colorScheme.onSurfaceVariant
        )
        return
    }
    val maxValue = games.maxOf { it.totalMs }.coerceAtLeast(1L)
    Column(verticalArrangement = Arrangement.spacedBy(12.dp)) {
        games.forEach { game ->
            val fraction = (game.totalMs.toFloat() / maxValue.toFloat()).coerceIn(0.04f, 1f)
            Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Text(
                        text = game.title,
                        style = MaterialTheme.typography.labelLarge.copy(fontWeight = FontWeight.SemiBold),
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                        modifier = Modifier.weight(1f)
                    )
                    Text(
                        text = formatDuration(game.totalMs),
                        style = MaterialTheme.typography.labelMedium,
                        color = MaterialTheme.colorScheme.onSurfaceVariant
                    )
                }
                Box(
                    modifier = Modifier
                        .fillMaxWidth()
                        .height(10.dp)
                        .clip(neonPillShape())
                        .background(MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.55f))
                ) {
                    Box(
                        modifier = Modifier
                            .fillMaxWidth(fraction)
                            .fillMaxHeight()
                            .clip(neonPillShape())
                            .background(MaterialTheme.colorScheme.primary)
                    )
                }
            }
        }
    }
}

@Composable
private fun SessionRow(session: PlayTimeSession) {
    val configuration = LocalConfiguration.current
    val locale = remember(configuration) { configuration.locales.get(0) }
    val dateFormat = remember(locale) { DateFormat.getDateTimeInstance(DateFormat.MEDIUM, DateFormat.SHORT, locale) }
    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = neonShape(16.dp),
        color = MaterialTheme.colorScheme.surface,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.42f))
    ) {
        Row(
            modifier = Modifier.padding(horizontal = 14.dp, vertical = 12.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(12.dp)
        ) {
            Icon(
                imageVector = Icons.Rounded.SportsEsports,
                contentDescription = null,
                tint = MaterialTheme.colorScheme.primary,
                modifier = Modifier.size(22.dp)
            )
            Column(modifier = Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                Text(
                    text = session.title,
                    style = MaterialTheme.typography.bodyMedium.copy(fontWeight = FontWeight.SemiBold),
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
                Text(
                    text = dateFormat.format(Date(session.startedAt)),
                    style = MaterialTheme.typography.labelMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
            }
            Text(
                text = formatDuration(session.effectiveDurationMs()),
                style = MaterialTheme.typography.labelLarge.copy(fontWeight = FontWeight.SemiBold),
                color = MaterialTheme.colorScheme.primary
            )
        }
    }
}

@Composable
private fun EmptyPlayTimeState(
    body: String = stringResource(R.string.play_time_no_sessions_body),
    modifier: Modifier = Modifier
) {
    Surface(
        modifier = modifier.fillMaxWidth(),
        shape = neonShape(24.dp),
        color = MaterialTheme.colorScheme.surface,
        tonalElevation = 2.dp,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.58f))
    ) {
        Column(
            modifier = Modifier.padding(24.dp),
            horizontalAlignment = Alignment.CenterHorizontally,
            verticalArrangement = Arrangement.spacedBy(10.dp)
        ) {
            Icon(
                imageVector = Icons.Rounded.QueryStats,
                contentDescription = null,
                tint = MaterialTheme.colorScheme.primary,
                modifier = Modifier.size(42.dp)
            )
            Text(
                text = stringResource(R.string.play_time_no_sessions_title),
                modifier = Modifier.fillMaxWidth(),
                style = MaterialTheme.typography.titleMedium.copy(fontWeight = FontWeight.Bold),
                textAlign = TextAlign.Center
            )
            Text(
                text = body,
                modifier = Modifier.fillMaxWidth(),
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                textAlign = TextAlign.Center
            )
        }
    }
}

// Localized units (г/хв in uk, ч/мин in ru, …) like the other play-time labels of the app.
@Composable
private fun formatDuration(durationMs: Long): String = formatPlayDuration(durationMs)

@Composable
private fun PlayTimeDayLabel.displayText(): String {
    return when (this) {
        PlayTimeDayLabel.Today -> stringResource(R.string.play_time_today)
        PlayTimeDayLabel.Yesterday -> stringResource(R.string.play_time_yesterday)
        is PlayTimeDayLabel.Date -> text
    }
}
