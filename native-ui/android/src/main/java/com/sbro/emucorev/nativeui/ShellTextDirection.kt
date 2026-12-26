// SPDX-FileCopyrightText: 2026 EmuCore Team
// EmuCoreV project
// Copyright (C) 2026 EmuCore Team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, write to the Free Software Foundation, Inc.,
// 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

package com.sbro.emucorev.nativeui

import android.text.BidiFormatter
import android.text.TextUtils
import android.view.View
import java.util.Locale

/**
 * Text direction of the UI language for the shell's own rasters (the Vita has no right-to-left
 * language; Arabic and Persian UI text is laid out right-to-left as Android does). Text boxes keep
 * their place on screen; inside a box the start side follows the language.
 */
object ShellTextDirection {
    fun isRtl(locale: Locale = Locale.getDefault()): Boolean =
        TextUtils.getLayoutDirectionFromLocale(locale) == View.LAYOUT_DIRECTION_RTL

    /** [text] isolated in the UI direction, so embedded titles/numbers keep their own order. */
    fun bidi(text: String, locale: Locale = Locale.getDefault()): String =
        BidiFormatter.getInstance(locale).unicodeWrap(text)

    /** Left x of a [textWidth] wide text at the start of a [boxWidth] wide box at [boxLeft]. */
    fun startX(boxLeft: Float, boxWidth: Float, textWidth: Float): Float =
        if (isRtl()) boxLeft + boxWidth - textWidth else boxLeft
}
