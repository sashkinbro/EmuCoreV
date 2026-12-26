// SPDX-FileCopyrightText: 2026 EmuCore Team
// EmuCoreV project
// Copyright (C) 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later
package com.sbro.emucorev.nativeui

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import java.io.File
import java.util.Locale

/** The electronic manual in a title's package: sce_sys/manual/NNN.png, or manual/<language number>/NNN.png. */
object GameManual {
    private const val MAX_PAGES = 999
    private const val MAX_PAGE_BYTES = 32L * 1024 * 1024

    /** Pages in reading order; empty when the title at [liveAreaRoot] (sce_sys/livearea/contents) has no manual. */
    fun pages(liveAreaRoot: File?, language: Int = VitaLanguage.current()): List<File> {
        val system = liveAreaRoot?.parentFile?.parentFile ?: return emptyList()
        // An update brings its own LiveArea but seldom the manual, which stays with the application.
        val application = system.parentFile?.let { title ->
            title.parentFile?.takeIf { it.name == "patch" }?.let { File(it.parentFile, "app/${title.name}/sce_sys") }
        }
        return listOfNotNull(system, application).firstNotNullOfOrNull { root ->
            val manual = File(root, "manual")
            // The system language, then the default pages, then English, then whatever there is.
            val folders = listOf(File(manual, code(language)), manual, File(manual, code(VitaLanguage.ENGLISH))) +
                manual.listFiles(File::isDirectory).orEmpty().sortedBy { it.name }
            folders.firstNotNullOfOrNull { folder -> images(folder).ifEmpty { null } }
        }.orEmpty()
    }

    fun decode(page: File): Bitmap? =
        page.takeIf { it.length() in 1..MAX_PAGE_BYTES }?.let { BitmapFactory.decodeFile(it.path) }

    private fun code(language: Int) = String.format(Locale.ROOT, "%02d", language)

    private fun images(folder: File): List<File> = folder.listFiles { file -> file.isFile && file.extension.equals("png", true) }
        .orEmpty().sortedBy { it.name.lowercase(Locale.ROOT) }.take(MAX_PAGES)
}
