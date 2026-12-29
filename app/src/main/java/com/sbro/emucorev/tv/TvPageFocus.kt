// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.tv

import com.sbro.emucorev.core.AppMotion
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.platform.LocalFocusManager
import com.sbro.emucorev.ui.common.toRowStart
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.compose.LocalLifecycleOwner
import kotlinx.coroutines.flow.first
import androidx.compose.foundation.gestures.LocalBringIntoViewSpec
import androidx.compose.foundation.gestures.BringIntoViewSpec
import androidx.compose.foundation.ExperimentalFoundationApi
import com.sbro.emucorev.core.LocalTvUiEnvironment
import androidx.activity.compose.BackHandler
import android.graphics.Rect
import android.view.View
import androidx.compose.foundation.focusGroup
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.compositionLocalOf
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusDirection
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusProperties
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.focus.focusRestorer
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.input.InputMode
import androidx.compose.ui.input.InputModeManager
import androidx.compose.ui.input.key.KeyEventType
import androidx.compose.ui.input.key.onPreviewKeyEvent
import androidx.compose.ui.input.key.type
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.layout.positionInRoot
import androidx.compose.ui.node.RootForTest
import androidx.compose.ui.platform.LocalInputModeManager
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.platform.LocalWindowInfo
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.semantics.SemanticsNode
import androidx.compose.ui.semantics.SemanticsPropertyKey
import androidx.compose.ui.semantics.getOrNull
import androidx.compose.ui.semantics.semantics
import kotlinx.coroutines.delay
import kotlin.math.abs
import kotlin.time.Duration.Companion.milliseconds

/** Where the focus goes on a page that does not start at its first control. */
internal class PageStart {
    var loading by mutableStateOf(false)
    var request: (() -> Boolean)? = null

    /** Takes the focus to the start again. */
    var goThere: () -> Unit = {}
}

private val LocalPageStart = staticCompositionLocalOf<PageStart?> { null }

/** Whether the focus is on the page now, not in the menu beside it. False outside the TV interface. */
internal val LocalPageFocused = compositionLocalOf { false }

/**
 * Tells the TV frame around a page where to start: [request] gives the focus and says whether it did. While the
 * page is [loading] the frame waits. Outside the TV interface this does nothing.
 */
@Composable
internal fun TvPageStart(loading: Boolean = false, request: () -> Boolean) {
    val page = LocalPageStart.current ?: return
    val latest = rememberUpdatedState(request)
    DisposableEffect(page) {
        page.request = { latest.value() }
        onDispose {
            page.request = null
            page.loading = false
        }
    }
    DisposableEffect(page, loading) {
        page.loading = loading
        onDispose { }
    }
}

/**
 * What a button that goes to the top of a long list is on a TV: from deep in the list Back goes to the top
 * first, and only from there to the menu. False outside the TV interface, where the button is needed.
 */
@Composable
internal fun tvBackToTop(scrolled: Boolean, onTop: () -> Unit): Boolean {
    val page = LocalPageStart.current ?: return LocalTvUiEnvironment.current.enabled
    var going by remember { mutableStateOf(false) }
    BackHandler(enabled = scrolled && LocalPageFocused.current) {
        going = true
        onTop()
    }
    LaunchedEffect(scrolled) {
        if (scrolled || !going) return@LaunchedEffect
        going = false
        delay(TOP_REACHED * AppMotion.scaleFactor.toDouble().coerceAtLeast(1.0))
        page.goThere()
    }
    return true
}

/**
 * Holds a page on a TV and keeps the focus on it: at the control the user left it from when they come back, or
 * else where the page starts. If there is nothing to focus for a while, [onNothing] runs, and the focus still
 * comes to the page once it has something, unless the user went [elsewhere] with a key.
 */
@Composable
internal fun PageFocusArea(
    modifier: Modifier,
    elsewhere: () -> Boolean = { false },
    onNothing: () -> Unit = {},
    onFocusChanged: (Boolean) -> Unit = {},
    content: @Composable BoxScope.() -> Unit
) {
    val focus = remember { FocusRequester() }
    val start = remember { PageStart() }
    val key = remember { Any() }
    val view = LocalView.current
    val inputMode = LocalInputModeManager.current
    val windowFocused = LocalWindowInfo.current.isWindowFocused && !LocalPageCovered.current
    val lifecycle = LocalLifecycleOwner.current.lifecycle
    val origin = remember { arrayOf(Offset.Zero) }
    // Position and size of the control in focus at the last press: where to come back to.
    val left = rememberSaveable { IntArray(4) }
    var inside by remember { mutableStateOf(false) }
    var wasInside by remember { mutableStateOf(false) }
    val pressed = remember { booleanArrayOf(false) }
    val rtl = LocalLayoutDirection.current == LayoutDirection.Rtl
    val focusManager = LocalFocusManager.current
    // While the focus goes to the start of a row it must not go on to the menu beside the page.
    val stayHere = remember { booleanArrayOf(false) }
    val first = {
        focus.requestFocus().also {
            if (it && rtl) {
                stayHere[0] = true
                focusManager.toRowStart(true)
                stayHere[0] = false
            }
        }
    }
    start.goThere = {
        inputMode.requestInputMode(InputMode.Keyboard)
        val _ = runCatching { start.request?.invoke() == true || first() }
    }
    val lastOk = LocalLastOk.current
    LaunchedEffect(windowFocused) {
        if (!windowFocused) return@LaunchedEffect
        // The OK that opened a page was not for a text field on it.
        lastOk?.time = 0
        val back = left.copyOf().takeIf { it[2] > 0 && !it.fills(view) }
        focusPage(
            inputMode = inputMode,
            settled = { inside || elsewhere() },
            given = { inside && !pressed[0] && !elsewhere() },
            rtl = rtl,
            loading = { start.loading },
            back = back?.let { { exactly -> view.focusControlAt(key, it, exactly) } },
            start = { start.request },
            first = first,
            onNothing = onNothing
        )
    }
    // The control in focus is gone, with a row that was deleted or a screen that took the whole page.
    LaunchedEffect(inside, windowFocused) {
        if (inside) wasInside = true
        if (inside || !windowFocused || !wasInside) return@LaunchedEffect
        delay(FOCUS_GONE)
        // The page that has just been left loses the focus too, and must not take it from the new one.
        val _ = lifecycle.currentStateFlow.first { it == Lifecycle.State.RESUMED }
        if (elsewhere()) return@LaunchedEffect
        val back = left.copyOf().takeIf { it[2] > 0 && !it.fills(view) }
        focusPage(
            inputMode = inputMode,
            settled = { inside || elsewhere() },
            loading = { start.loading },
            back = back?.let { { exactly -> view.focusControlAt(key, it, exactly) } },
            start = { start.request },
            first = first,
            onNothing = onNothing
        )
    }
    val fromMenu = awayFromMenu()
    Box(
        modifier
            .semantics { set(PageKey, key) }
            .onGloballyPositioned { origin[0] = it.positionInRoot() }
            .onFocusChanged {
                inside = it.hasFocus
                onFocusChanged(it.hasFocus)
            }
            .onPreviewKeyEvent { event ->
                if (event.type == KeyEventType.KeyDown) {
                    pressed[0] = true
                    val rect = Rect()
                    view.getFocusedRect(rect)
                    left[0] = rect.left - origin[0].x.toInt()
                    left[1] = rect.top - origin[0].y.toInt()
                    left[2] = rect.width()
                    left[3] = rect.height()
                }
                false
            }
            .remoteScroll()
            .focusRequester(focus)
            // From the menu back to where the page was left, not to what lies beside the menu.
            .focusProperties {
                onEnter = { if (requestedFocusDirection == fromMenu && left[2] > 0) view.focusControlAt(key, left, exactly = true) }
                onExit = { if (stayHere[0]) cancelFocusChange() }
            }
            .focusRestorer()
            .focusGroup()
    ) {
        CompositionLocalProvider(
            LocalPageFocused provides inside,
            LocalPageStart provides start,
            LocalBringIntoViewSpec provides TvBringIntoView
        ) { content() }
    }
}

/**
 * Scrolls only when the control in focus comes near the edge of the list, and then so far that what is next to it
 * shows too. Android's own rule for TVs moves the list at every press, and cuts off the heading as a page opens.
 */
@OptIn(ExperimentalFoundationApi::class)
internal object TvBringIntoView : BringIntoViewSpec {
    override fun calculateScrollDistance(offset: Float, size: Float, containerSize: Float): Float {
        val margin = minOf(containerSize * 0.14f, (containerSize - size) / 2)
        if (margin < 0f) {
            // Longer than the list: its start from above, its end from below, and nothing while it fills the list.
            val end = offset + size
            return if (offset > 0f) offset else if (end < containerSize) end - containerSize else 0f
        }
        return when {
            offset < margin -> offset - margin
            offset + size + margin > containerSize -> offset + size + margin - containerSize
            else -> 0f
        }
    }
}

/** A place as large as the screen is not a control to come back to. */
private fun IntArray.fills(view: View): Boolean = this[2] >= view.width * 0.8f && this[3] >= view.height * 0.8f

private suspend fun focusPage(
    inputMode: InputModeManager,
    settled: () -> Boolean,
    loading: () -> Boolean,
    back: ((exactly: Boolean) -> Boolean)?,
    start: () -> (() -> Boolean)?,
    first: () -> Boolean,
    onNothing: () -> Unit,
    given: () -> Boolean = { false },
    rtl: Boolean = false
) {
    fun ask(request: () -> Boolean): Boolean {
        inputMode.requestInputMode(InputMode.Keyboard)
        return runCatching(request).getOrDefault(false)
    }
    // What took the focus may have been there only until the page loaded.
    suspend fun stayed(): Boolean {
        delay(PAUSE)
        return settled()
    }
    var tries = 0
    var ready = 0
    var starting = 0
    // Android gives a new window's focus to its leftmost control. In right-to-left languages that is one of the
    // page, and it is not where the page starts.
    while (true) {
        withFrameNanos { }
        if (settled() && (!given() || (!rtl && back == null && start() == null))) return
        if (!loading()) {
            // A page is not at its place until it has faded in, so the control may not be found at once.
            if (back != null && ready++ < BACK_TRIES) {
                if (ask { back(ready < BACK_TRIES) } && stayed()) return
            } else {
                val begin = start()
                if (begin != null && starting++ < START_TRIES) {
                    if (ask(begin) && stayed()) return
                } else if (ask(first) && stayed()) {
                    return
                }
            }
        }
        if (++tries == NOTHING_TRIES) onNothing()
        delay(if (tries < NOTHING_TRIES) PAUSE else LONG_PAUSE)
    }
}

/**
 * Focuses the control of the page marked with [key] that has this [place]: left, top, width and height on the page.
 * What a control says of its bounds may include the space around it, so each one around the place is tried.
 * If not [exactly], the nearest control will do: the page may have changed since.
 */
private fun View.focusControlAt(key: Any, place: IntArray, exactly: Boolean): Boolean {
    val root = (this as? RootForTest)?.semanticsOwner?.unmergedRootSemanticsNode ?: return false
    val page = root.descendants().find { it.config.getOrNull(PageKey) === key } ?: return false
    val left = page.positionInRoot.x + place[0]
    val top = page.positionInRoot.y + place[1]
    val controls = page.descendants().filter { SemanticsActions.RequestFocus in it.config }
    fun focus(node: SemanticsNode) = node.config[SemanticsActions.RequestFocus].action?.invoke() == true
    if (!exactly) {
        return controls
            .sortedBy { node ->
                val position = node.positionInRoot
                abs(position.x - left) + abs(position.y - top) + abs(node.size.width - place[2]) + abs(node.size.height - place[3])
            }
            .any(::focus)
    }
    return controls
        .filter { node ->
            val position = node.positionInRoot
            position.x <= left + SLACK && position.x + node.size.width >= left + place[2] - SLACK &&
                position.y <= top + SLACK && position.y + node.size.height >= top + place[3] - SLACK
        }
        .sortedBy { it.size.width * it.size.height }
        .any { node ->
            val focused = Rect()
            focus(node) && run {
                getFocusedRect(focused)
                abs(focused.left - left) <= SLACK && abs(focused.top - top) <= SLACK &&
                    abs(focused.width() - place[2]) <= SLACK && abs(focused.height() - place[3]) <= SLACK
            }
        }
}

private fun SemanticsNode.descendants(): Sequence<SemanticsNode> = sequence {
    yield(this@descendants)
    children.forEach { yieldAll(it.descendants()) }
}

private const val SLACK = 2f
private val PageKey = SemanticsPropertyKey<Any>("TvPage")

private const val BACK_TRIES = 15

/** The control a page starts at may come a little after the page. */
private const val START_TRIES = 10
private const val NOTHING_TRIES = 40
private val PAUSE = 50.milliseconds

/** Long enough for the focus to pass from one control to the next, or to the menu. */
private val FOCUS_GONE = 150.milliseconds

/** The end of the scroll, after the top has come into view. */
private val TOP_REACHED = 300.milliseconds
private val LONG_PAUSE = 250.milliseconds
