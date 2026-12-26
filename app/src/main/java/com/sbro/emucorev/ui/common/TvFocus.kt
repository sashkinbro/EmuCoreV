// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common

import androidx.compose.runtime.Composable
import androidx.compose.ui.input.key.KeyEventType
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.input.key.type
import androidx.compose.ui.input.key.key
import androidx.compose.ui.focus.FocusManager
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.focus.focusRestorer
import android.os.SystemClock
import com.sbro.emucorev.tv.LocalLastOk
import android.view.KeyEvent
import androidx.compose.ui.input.key.onPreviewKeyEvent
import com.sbro.emucorev.tv.OK_KEYS
import androidx.compose.foundation.clickable
import androidx.compose.foundation.focusGroup
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.composed
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusProperties
import androidx.compose.ui.unit.dp
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.platform.LocalInputModeManager
import com.sbro.emucorev.tv.remoteScroll
import com.sbro.emucorev.tv.requestFirstFocus
import androidx.compose.ui.focus.FocusDirection
import androidx.compose.ui.focus.FocusRequesterModifierNode
import androidx.compose.ui.focus.focusProperties
import androidx.compose.ui.focus.requestFocus
import androidx.compose.ui.node.ModifierNodeElement
import androidx.compose.ui.node.TraversableNode
import androidx.compose.ui.node.TraversableNode.Companion.TraverseDescendantsAction
import androidx.compose.ui.node.traverseDescendants
import androidx.compose.ui.platform.InspectorInfo
import com.sbro.emucorev.core.LocalTvUiEnvironment
import com.sbro.emucorev.ui.theme.neon.neonShape

fun Modifier.tvGamepadFocusableCard(
    shape: Shape? = null,
    interactionSource: MutableInteractionSource? = null,
    addFocusTarget: Boolean = true
): Modifier = composed {
    if (LocalTvUiEnvironment.current.enabled) {
        gamepadFocusableCard(
            shape = shape ?: neonShape(18.dp),
            interactionSource = interactionSource,
            addFocusTarget = addFocusTarget,
            showIdleBorder = false
        )
    } else {
        this
    }
}

/**
 * A tap on the dimmed area around a dialog or a menu. Nothing is drawn there, so the gamepad must
 * not stop at it; the back button does the same.
 */
fun Modifier.clickableBackdrop(enabled: Boolean = true, onClick: () -> Unit): Modifier = this
    .focusProperties { canFocus = false }
    .clickable(interactionSource = null, indication = null, enabled = enabled, onClick = onClick)

/**
 * Keeps D-pad traversal inside a horizontal/vertical control group on TV. Up and down, and a request for the
 * group, come into it at its chosen option, see [tvChosen]. An option of a group inside it counts only when
 * [deep] is set. A column of tabs is come into from the [side].
 */
fun Modifier.tvFocusGroup(deep: Boolean = false, side: Boolean = false): Modifier = composed {
    if (!LocalTvUiEnvironment.current.enabled) return@composed this
    val group = remember { TvGroup(deep) }
    then(TvGroupElement(group))
        .focusProperties {
            onEnter = {
                val across = if (side) SIDEWAYS else DOWN_AND_IN
                if (requestedFocusDirection in across) {
                    group.focusChosen()
                }
            }
        }
        .focusGroup()
}

/**
 * A pane beside a row of tabs. Coming from the tabs the focus goes to where it was in the pane, or else to its
 * first control, and not to what happens to lie nearest to the tab. Each [content] of the pane counts by itself.
 */
fun Modifier.tvPane(content: Any): Modifier = composed {
    if (!LocalTvUiEnvironment.current.enabled) return@composed this
    val inside = remember { FocusRequester() }
    val focusManager = LocalFocusManager.current
    val rtl = LocalLayoutDirection.current == LayoutDirection.Rtl
    // Whether the focus has been here with what is shown now, and whether it is being put in place.
    val visited = remember(content) { booleanArrayOf(false) }
    val placing = remember { booleanArrayOf(false) }
    focusProperties {
        onEnter = {
            if (requestedFocusDirection != FocusDirection.Enter && inside.requestFocus() && !visited[0]) {
                placing[0] = true
                focusManager.toRowStart(rtl)
                placing[0] = false
            }
            visited[0] = true
        }
        onExit = { if (placing[0]) cancelFocusChange() }
    }
        .remoteScroll()
        .focusGroup()
        .focusRequester(inside)
        .focusRestorer()
        .focusGroup()
}

/**
 * What a dialog or a menu holds. On a TV the focus is in it as soon as it opens, at its chosen option if there
 * is one, or else at the first control: nothing would show where the remote is otherwise.
 */
fun Modifier.tvDialogContent(): Modifier = composed {
    if (!LocalTvUiEnvironment.current.enabled) return@composed this
    val group = remember { TvGroup() }
    val first = remember { FocusRequester() }
    var inside by remember { mutableStateOf(false) }
    val inputMode = LocalInputModeManager.current
    // Opened by holding OK, it gets the end of that press, which must not choose what is in focus here.
    val pressedHere = remember { booleanArrayOf(false) }
    val lastOk = LocalLastOk.current
    val used = remember { booleanArrayOf(false) }
    val focusManager = LocalFocusManager.current
    val rtl = LocalLayoutDirection.current == LayoutDirection.Rtl
    LaunchedEffect(Unit) {
        // Android puts the focus of a new window on whatever comes first; the chosen option is better than that.
        requestFirstFocus(inputMode, settled = { used[0] }) {
            group.focusChosen() || (inside || first.requestFocus()).also { if (it) focusManager.toRowStart(rtl) }
        }
    }
    onFocusChanged { inside = it.hasFocus }
        .onPreviewKeyEvent { event ->
            val key = event.nativeKeyEvent
            if (key.action == KeyEvent.ACTION_DOWN) used[0] = true
            // A dialog has a window of its own, so what counts the presses in the activity's does not see these.
            if (key.keyCode in OK_KEYS && pressedHere[0]) lastOk?.time = SystemClock.uptimeMillis()
            if (key.keyCode !in OK_KEYS || pressedHere[0]) return@onPreviewKeyEvent false
            pressedHere[0] = key.action == KeyEvent.ACTION_DOWN && key.repeatCount == 0
            !pressedHere[0]
        }
        .remoteScroll()
        .then(TvGroupElement(group))
        .focusRequester(first)
        .focusGroup()
}

/** Compose takes the leftmost control for the first one, but in right-to-left languages a row starts at the right. */
internal fun FocusManager.toRowStart(rtl: Boolean) {
    if (rtl) repeat(ROW_CONTROLS) { if (!moveFocus(FocusDirection.Right)) return }
}

private const val ROW_CONTROLS = 6

private val DOWN_AND_IN = listOf(FocusDirection.Up, FocusDirection.Down, FocusDirection.Enter)
private val SIDEWAYS = listOf(FocusDirection.Left, FocusDirection.Right)

/** Marks the [chosen] option of a [tvFocusGroup]. */
fun Modifier.tvChosen(chosen: Boolean): Modifier = if (chosen) then(TvChosenElement) else this

private class TvGroup(private val deep: Boolean = false) {
    var node: TraversableNode? = null

    fun focusChosen(): Boolean {
        var focused = false
        node?.traverseDescendants(TvChosenKey) { chosen ->
            // The options of a group inside this one are chosen among themselves only.
            if (chosen is TvGroupNode) {
                return@traverseDescendants if (deep) TraverseDescendantsAction.ContinueTraversal
                else TraverseDescendantsAction.SkipSubtreeAndContinueTraversal
            }
            focused = (chosen as TvChosenNode).requestFocus()
            if (focused) TraverseDescendantsAction.CancelTraversal else TraverseDescendantsAction.ContinueTraversal
        }
        return focused
    }
}

private data class TvGroupElement(private val group: TvGroup) : ModifierNodeElement<TvGroupNode>() {
    override fun create() = TvGroupNode(group)
    override fun update(node: TvGroupNode) = Unit
    override fun InspectorInfo.inspectableProperties() {
        name = "tvFocusGroup"
    }
}

private class TvGroupNode(private val group: TvGroup) : Modifier.Node(), TraversableNode {
    override val traverseKey: Any = TvChosenKey

    override fun onAttach() {
        group.node = this
    }

    override fun onDetach() {
        group.node = null
    }
}

private object TvChosenKey

private data object TvChosenElement : ModifierNodeElement<TvChosenNode>() {
    override fun create() = TvChosenNode()
    override fun update(node: TvChosenNode) = Unit
    override fun InspectorInfo.inspectableProperties() {
        name = "tvChosen"
    }
}

private class TvChosenNode : Modifier.Node(), TraversableNode, FocusRequesterModifierNode {
    override val traverseKey: Any = TvChosenKey
}

/** Takes the focus as soon as it appears, on a TV: the button a finished job leaves in place of its progress. */
fun Modifier.tvFocusHere(): Modifier = composed {
    if (!LocalTvUiEnvironment.current.enabled) return@composed this
    val focus = remember { FocusRequester() }
    val inputMode = LocalInputModeManager.current
    LaunchedEffect(Unit) { requestFirstFocus(inputMode, settled = { false }) { focus.requestFocus() } }
    focusRequester(focus)
}

/**
 * OK held on a card opens its options on a TV: the small button for them in the card is no stop there, see
 * [tvPassedBy].
 */
@Composable
internal fun Modifier.tvHoldOk(onHold: () -> Unit): Modifier {
    if (!LocalTvUiEnvironment.current.enabled) return this
    val held = remember { booleanArrayOf(false) }
    return onPreviewKeyEvent { event ->
        when {
            event.key != Key.DirectionCenter && event.key != Key.Enter && event.key != Key.NumPadEnter -> false
            event.type == KeyEventType.KeyDown && event.nativeKeyEvent.repeatCount == 0 -> {
                held[0] = false
                false
            }
            event.type == KeyEventType.KeyDown -> {
                if (!held[0]) onHold()
                held[0] = true
                true
            }
            else -> held[0].also { held[0] = false }
        }
    }
}

/** What a remote does not stop at, as the same is done by holding OK. */
@Composable
internal fun Modifier.tvPassedBy(): Modifier =
    if (LocalTvUiEnvironment.current.enabled) focusProperties { canFocus = false } else this

/**
 * A switch and the help of its name. The whole row is one stop, so a remote would pass the help by: Right leads
 * to it and Left back.
 */
internal class HelpAside {
    val row = FocusRequester()
    val button = FocusRequester()
}

/** Marks the row of [aside]. Its help button gets [HelpAside.button], and [HelpAside.row] to return to. */
@Composable
internal fun Modifier.helpAside(aside: HelpAside, hasHelp: Boolean): Modifier =
    if (LocalTvUiEnvironment.current.enabled && hasHelp) focusRequester(aside.row).focusProperties { right = aside.button } else this
