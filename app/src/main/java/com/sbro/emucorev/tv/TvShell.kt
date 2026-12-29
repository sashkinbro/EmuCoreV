// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.tv

import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.activity.compose.BackHandler
import androidx.annotation.DrawableRes
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.core.animateDpAsState
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.tween
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.focusGroup
import androidx.compose.foundation.gestures.BringIntoViewSpec
import androidx.compose.foundation.gestures.LocalBringIntoViewSpec
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.relocation.BringIntoViewRequester
import androidx.compose.foundation.relocation.bringIntoViewRequester
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.focus.FocusDirection
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusProperties
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.input.key.onPreviewKeyEvent
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.sbro.emucorev.R
import com.sbro.emucorev.core.TvUiMetrics
import com.sbro.emucorev.ui.common.fadingVerticalScroll
import com.sbro.emucorev.ui.common.focusFrame
import com.sbro.emucorev.ui.common.rememberDebouncedClick
import com.sbro.emucorev.ui.theme.style.Surface

/** One row of the TV menu. */
class TvMenuItem(
    val icon: ImageVector,
    val label: String,
    val selected: Boolean = false,
    val destructive: Boolean = false,
    val onClick: () -> Unit
)

/** Rows of the TV menu under one heading. */
class TvMenuSection(val title: String, val items: List<TvMenuItem>)

/**
 * The frame of every top-level screen on a TV: the page over the whole width, and at its left a strip of
 * icons that opens into the full menu, over the page, while the focus is in it.
 *
 * A page gets the focus as soon as it has something to focus. Back goes from the page to the menu, from the
 * menu to the previous page, and from the library out of the app.
 */
@Composable
fun TvShell(
    sections: List<TvMenuSection>,
    menuEnabled: Boolean,
    @DrawableRes logo: Int,
    itemShape: Shape,
    content: @Composable () -> Unit
) {
    val configuration = LocalConfiguration.current
    val stripWidth = TvUiMetrics.navigationWidthDp(configuration.screenWidthDp).dp
    val menuWidth = TvUiMetrics.navigationExpandedWidthDp(configuration.screenWidthDp).dp
    val safeHorizontal = TvUiMetrics.safeHorizontalDp(configuration.screenWidthDp).dp
    val safeVertical = TvUiMetrics.safeVerticalDp(configuration.screenHeightDp).dp
    val menuFocus = remember { FocusRequester() }
    var inMenu by remember { mutableStateOf(false) }
    var inContent by remember { mutableStateOf(false) }
    // The frame put the focus in the menu, as the page had nothing to focus yet, and no key was pressed since.
    var waitingInMenu by remember { mutableStateOf(false) }

    BackHandler(enabled = menuEnabled && inContent && !inMenu) { val _ = runCatching { menuFocus.requestFocus() } }

    Box(Modifier.fillMaxSize().background(MaterialTheme.colorScheme.background)) {
        PageFocusArea(
            modifier = Modifier
                .fillMaxSize()
                .padding(
                    start = if (menuEnabled) stripWidth else 0.dp,
                    end = if (menuEnabled) safeHorizontal else 0.dp,
                    top = if (menuEnabled) safeVertical else 0.dp
                ),
            elsewhere = { inMenu && !waitingInMenu },
            // On a page with nothing to press, the menu is where the remote can go.
            onNothing = { if (menuEnabled) waitingInMenu = runCatching { menuFocus.requestFocus() }.getOrDefault(false) },
            onFocusChanged = { inContent = it }
        ) { content() }
        if (menuEnabled) {
            val shade by animateFloatAsState(if (inMenu) 1f else 0f, tween(MENU_MILLIS), label = "tvMenuShade")
            Box(
                Modifier
                    .fillMaxSize()
                    .drawBehind {
                        if (shade > 0f) {
                            drawRect(
                                Brush.horizontalGradient(
                                    0f to Color.Black.copy(alpha = 0.72f * shade),
                                    0.55f to Color.Black.copy(alpha = 0.55f * shade),
                                    1f to Color.Black.copy(alpha = 0.25f * shade)
                                )
                            )
                        }
                    }
            )
            val width by animateDpAsState(if (inMenu) menuWidth else stripWidth, tween(MENU_MILLIS), label = "tvMenuWidth")
            TvMenu(
                sections = sections,
                expanded = inMenu,
                logo = logo,
                itemShape = itemShape,
                focus = menuFocus,
                modifier = Modifier
                    .width(width)
                    .fillMaxHeight()
                    .onFocusChanged {
                        inMenu = it.hasFocus
                        if (!it.hasFocus) waitingInMenu = false
                    }
                    .onPreviewKeyEvent {
                        waitingInMenu = false
                        false
                    }
            )
        }
    }
}

@OptIn(ExperimentalFoundationApi::class)
@Composable
private fun TvMenu(
    sections: List<TvMenuSection>,
    expanded: Boolean,
    @DrawableRes logo: Int,
    itemShape: Shape,
    focus: FocusRequester,
    modifier: Modifier
) {
    val configuration = LocalConfiguration.current
    val safeVertical = TvUiMetrics.safeVerticalDp(configuration.screenHeightDp).dp
    val margin = with(LocalDensity.current) { 56.dp.toPx() }
    val bringIntoView = remember(margin) { MarginBringIntoView(margin) }
    val selectedInView = remember { BringIntoViewRequester() }
    // The strip shows where the page belongs even when its row is far down the menu.
    LaunchedEffect(expanded) { if (!expanded) selectedInView.bringIntoView() }
    val background by animateFloatAsState(if (expanded) 1f else 0f, tween(MENU_MILLIS), label = "tvMenuBackground")
    val surface = MaterialTheme.colorScheme.surface
    Column(
        modifier
            .drawBehind { if (background > 0f) drawRect(surface.copy(alpha = background)) }
            // The menu is entered sideways only, and always at the row of the open page.
            .focusProperties {
                onEnter = {
                    if (requestedFocusDirection == FocusDirection.Up || requestedFocusDirection == FocusDirection.Down) {
                        cancelFocusChange()
                    } else {
                        focus.requestFocus()
                    }
                }
            }
            .focusGroup()
            .padding(start = 14.dp, end = 10.dp)
    ) {
        Row(
            Modifier.padding(top = safeVertical + 4.dp, bottom = 10.dp).height(44.dp),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Box(Modifier.size(48.dp), contentAlignment = Alignment.Center) {
                Image(painterResource(logo), contentDescription = null, modifier = Modifier.size(40.dp).clip(CircleShape))
            }
            MenuText(expanded) {
                Text(
                    stringResource(R.string.app_name_emucorev),
                    style = MaterialTheme.typography.titleLarge,
                    color = MaterialTheme.colorScheme.onSurface,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.padding(start = 12.dp)
                )
            }
        }
        CompositionLocalProvider(LocalBringIntoViewSpec provides bringIntoView) {
            Column(
                Modifier.weight(1f).fadingVerticalScroll(rememberScrollState()).padding(top = 4.dp, bottom = safeVertical + 8.dp),
                verticalArrangement = Arrangement.spacedBy(6.dp)
            ) {
                sections.forEachIndexed { index, section ->
                    if (index > 0) {
                        HorizontalDivider(
                            Modifier.padding(vertical = 6.dp),
                            color = MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.45f)
                        )
                    }
                    section.items.forEach { item ->
                        TvMenuRow(
                            item = item,
                            expanded = expanded,
                            shape = itemShape,
                            modifier = if (item.selected) {
                                Modifier.bringIntoViewRequester(selectedInView).focusRequester(focus)
                            } else {
                                Modifier
                            }
                        )
                    }
                }
            }
        }
    }
}

/** The menu is on the side the text starts from; this is the way from it to the page. */
@Composable
internal fun awayFromMenu(): FocusDirection =
    if (LocalLayoutDirection.current == LayoutDirection.Rtl) FocusDirection.Left else FocusDirection.Right

@Composable
private fun TvMenuRow(item: TvMenuItem, expanded: Boolean, shape: Shape, modifier: Modifier) {
    val focusManager = LocalFocusManager.current
    val fromMenu = awayFromMenu()
    // The row of the open page leads back to it.
    val onClick = { if (item.selected) { val _ = focusManager.moveFocus(fromMenu) } else item.onClick() }
    val colors = MaterialTheme.colorScheme
    val tint = when {
        item.destructive -> colors.error
        item.selected -> colors.primary
        else -> colors.onSurfaceVariant
    }
    Surface(
        modifier = modifier
            .fillMaxWidth()
            .height(48.dp)
            .focusFrame(shape)
            .semantics { contentDescription = item.label }
            .clickable(interactionSource = null, indication = null, onClick = rememberDebouncedClick(onClick = onClick)),
        shape = shape,
        color = if (item.selected) colors.primary.copy(alpha = 0.18f) else Color.Transparent,
        contentColor = colors.onSurface
    ) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Box(Modifier.size(48.dp), contentAlignment = Alignment.Center) {
                Icon(item.icon, contentDescription = null, tint = tint, modifier = Modifier.size(24.dp))
            }
            MenuText(expanded) {
                Text(
                    item.label,
                    style = MaterialTheme.typography.titleMedium,
                    color = when {
                        item.destructive -> colors.error
                        item.selected -> colors.primary
                        else -> colors.onSurface
                    },
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.padding(start = 10.dp, end = 14.dp)
                )
            }
        }
    }
}

@Composable
private fun MenuText(visible: Boolean, content: @Composable () -> Unit) {
    AnimatedVisibility(visible, enter = fadeIn(tween(MENU_MILLIS)), exit = fadeOut(tween(MENU_MILLIS / 2))) { content() }
}

/** Keeps [margin] px of the list visible past the focused row, so the next one always shows. */
@OptIn(ExperimentalFoundationApi::class)
private class MarginBringIntoView(private val margin: Float) : BringIntoViewSpec {
    override fun calculateScrollDistance(offset: Float, size: Float, containerSize: Float): Float = when {
        offset - margin < 0f -> offset - margin
        offset + size + margin > containerSize -> offset + size + margin - containerSize
        else -> 0f
    }
}

private const val MENU_MILLIS = 180
