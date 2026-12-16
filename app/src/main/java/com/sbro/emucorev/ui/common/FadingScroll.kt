package com.sbro.emucorev.ui.common

import androidx.compose.foundation.ScrollState
import androidx.compose.foundation.gestures.FlingBehavior
import androidx.compose.foundation.gestures.ScrollableDefaults
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.lazy.LazyListScope
import androidx.compose.foundation.lazy.LazyListState
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.drawWithContent
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.BlendMode
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.CompositingStrategy
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.LayoutDirection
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
        modifier = modifier.scrollEdgeFade(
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
        .scrollEdgeFade(
            fadeStart = { if (rtl) state.canScrollForward else state.canScrollBackward },
            fadeEnd = { if (rtl) state.canScrollBackward else state.canScrollForward }
        )
        .horizontalScroll(state, enabled)
}

/** [verticalScroll] whose top and bottom edges fade while there is more to scroll that way. */
@Composable
fun Modifier.fadingVerticalScroll(state: ScrollState, enabled: Boolean = true, fadeHeight: Dp = 32.dp): Modifier = this
    .graphicsLayer { compositingStrategy = CompositingStrategy.Offscreen }
    .drawWithContent {
        drawContent()
        val fade = fadeHeight.toPx().coerceAtMost(size.height / 3f)
        if (state.canScrollBackward) {
            drawRect(
                brush = Brush.verticalGradient(0f to Color.Transparent, 1f to Color.Black, startY = 0f, endY = fade),
                size = size.copy(height = fade),
                blendMode = BlendMode.DstIn
            )
        }
        if (state.canScrollForward) {
            drawRect(
                brush = Brush.verticalGradient(0f to Color.Black, 1f to Color.Transparent, startY = size.height - fade, endY = size.height),
                topLeft = Offset(0f, size.height - fade),
                size = size.copy(height = fade),
                blendMode = BlendMode.DstIn
            )
        }
    }
    .verticalScroll(state, enabled)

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
