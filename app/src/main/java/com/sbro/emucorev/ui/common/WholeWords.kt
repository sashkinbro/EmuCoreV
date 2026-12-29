// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common

import androidx.compose.foundation.text.TextAutoSize
import androidx.compose.foundation.text.modifiers.TextAutoSizeLayoutScope
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.unit.Constraints
import androidx.compose.ui.unit.TextUnit
import androidx.compose.ui.unit.sp

/**
 * For short texts in narrow places: the letters get smaller, down to [smallest], where a word would otherwise be torn
 * apart at the end of a line. Everywhere else the text keeps its [usual] size.
 */
internal data class WholeWords(private val usual: TextUnit, private val smallest: TextUnit = 8.sp) : TextAutoSize {
    override fun TextAutoSizeLayoutScope.getFontSize(constraints: Constraints, text: AnnotatedString): TextUnit {
        var size = usual.value
        while (size > smallest.value) {
            val layout = performLayout(constraints, text, size.sp)
            if ((0 until layout.lineCount - 1).none { tearsWord(text.text, layout.getLineEnd(it)) }) break
            size -= 0.5f
        }
        return size.coerceAtLeast(smallest.value).sp
    }
}

/** Whether a line that ends before [end] leaves a part of a word behind. Chinese, Japanese, Korean and Thai lines may end anywhere. */
internal fun tearsWord(text: String, end: Int): Boolean {
    if (end !in 1 until text.length) return false
    val before = text[end - 1]
    val after = text[end]
    return before.isLetterOrDigit() && after.isLetterOrDigit() && !before.breaksAnywhere() && !after.breaksAnywhere()
}

private fun Char.breaksAnywhere(): Boolean = this in '\u0E00'..'\u0EFF' || this in '\u2E80'..'\uD7FF' || this in '\uF900'..'\uFAFF' || this in '\uFF00'..'\uFFEF'
