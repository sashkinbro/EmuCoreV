// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.store

import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow

/**
 * A theme package shown for a moment without applying it: the Store's "Try on". It lives only in memory, so
 * nothing is saved and the user's own theme comes back as soon as the preview ends or the app restarts.
 * Pro packages can be tried without Pro; keeping one still needs Pro.
 */
object ThemeTryOn {
    private val current = MutableStateFlow<String?>(null)
    val packageId: StateFlow<String?> = current.asStateFlow()

    fun start(id: String) {
        current.value = id
    }

    /** Ends the preview, but only if [id] is the one being tried (null ends any). */
    fun stop(id: String? = null) {
        if (id == null || current.value == id) current.value = null
    }
}
