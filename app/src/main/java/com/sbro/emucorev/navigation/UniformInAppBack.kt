// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.navigation

import androidx.activity.ComponentActivity
import androidx.activity.OnBackPressedCallback
import androidx.activity.OnBackPressedDispatcher
import androidx.activity.OnBackPressedDispatcherOwner
import androidx.activity.compose.LocalOnBackPressedDispatcherOwner
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.remember
import androidx.lifecycle.Lifecycle
import androidx.navigationevent.NavigationEventDispatcher
import androidx.navigationevent.NavigationEventDispatcherOwner
import androidx.navigationevent.NavigationEventHandler
import androidx.navigationevent.NavigationEventInfo
import androidx.navigationevent.NavigationEventInput
import androidx.navigationevent.compose.LocalNavigationEventDispatcherOwner

/**
 * Makes the system back (gesture or nav-bar button) inside the app behave exactly like the in-app
 * back buttons.
 *
 * With predictive back, NavHost scrubs its pop transition along the gesture (the screen shrinks over
 * the previous one) and then finishes it by seeking, while the in-app buttons call popBackStack() and
 * play the transition normally. The transitions are tuned for playback, so the two paths looked
 * different.
 *
 * Back reaches the app through two channels: navigation-compose 2.10 (NavHost) and BackHandler listen on
 * the androidx.navigationevent dispatcher, older code on the OnBackPressedDispatcher. Both are replaced
 * for the app's content with private dispatchers. The activity-level forwarders take the gesture but
 * ignore its progress and only pass on the completed back, so every in-app handler takes the same path as
 * a button. When nothing in the app wants back, the forwarders are disabled and the system keeps its own
 * predictive back-to-home animation.
 */
@Composable
fun UniformInAppBack(activity: ComponentActivity, content: @Composable () -> Unit) {
    val holder = remember(activity) { UniformBackHolder(activity) }
    DisposableEffect(holder) {
        activity.onBackPressedDispatcher.addCallback(activity, holder.forwarder)
        activity.navigationEventDispatcher.addHandler(holder.eventForwarder)
        onDispose {
            holder.forwarder.remove()
            holder.eventForwarder.remove()
        }
    }
    CompositionLocalProvider(
        LocalOnBackPressedDispatcherOwner provides holder.owner,
        LocalNavigationEventDispatcherOwner provides holder.eventOwner
    ) {
        content()
    }
}

private class UniformBackHolder(activity: ComponentActivity) {
    val forwarder: OnBackPressedCallback = object : OnBackPressedCallback(false) {
        override fun handleOnBackPressed() {
            inner.onBackPressed()
        }
    }

    val inner: OnBackPressedDispatcher = OnBackPressedDispatcher(
        fallbackOnBackPressed = null,
        onHasEnabledCallbacksChanged = { enabled -> forwarder.isEnabled = enabled }
    )

    val owner = object : OnBackPressedDispatcherOwner {
        override val onBackPressedDispatcher: OnBackPressedDispatcher get() = inner
        override val lifecycle: Lifecycle get() = activity.lifecycle
    }

    /** Activity-level handler: takes the gesture, drops its progress, forwards only the completion. */
    val eventForwarder: NavigationEventHandler<NavigationEventInfo> =
        object : NavigationEventHandler<NavigationEventInfo>(NavigationEventInfo.None, false) {
            override fun onBackCompleted() {
                eventInput.complete()
            }
        }

    private val eventInput = CompletionInput { enabled -> eventForwarder.isBackEnabled = enabled }

    private val innerEvents = NavigationEventDispatcher().apply { addInput(eventInput) }

    val eventOwner = object : NavigationEventDispatcherOwner {
        override val navigationEventDispatcher: NavigationEventDispatcher get() = innerEvents
    }
}

/** Feeds the private dispatcher a plain back completion and reports whether anything in it wants back. */
private class CompletionInput(
    private val onHasEnabledHandlers: (Boolean) -> Unit
) : NavigationEventInput() {
    override fun onHasEnabledHandlersChanged(hasEnabledHandlers: Boolean) {
        onHasEnabledHandlers(hasEnabledHandlers)
    }

    fun complete() {
        dispatchOnBackCompleted()
    }
}
