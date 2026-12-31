// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common

import androidx.compose.foundation.ScrollState
import androidx.compose.foundation.gestures.FlingBehavior
import androidx.compose.foundation.gestures.ScrollableDefaults
import androidx.compose.foundation.gestures.ScrollableState
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.LazyGridScope
import androidx.compose.foundation.lazy.grid.LazyGridState
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.rememberLazyGridState
import androidx.compose.foundation.lazy.LazyListScope
import androidx.compose.foundation.lazy.LazyListState
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.drawWithContent
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.BlendMode
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.CompositingStrategy
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.input.nestedscroll.NestedScrollConnection
import androidx.compose.ui.input.nestedscroll.NestedScrollSource
import androidx.compose.ui.input.nestedscroll.nestedScroll
import androidx.compose.ui.layout.layout
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.Velocity
import androidx.compose.ui.unit.dp

/**
 * Drop-in [LazyRow] whose edges fade out while there is more to scroll that way, so a clipped strip
 * reads as scrollable instead of cut off. Same parameters as [LazyRow].
 */
@Composable
fun FadingLazyRow(
    modifier: Modifier = Modifier,
    state: LazyListState = rememberLazyListState(),
    contentPadding: PaddingValues = PaddingValues(0.dp),
    reverseLayout: Boolean = false,
    horizontalArrangement: Arrangement.Horizontal = if (!reverseLayout) Arrangement.Start else Arrangement.End,
    verticalAlignment: Alignment.Vertical = Alignment.Top,
    flingBehavior: FlingBehavior = ScrollableDefaults.flingBehavior(),
    userScrollEnabled: Boolean = true,
    content: LazyListScope.() -> Unit
) {
    val rtl = LocalLayoutDirection.current == LayoutDirection.Rtl
    // The fade is drawn in screen space: in RTL (or reversed) the "backward" end is on the right.
    val flipped = rtl != reverseLayout
    LazyRow(
        modifier = modifier.keepsSwipe(state).scrollEdgeFade(
            fadeStart = { if (flipped) state.canScrollForward else state.canScrollBackward },
            fadeEnd = { if (flipped) state.canScrollBackward else state.canScrollForward }
        ),
        state = state,
        contentPadding = contentPadding,
        reverseLayout = reverseLayout,
        horizontalArrangement = horizontalArrangement,
        verticalAlignment = verticalAlignment,
        flingBehavior = flingBehavior,
        userScrollEnabled = userScrollEnabled,
        content = content
    )
}

/** [horizontalScroll] with the same edge fade as [FadingLazyRow]. */
@Composable
fun Modifier.fadingHorizontalScroll(state: ScrollState, enabled: Boolean = true): Modifier {
    val rtl = LocalLayoutDirection.current == LayoutDirection.Rtl
    return this
        .keepsSwipe(state)
        .scrollEdgeFade(
            fadeStart = { if (rtl) state.canScrollForward else state.canScrollBackward },
            fadeEnd = { if (rtl) state.canScrollBackward else state.canScrollForward }
        )
        .horizontalScroll(state, enabled)
}

/** Whether this is on a page that is turned by a swipe. */
internal val LocalOnSwipedPage = staticCompositionLocalOf { false }

/**
 * On a swiped page a row with something to scroll keeps every swipe on it, at its ends too: choosing an option
 * must never turn the page. A row that fits whole lets the swipe turn it.
 */
@Composable
private fun Modifier.keepsSwipe(state: ScrollableState): Modifier =
    if (LocalOnSwipedPage.current) nestedScroll(remember(state) { SwipeKeeper(state) }) else this

private class SwipeKeeper(private val state: ScrollableState) : NestedScrollConnection {
    private val scrolls get() = state.canScrollForward || state.canScrollBackward

    override fun onPostScroll(consumed: Offset, available: Offset, source: NestedScrollSource): Offset =
        if (scrolls) Offset(available.x, 0f) else Offset.Zero

    override suspend fun onPostFling(consumed: Velocity, available: Velocity): Velocity =
        if (scrolls) Velocity(available.x, 0f) else Velocity.Zero
}

/** [verticalScroll] whose top and bottom edges fade while there is more to scroll that way. */
fun Modifier.fadingVerticalScroll(
    state: ScrollState,
    enabled: Boolean = true,
    fadeHeight: Dp = 32.dp,
    edgeAlpha: Float = SoftEdgeAlpha
): Modifier = this
    .verticalScrollEdgeFade(
        fadeTop = { state.canScrollBackward },
        fadeBottom = { state.canScrollForward },
        height = fadeHeight,
        edgeAlpha = edgeAlpha
    )
    .withinEndlessHeight()
    .verticalScroll(state, enabled)

/**
 * Inside something that scrolls the same way, a dialog for one, there is no end to the height, and [verticalScroll]
 * answers that with a crash. With an end that is only far away it takes the height of its content, and the outer
 * one does the scrolling.
 */
private fun Modifier.withinEndlessHeight(): Modifier = layout { measurable, constraints ->
    val content = measurable.measure(
        if (constraints.hasBoundedHeight) constraints
        else constraints.copy(maxHeight = maxOf(constraints.minHeight, FarAwayHeightPx))
    )
    layout(content.width, content.height) { content.place(0, 0) }
}

/** Sizes are packed: this much still leaves room for any width a screen has. */
private const val FarAwayHeightPx = 60_000

/**
 * The vertical counterpart of the horizontal strips' edge fade: content fades out at the top and the
 * bottom while there is more to scroll that way, over whatever is behind it (theme backgrounds included).
 * The state is read only while drawing, so scrolling redraws the fade without recomposing, and the
 * offscreen layer the mask needs exists only while an edge is actually fading. Screens use a soft
 * fade ([SoftEdgeAlpha]): the edge only dims, it does not vanish; 0 fades fully out.
 */
fun Modifier.verticalScrollEdgeFade(
    fadeTop: () -> Boolean,
    fadeBottom: () -> Boolean,
    height: Dp = 32.dp,
    edgeAlpha: Float = SoftEdgeAlpha
): Modifier = this
    .graphicsLayer {
        compositingStrategy = if (fadeTop() || fadeBottom()) CompositingStrategy.Offscreen else CompositingStrategy.Auto
    }
    .drawWithContent {
        drawContent()
        val fade = height.toPx().coerceAtMost(size.height / 3f)
        if (fadeTop()) {
            drawRect(
                brush = Brush.verticalGradient(0f to Color.Black.copy(alpha = edgeAlpha), 1f to Color.Black, startY = 0f, endY = fade),
                size = size.copy(height = fade),
                blendMode = BlendMode.DstIn
            )
        }
        if (fadeBottom()) {
            drawRect(
                brush = Brush.verticalGradient(0f to Color.Black, 1f to Color.Black.copy(alpha = edgeAlpha), startY = size.height - fade, endY = size.height),
                topLeft = Offset(0f, size.height - fade),
                size = size.copy(height = fade),
                blendMode = BlendMode.DstIn
            )
        }
    }

/**
 * Fades a horizontal strip's edges while more content is hidden past them, so an item cut by the
 * screen edge reads as "scroll for more" instead of a clipped label.
 */
internal fun Modifier.scrollEdgeFade(
    fadeStart: () -> Boolean,
    fadeEnd: () -> Boolean,
    width: Dp = 32.dp
): Modifier = this
    .graphicsLayer { compositingStrategy = CompositingStrategy.Offscreen }
    .drawWithContent {
        drawContent()
        val fade = width.toPx().coerceAtMost(size.width / 3f)
        if (fadeStart()) {
            drawRect(
                brush = Brush.horizontalGradient(0f to Color.Transparent, 1f to Color.Black, startX = 0f, endX = fade),
                size = size.copy(width = fade),
                blendMode = BlendMode.DstIn
            )
        }
        if (fadeEnd()) {
            drawRect(
                brush = Brush.horizontalGradient(0f to Color.Black, 1f to Color.Transparent, startX = size.width - fade, endX = size.width),
                topLeft = Offset(size.width - fade, 0f),
                size = size.copy(width = fade),
                blendMode = BlendMode.DstIn
            )
        }
    }

/** How much of the content stays visible at the very edge of a screen's soft vertical fade. */
const val SoftEdgeAlpha = 0.5f

/** Drop-in [LazyColumn] with the same top and bottom edge fade. Same parameters as [LazyColumn]. */
@Composable
fun FadingLazyColumn(
    modifier: Modifier = Modifier,
    state: LazyListState = rememberLazyListState(),
    contentPadding: PaddingValues = PaddingValues(0.dp),
    reverseLayout: Boolean = false,
    verticalArrangement: Arrangement.Vertical = if (!reverseLayout) Arrangement.Top else Arrangement.Bottom,
    horizontalAlignment: Alignment.Horizontal = Alignment.Start,
    flingBehavior: FlingBehavior = ScrollableDefaults.flingBehavior(),
    userScrollEnabled: Boolean = true,
    content: LazyListScope.() -> Unit
) {
    LazyColumn(
        modifier = modifier.verticalScrollEdgeFade(
            fadeTop = { if (reverseLayout) state.canScrollForward else state.canScrollBackward },
            fadeBottom = { if (reverseLayout) state.canScrollBackward else state.canScrollForward }
        ),
        state = state,
        contentPadding = contentPadding,
        reverseLayout = reverseLayout,
        verticalArrangement = verticalArrangement,
        horizontalAlignment = horizontalAlignment,
        flingBehavior = flingBehavior,
        userScrollEnabled = userScrollEnabled,
        content = content
    )
}

/** Drop-in [LazyVerticalGrid] with the same top and bottom edge fade. Same parameters as [LazyVerticalGrid]. */
@Composable
fun FadingLazyVerticalGrid(
    columns: GridCells,
    modifier: Modifier = Modifier,
    state: LazyGridState = rememberLazyGridState(),
    contentPadding: PaddingValues = PaddingValues(0.dp),
    reverseLayout: Boolean = false,
    verticalArrangement: Arrangement.Vertical = if (!reverseLayout) Arrangement.Top else Arrangement.Bottom,
    horizontalArrangement: Arrangement.Horizontal = Arrangement.Start,
    flingBehavior: FlingBehavior = ScrollableDefaults.flingBehavior(),
    userScrollEnabled: Boolean = true,
    content: LazyGridScope.() -> Unit
) {
    LazyVerticalGrid(
        columns = columns,
        modifier = modifier.verticalScrollEdgeFade(
            fadeTop = { if (reverseLayout) state.canScrollForward else state.canScrollBackward },
            fadeBottom = { if (reverseLayout) state.canScrollBackward else state.canScrollForward }
        ),
        state = state,
        contentPadding = contentPadding,
        reverseLayout = reverseLayout,
        verticalArrangement = verticalArrangement,
        horizontalArrangement = horizontalArrangement,
        flingBehavior = flingBehavior,
        userScrollEnabled = userScrollEnabled,
        content = content
    )
}
