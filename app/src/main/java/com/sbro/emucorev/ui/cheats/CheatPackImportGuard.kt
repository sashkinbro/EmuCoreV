// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.cheats

import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive

/** Once native import starts it completes atomically under the save-operation mutex. */
internal suspend fun <T> commitCheatPackIfCurrent(canCommit: () -> Boolean, import: () -> T): T? {
    currentCoroutineContext().ensureActive()
    if (!canCommit()) return null
    return import()
}
