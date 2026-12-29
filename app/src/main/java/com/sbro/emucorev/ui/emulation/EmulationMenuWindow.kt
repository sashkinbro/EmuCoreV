// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.emulation

import com.sbro.emucorev.core.MotionKind
import com.sbro.emucorev.core.AppMotion
import android.app.Dialog
import android.graphics.Color
import android.graphics.drawable.ColorDrawable
import android.view.Window
import android.view.ViewGroup
import android.view.WindowManager
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCompositionContext
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.ui.platform.ComposeView
import androidx.compose.ui.platform.LocalView
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.lifecycle.findViewTreeLifecycleOwner
import androidx.lifecycle.findViewTreeViewModelStoreOwner
import androidx.lifecycle.setViewTreeLifecycleOwner
import androidx.lifecycle.setViewTreeViewModelStoreOwner
import androidx.savedstate.findViewTreeSavedStateRegistryOwner
import androidx.savedstate.setViewTreeSavedStateRegistryOwner
import com.sbro.emucorev.ui.theme.WindowAwareRipple

/**
 * Hands a routed controller key to the composition's own view, the only child of [host]: a host that holds the focus
 * itself would keep the key. The window never gets the system's focus, so nobody else ends its touch mode either; the
 * press that does so only shows where the focus is.
 */
private fun sendMenuKey(host: ViewGroup, event: android.view.KeyEvent): Boolean {
    val composition = host.getChildAt(0) ?: return false
    if (composition.hasFocus() && !composition.isInTouchMode) return composition.dispatchKeyEvent(event)
    if (event.action != android.view.KeyEvent.ACTION_DOWN) return false
    composition.clearFocus()
    return composition.requestFocusFromTouch()
}

/**
 * The game controls use a software Activity window to avoid game-driver HWUI fence ANRs.
 * A scrolling menu needs its own accelerated window rather than rasterizing the whole game
 * display on the input thread. Keep key focus in the Activity for its Back/gamepad handlers.
 */
@Composable
internal fun EmulationMenuWindow(
    hidden: Boolean = false,
    /** Receives a function that delivers key events to the menu (null again when the window closes). */
    registerKeyDispatcher: ((((android.view.KeyEvent) -> Boolean)?) -> Unit)? = null,
    content: @Composable () -> Unit
) {
    val anchor = LocalView.current
    val compositionContext = rememberCompositionContext()
    val currentContent by rememberUpdatedState(content)
    val dialogRef = remember(anchor, compositionContext) { arrayOfNulls<Dialog>(1) }
    DisposableEffect(anchor, compositionContext) {
        val dialog = Dialog(anchor.context)
        dialogRef[0] = dialog
        dialog.requestWindowFeature(Window.FEATURE_NO_TITLE)
        val window = requireNotNull(dialog.window)
        // Only the menu panels are opaque; uncovered space shows the paused game.
        window.setBackgroundDrawable(ColorDrawable(Color.TRANSPARENT))
        window.setFormat(android.graphics.PixelFormat.TRANSLUCENT)
        window.addFlags(WindowManager.LayoutParams.FLAG_HARDWARE_ACCELERATED or
            WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE)
        window.clearFlags(WindowManager.LayoutParams.FLAG_DIM_BEHIND)
        if (AppMotion.total(MotionKind.GAME_MENU) == 0f) window.setWindowAnimations(0)
        WindowCompat.setDecorFitsSystemWindows(window, false)
        val host = ComposeView(anchor.context).apply {
            setParentCompositionContext(compositionContext)
            setViewTreeLifecycleOwner(anchor.findViewTreeLifecycleOwner())
            setViewTreeViewModelStoreOwner(anchor.findViewTreeViewModelStoreOwner())
            setViewTreeSavedStateRegistryOwner(anchor.findViewTreeSavedStateRegistryOwner())
            setContent { WindowAwareRipple { currentContent() } }
        }
        dialog.setContentView(host, WindowManager.LayoutParams(
            WindowManager.LayoutParams.MATCH_PARENT, WindowManager.LayoutParams.MATCH_PARENT))
        dialog.setCancelable(false)
        dialog.show()
        registerKeyDispatcher?.invoke { event -> sendMenuKey(host, event) }
        window.setLayout(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT)
        WindowCompat.getInsetsController(window, host).apply {
            hide(WindowInsetsCompat.Type.systemBars())
            systemBarsBehavior = androidx.core.view.WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        }
        onDispose {
            dialogRef[0] = null
            registerKeyDispatcher?.invoke(null)
            try {
                // Cancel any platform ripple animators while their host RenderNodes are still
                // attached. A released press can still be fading when this window is closed.
                host.disposeComposition()
            } finally {
                dialog.dismiss()
            }
        }
    }
    SideEffect {
        dialogRef[0]?.let { dialog ->
            if (hidden) {
                dialog.hide()
            } else {
                dialog.show()
            }
        }
    }
}
