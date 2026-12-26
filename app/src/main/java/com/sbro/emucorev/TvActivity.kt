// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev

/** What a TV launcher opens. */
class TvActivity : MainActivity() {
    override val launchedFromTv: Boolean = true
}
