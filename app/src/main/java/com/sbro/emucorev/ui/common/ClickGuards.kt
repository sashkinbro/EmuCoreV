// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common

import com.sbro.emucorev.core.MotionKind
import com.sbro.emucorev.core.AppMotion
import android.os.SystemClock
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember

@Composable
fun rememberDebouncedClick(
    debounceMillis: Long = 550L,
    onClick: () -> Unit
): () -> Unit {
    val gate = remember { ClickGate(debounceMillis) }
    return remember(onClick, debounceMillis) {
        {
            if (gate.tryAcquire()) {
                onClick()
            }
        }
    }
}

private class ClickGate(
    private val debounceMillis: Long
) {
    private var lastClickTimestamp: Long = 0L

    fun tryAcquire(): Boolean {
        val now = SystemClock.elapsedRealtime()
        // A slower screen change needs the second press held back for as long as it runs.
        val pause = maxOf(debounceMillis, (debounceMillis * AppMotion.total(MotionKind.SCREENS)).toLong())
        if (now - lastClickTimestamp < pause) return false
        lastClickTimestamp = now
        return true
    }
}
