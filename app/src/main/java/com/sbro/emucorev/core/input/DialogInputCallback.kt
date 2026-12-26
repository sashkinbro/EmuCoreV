// SPDX-FileCopyrightText: 2026 EmuCore Team
// EmuCoreV project
// Copyright (C) 2026 EmuCore Team

package com.sbro.emucorev.core.input

import android.view.KeyboardShortcutGroup
import android.view.Menu
import android.view.Window

/**
 * A dialog is a window of its own, so the activity never sees what is pressed while it is open. A dialog that waits for a
 * button puts such a callback on its window: it looks at the input first and passes the rest on.
 */
open class DialogInputCallback(protected val original: Window.Callback) : Window.Callback by original {
    // Kotlin's delegation leaves out the methods that have a body in the interface.
    override fun onProvideKeyboardShortcuts(data: MutableList<KeyboardShortcutGroup>?, menu: Menu?, deviceId: Int) =
        original.onProvideKeyboardShortcuts(data, menu, deviceId)

    override fun onPointerCaptureChanged(hasCapture: Boolean) = original.onPointerCaptureChanged(hasCapture)
}
