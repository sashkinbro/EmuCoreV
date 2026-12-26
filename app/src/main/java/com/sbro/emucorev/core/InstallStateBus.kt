// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.flow.asSharedFlow

object InstallStateBus {
    private val _events = MutableSharedFlow<Long>(extraBufferCapacity = 1)
    val events = _events.asSharedFlow()

    fun notifyCompleted() {
        _events.tryEmit(System.currentTimeMillis())
    }
}
