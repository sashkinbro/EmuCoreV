// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import com.sbro.emucorev.R

/**
 * Help previews for: Audio, plus app-level options (library, covers, folders, orientation, screen and
 * dialogs, customization, network hub entry and the Pro profile). The drawers live in the
 * AudioAppPreviews*.kt files: Kit (shared drawing), Audio, Game (in-game options) and Library.
 */
internal val audioAppPreviews: List<Pair<Int, CustomPreview>> by lazy {
    (audioAppAudioEntries + audioAppGameEntries + audioAppLibraryEntries).map { (res, preview) ->
        // Most of these drawings change the whole picture (a diagram, a screen that re-lays out), so a
        // divider would cut two unrelated pictures in half; they are shown side by side instead. Only the
        // ones where the same picture changes in place keep the draggable split.
        if (preview.layout == PreviewLayout.Split && res !in SPLIT_KEPT) {
            res to CustomPreview(preview.drawer, preview.usesScene, PreviewLayout.SideBySide, preview.labels, preview.labelText)
        } else {
            res to preview
        }
    }
}

private val SPLIT_KEPT = emptySet<Int>()
