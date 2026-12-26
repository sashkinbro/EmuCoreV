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

import org.w3c.dom.Element
import org.w3c.dom.Node
import kotlin.random.Random

/**
 * Which <liveitem> of a LiveArea <frame> is shown, as the firmware decides it.
 *
 * Template parsing (vs0:vsh/shell/livespace_db.suprx, FUN_81019ae2 per frame):
 * - First pass: every liveitem that is NOT default="on" and passes the conditions
 *   (FUN_8101c116) is stored. Conditions: with <lang> children the system language must be one
 *   of them, an <exclude-lang> naming it rejects the item; the codes are compared exactly
 *   (strcmp) against the SceSystemParamLang table ja en fr es de it nl pt ru ko ch zh fi sv da no
 *   pl pt-br en-gb tr (FUN_8101c476), so "en" does not match en-gb, nor "pt" pt-br.
 * - When the first pass stored nothing, every default="on" liveitem is stored, unconditionally
 *   (FUN_810197ec with its default flag).
 * - A frame that stored more than 5 items is dropped.
 *
 * Display (shell.elf FUN_811a364c, called when the frame is created and on each autoflip):
 * one stored item at a time; multi="o" (default) takes the next stored item after the current
 * one, starting with the first; multi="r" a random other one.
 *
 * Not modelled (no source of the values here): <cntry>/<exclude-cntry>, age limits, from/until
 * time windows, and the autoflip interval itself (the first shown item is the one returned).
 */
object LiveAreaItemSelection {
    private const val MAX_ITEMS = 5

    private fun Element.childElements(tag: String): List<Element> {
        val out = ArrayList<Element>()
        var node = firstChild
        while (node != null) {
            if (node.nodeType == Node.ELEMENT_NODE && node.nodeName == tag) out += node as Element
            node = node.nextSibling
        }
        return out
    }

    private fun isDefault(item: Element) = item.getAttribute("default").trim() == "on"

    /** FUN_8101c116, language part: <lang> must name [code], <exclude-lang> must not. */
    fun passesLanguage(item: Element, code: String): Boolean {
        val only = item.childElements("lang").map { it.textContent.trim() }
        if (only.isNotEmpty() && code !in only) return false
        return item.childElements("exclude-lang").none { it.textContent.trim() == code }
    }

    /** The liveitems the firmware stores for [frame], in template order; empty = frame dropped. */
    fun storedItems(frame: Element, language: Int): List<Element> {
        val code = VitaLanguage.liveAreaCode(language)
        val items = frame.childElements("liveitem")
        val matched = items.filter { !isDefault(it) && passesLanguage(it, code) }
        val stored = matched.ifEmpty { items.filter(::isDefault) }
        return if (stored.size > MAX_ITEMS) emptyList() else stored
    }

    /**
     * <livearea-background>/<gate> images (livespace_db FUN_8101a2de / FUN_81019efc): the first
     * image that is not default="on" and passes the conditions, else the first default="on" one.
     */
    fun chosenImage(images: List<Element>, language: Int): Element? {
        val code = VitaLanguage.liveAreaCode(language)
        return images.firstOrNull { !isDefault(it) && passesLanguage(it, code) } ?: images.firstOrNull(::isDefault)
    }

    /** The liveitem the frame shows first, or null when it shows none. */
    fun shownItem(frame: Element, language: Int, random: Random = Random.Default): Element? {
        val stored = storedItems(frame, language)
        if (stored.isEmpty()) return null
        return if (frame.getAttribute("multi").trim() == "r") stored[random.nextInt(stored.size)] else stored.first()
    }
}
