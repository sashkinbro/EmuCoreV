// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.hub

import androidx.compose.material3.FilterChipDefaults
import androidx.compose.ui.unit.DpSize
import com.sbro.emucorev.ui.common.focusText
import com.sbro.emucorev.ui.common.focusFrame
import androidx.activity.compose.BackHandler
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.core.Animatable
import androidx.compose.animation.core.FastOutSlowInEasing
import androidx.compose.animation.core.LinearEasing
import androidx.compose.animation.core.Spring
import androidx.compose.animation.core.spring
import androidx.compose.animation.core.tween
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.scaleIn
import androidx.compose.animation.scaleOut
import androidx.compose.animation.slideInHorizontally
import androidx.compose.animation.slideOutHorizontally
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.rounded.KeyboardArrowRight
import androidx.compose.material.icons.rounded.Bookmark
import androidx.compose.material.icons.rounded.BookmarkBorder
import androidx.compose.material.icons.rounded.Close
import androidx.compose.material.icons.rounded.Inventory2
import androidx.compose.material.icons.rounded.Refresh
import androidx.compose.material3.FilterChip
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import com.sbro.emucorev.ui.common.premiumFilterChipColors
import com.sbro.emucorev.ui.theme.style.CircularProgressIndicator
import com.sbro.emucorev.ui.theme.style.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.ripple
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.TransformOrigin
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.zIndex
import com.sbro.emucorev.R
import com.sbro.emucorev.ui.common.fadingVerticalScroll
import com.sbro.emucorev.ui.common.gamepadFocusableCard
import com.sbro.emucorev.ui.theme.neon.neonShape
import com.sbro.emucorev.ui.theme.style.Surface
import kotlinx.coroutines.android.awaitFrame

/** What the Hub's ⋮ panel offers: places to go, a refresh, and (on news lists) sorting and filters. */
internal class HubPanelActions(
    val onInstalled: () -> Unit,
    val onSaved: () -> Unit,
    val savedActive: Boolean,
    val onRefresh: () -> Unit,
    val refreshing: Boolean,
    val showFilters: Boolean,
    val sortOrder: HubSortOrder,
    val productFilter: HubProductFilter,
    val featuredOnly: Boolean,
    val hasActiveFilters: Boolean,
    val onSortOrderSelected: (HubSortOrder) -> Unit,
    val onProductFilterSelected: (HubProductFilter) -> Unit,
    val onFeaturedOnlyChanged: (Boolean) -> Unit,
    val onClearFilters: () -> Unit
)

/**
 * The Hub's ⋮ panel: a card that slides in at the top right over a soft scrim, its rows arriving one after
 * another. Going somewhere closes it; sorting and filtering keep it open so several can be changed at once.
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun BoxScope.HubActionsPanel(
    visible: Boolean,
    topInset: Dp,
    actions: HubPanelActions,
    onDismiss: () -> Unit
) {
    BackHandler(enabled = visible, onBack = onDismiss)
    AnimatedVisibility(
        visible = visible,
        enter = fadeIn(tween(200)),
        exit = fadeOut(tween(160)),
        modifier = Modifier.matchParentSize().zIndex(40f)
    ) {
        Box(
            Modifier
                .fillMaxSize()
                .background(Color.Black.copy(alpha = 0.32f))
                .clickable(interactionSource = remember { MutableInteractionSource() }, indication = null, onClick = onDismiss)
        )
    }
    val screenWidth = LocalConfiguration.current.screenWidthDp.dp
    AnimatedVisibility(
        visible = visible,
        enter = slideInHorizontally(spring(dampingRatio = 0.86f, stiffness = Spring.StiffnessMediumLow)) { it / 3 } +
            fadeIn(tween(180)) +
            scaleIn(spring(dampingRatio = 0.86f, stiffness = Spring.StiffnessMediumLow), initialScale = 0.94f, transformOrigin = TransformOrigin(1f, 0f)),
        exit = slideOutHorizontally(tween(180, easing = FastOutSlowInEasing)) { it / 4 } +
            fadeOut(tween(150)) +
            scaleOut(tween(180), targetScale = 0.96f, transformOrigin = TransformOrigin(1f, 0f)),
        modifier = Modifier
            .align(Alignment.TopEnd)
            .zIndex(41f)
            .padding(top = topInset + 8.dp, end = 12.dp, start = 12.dp, bottom = 96.dp)
    ) {
        // Rows arrive one after another; read in the draw phase so the stagger never recomposes.
        val appear = remember { Animatable(0f) }
        LaunchedEffect(Unit) { appear.animateTo(1f, tween(420, easing = LinearEasing)) }
        val shift = with(LocalDensity.current) { 22.dp.toPx() }
        val stagger: (Int) -> Modifier = { index ->
            Modifier.graphicsLayer {
                val p = ((appear.value * 420f - index * 38f) / 220f).coerceIn(0f, 1f)
                val eased = 1f - (1f - p) * (1f - p)
                alpha = eased
                translationX = (1f - eased) * shift
            }
        }
        val firstRow = remember { FocusRequester() }
        LaunchedEffect(Unit) {
            awaitFrame()
            val _ = runCatching { firstRow.requestFocus() }
        }
        // The Hub's own card colours and outline, so the panel reads as part of the page.
        Surface(
            modifier = Modifier.widthIn(max = minOf(280.dp, screenWidth - 24.dp)),
            shape = neonShape(22.dp),
            color = MaterialTheme.colorScheme.surface,
            border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.7f)),
            shadowElevation = 10.dp
        ) {
            Column(
                modifier = Modifier
                    .heightIn(max = LocalConfiguration.current.screenHeightDp.dp)
                    .fadingVerticalScroll(rememberScrollState(), edgeAlpha = 0f)
                    .padding(horizontal = 8.dp, vertical = 6.dp),
                verticalArrangement = Arrangement.spacedBy(2.dp)
            ) {
                Row(verticalAlignment = Alignment.CenterVertically, modifier = stagger(0).padding(start = 10.dp)) {
                    Text(
                        text = stringResource(R.string.hub_title_short),
                        style = MaterialTheme.typography.titleSmall,
                        fontWeight = FontWeight.Bold,
                        modifier = Modifier.weight(1f)
                    )
                    IconButton(onClick = onDismiss, modifier = Modifier.size(40.dp)) {
                        Icon(Icons.Rounded.Close, contentDescription = stringResource(R.string.hub_close), modifier = Modifier.size(20.dp))
                    }
                }
                PanelRow(
                    icon = Icons.Rounded.Inventory2,
                    label = stringResource(R.string.store_installed_title),
                    modifier = stagger(1).focusRequester(firstRow),
                    onClick = { onDismiss(); actions.onInstalled() }
                )
                PanelRow(
                    icon = if (actions.savedActive) Icons.Rounded.Bookmark else Icons.Rounded.BookmarkBorder,
                    label = stringResource(R.string.hub_tab_favorites),
                    active = actions.savedActive,
                    modifier = stagger(2),
                    onClick = { onDismiss(); actions.onSaved() }
                )
                PanelRow(
                    icon = Icons.Rounded.Refresh,
                    label = stringResource(R.string.hub_refresh),
                    busy = actions.refreshing,
                    modifier = stagger(3),
                    onClick = { if (!actions.refreshing) { onDismiss(); actions.onRefresh() } }
                )
                if (actions.showFilters) {
                    HorizontalDivider(modifier = stagger(4).padding(vertical = 6.dp, horizontal = 6.dp))
                    PanelSectionTitle(stringResource(R.string.hub_sort_by), stagger(5))
                    FlowRow(
                        modifier = stagger(6).padding(horizontal = 6.dp),
                        horizontalArrangement = Arrangement.spacedBy(8.dp)
                    ) {
                        HubSortOrder.entries.forEach { option ->
                            FilterChip(
                                colors = premiumFilterChipColors(),
                                modifier = Modifier.focusFrame(neonShape(12.dp), visibleSize = DpSize(Dp.Infinity, FilterChipDefaults.Height), outlined = actions.sortOrder == option),
                                selected = actions.sortOrder == option,
                                onClick = { actions.onSortOrderSelected(option) },
                                label = { Text(option.label()) },
                                shape = neonShape(12.dp)
                            )
                        }
                    }
                    PanelSectionTitle(stringResource(R.string.hub_filter_by), stagger(7))
                    val featuredInteraction = remember { MutableInteractionSource() }
                    Row(
                        verticalAlignment = Alignment.CenterVertically,
                        modifier = stagger(8)
                            .fillMaxWidth()
                            .gamepadFocusableCard(shape = neonShape(16.dp), interactionSource = featuredInteraction, addFocusTarget = false, showIdleBorder = false)
                            .clickable(interactionSource = featuredInteraction, indication = ripple()) { actions.onFeaturedOnlyChanged(!actions.featuredOnly) }
                            .padding(horizontal = 10.dp, vertical = 4.dp)
                    ) {
                        Text(
                            text = stringResource(R.string.hub_featured_only),
                            style = MaterialTheme.typography.bodyLarge,
                            modifier = Modifier.weight(1f)
                        )
                        Switch(checked = actions.featuredOnly, onCheckedChange = null)
                    }
                    FlowRow(
                        modifier = stagger(9).padding(horizontal = 6.dp),
                        horizontalArrangement = Arrangement.spacedBy(8.dp)
                    ) {
                        HubProductFilter.entries.forEach { option ->
                            FilterChip(
                                colors = premiumFilterChipColors(),
                                modifier = Modifier.focusFrame(neonShape(12.dp), visibleSize = DpSize(Dp.Infinity, FilterChipDefaults.Height), outlined = actions.productFilter == option),
                                selected = actions.productFilter == option,
                                onClick = { actions.onProductFilterSelected(option) },
                                label = { Text(option.label()) },
                                shape = neonShape(12.dp)
                            )
                        }
                    }
                    AnimatedVisibility(visible = actions.hasActiveFilters, modifier = stagger(10)) {
                        TextButton(onClick = actions.onClearFilters, modifier = Modifier.fillMaxWidth().focusText()) {
                            Text(stringResource(R.string.hub_clear_filters), fontWeight = FontWeight.SemiBold)
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun PanelRow(
    icon: ImageVector,
    label: String,
    modifier: Modifier = Modifier,
    active: Boolean = false,
    busy: Boolean = false,
    onClick: () -> Unit
) {
    val scheme = MaterialTheme.colorScheme
    val shape = neonShape(18.dp)
    val interaction = remember { MutableInteractionSource() }
    Row(
        verticalAlignment = Alignment.CenterVertically,
        modifier = modifier
            .fillMaxWidth()
            // One focus stop per row: the click is the focus target, the card only draws the highlight.
            .gamepadFocusableCard(shape = shape, interactionSource = interaction, addFocusTarget = false, showIdleBorder = false)
            .background(if (active) scheme.primary.copy(alpha = 0.12f) else Color.Transparent, shape)
            .clickable(interactionSource = interaction, indication = ripple(), onClick = onClick)
            .padding(horizontal = 8.dp, vertical = 6.dp)
    ) {
        Box(
            modifier = Modifier
                .size(34.dp)
                .background(scheme.primary.copy(alpha = if (active) 0.22f else 0.12f), neonShape(12.dp)),
            contentAlignment = Alignment.Center
        ) {
            if (busy) {
                CircularProgressIndicator(modifier = Modifier.size(20.dp), strokeWidth = 2.dp, color = scheme.primary)
            } else {
                Icon(icon, contentDescription = null, tint = scheme.primary, modifier = Modifier.size(19.dp))
            }
        }
        Spacer(Modifier.width(12.dp))
        Text(
            text = label,
            style = MaterialTheme.typography.bodyLarge,
            fontWeight = if (active) FontWeight.Bold else FontWeight.Medium,
            color = if (active) scheme.primary else scheme.onSurface,
            modifier = Modifier.weight(1f)
        )
        Icon(
            Icons.AutoMirrored.Rounded.KeyboardArrowRight,
            contentDescription = null,
            tint = scheme.onSurfaceVariant.copy(alpha = 0.7f),
            modifier = Modifier.size(20.dp)
        )
    }
}

@Composable
private fun PanelSectionTitle(text: String, modifier: Modifier) {
    Text(
        text = text,
        style = MaterialTheme.typography.labelLarge,
        color = MaterialTheme.colorScheme.primary,
        modifier = modifier.padding(start = 10.dp, top = 4.dp)
    )
}
