// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.nativeui.shell

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.net.Uri
import org.xmlpull.v1.XmlPullParser
import org.xmlpull.v1.XmlPullParserFactory
import java.io.File
import java.util.UUID
import java.util.zip.ZipInputStream

/**
 * Custom themes in the PS Vita theme package layout: a theme.xml with
 * HomeProperty (per-page m_bgParam backgrounds), StartScreenProperty
 * (m_filePath, m_dateColor) and InfomationBarProperty (m_barColor), plus the
 * referenced images. Installed copies live in app-private storage; the
 * Home/Start screen photo choices of Settings are stored the same way.
 */
class ShellThemes(private val context: Context) {
    data class Theme(
        val id: String,
        val title: String,
        val homeBackgrounds: List<File>,
        val startScreen: File?,
        /** ARGB, or null for the default. */
        val dateColor: Int?,
        val barColor: Int?,
        /** First BackgroundParam's m_waveType (strtol at shell 0x813bd63e); null if absent. */
        val waveType: Int?,
        /** HomeProperty m_bgmFilePath (usually ATRAC9 .at9). */
        val bgm: File?,
        val provider: String?,
        /** Installed copy (Information: updated, size). */
        val dir: File,
        /** InfomationProperty m_contentVer. */
        val version: String?,
        /** m_homePreviewFilePath / m_startPreviewFilePath (the theme preview page). */
        val homePreview: File?,
        val startPreview: File?,
    )

    private val root = File(context.noBackupFilesDir, "native-themes").apply { mkdirs() }
    private val prefs = context.getSharedPreferences("native_shell_settings", Context.MODE_PRIVATE)

    /** Selected custom theme id, or null for a built-in wave theme. */
    var activeTheme: String?
        get() = prefs.getString("custom_theme", null)
        set(value) = prefs.edit().putString("custom_theme", value).apply()

    /** The former single Home photo, kept for the one-time move to every page's own background. */
    val homePhoto: File get() = File(root, "home-photo.img")

    /** A Home page background file (stored per page in the Home layout). */
    fun pageBackground(name: String): File = File(root, name)
    val startPhoto: File get() = File(root, "start-photo.img")

    fun installed(): List<Theme> = root.listFiles().orEmpty()
        .filter { it.isDirectory && File(it, "theme.xml").isFile }
        .mapNotNull { runCatching { parse(it) }.getOrNull() }
        .sortedBy { it.title.lowercase() }

    fun active(): Theme? = activeTheme?.let { id -> installed().firstOrNull { it.id == id } }

    /** Installs a theme ZIP (theme.xml at its root or in one top folder). */
    fun import(uri: Uri): Theme {
        val id = UUID.randomUUID().toString()
        val staging = File(root, ".staging-$id")
        staging.mkdirs()
        try {
            var total = 0L
            context.contentResolver.openInputStream(uri).use { raw ->
                ZipInputStream(requireNotNull(raw) { "Cannot open theme" }).use { zip ->
                    val base = staging.canonicalFile
                    while (true) {
                        val entry = zip.nextEntry ?: break
                        val target = File(staging, entry.name).canonicalFile
                        require(target.path.startsWith(base.path + File.separator)) { "Invalid theme entry" }
                        if (entry.isDirectory) { target.mkdirs(); continue }
                        target.parentFile?.mkdirs()
                        target.outputStream().use { out ->
                            val buffer = ByteArray(65536)
                            while (true) {
                                val n = zip.read(buffer)
                                if (n < 0) break
                                total += n
                                require(total <= MAX_THEME_BYTES) { "Theme is too large" }
                                out.write(buffer, 0, n)
                            }
                        }
                    }
                }
            }
            val xml = staging.walkTopDown().maxDepth(3).firstOrNull { it.name.equals("theme.xml", true) }
                ?: error("theme.xml is missing")
            val dir = File(root, id)
            check(xml.parentFile!!.renameTo(dir)) { "Cannot install theme" }
            return parse(dir)
        } finally {
            staging.deleteRecursively()
        }
    }

    fun delete(id: String) {
        File(root, id).takeIf { it.parentFile == root }?.deleteRecursively()
        if (activeTheme == id) activeTheme = null
    }

    /** Copies a picked image (Home / Start screen background). */
    fun savePhoto(uri: Uri, target: File) {
        // Write to a sibling temp file and validate it before replacing the current photo: a bad
        // or truncated pick must never destroy the existing background.
        val temp = File(target.parentFile, "${target.name}.tmp")
        try {
            context.contentResolver.openInputStream(uri).use { input ->
                requireNotNull(input) { "Cannot open image" }
                temp.outputStream().use { input.copyTo(it) }
            }
            requireNotNull(decode(temp, 64)) { "Unsupported image" }
            check(temp.renameTo(target) || (target.delete() && temp.renameTo(target))) { "Cannot replace image" }
        } finally {
            if (temp.exists()) temp.delete()
        }
    }

    private fun parse(dir: File): Theme {
        var title = dir.name
        val homeBackgrounds = ArrayList<File>()
        var startScreen: File? = null
        var dateColor: Int? = null
        var barColor: Int? = null
        var waveType: Int? = null
        var bgm: File? = null
        var provider: String? = null
        var version: String? = null
        var homePreview: File? = null
        var startPreview: File? = null
        val stack = ArrayList<String>()
        val parser = XmlPullParserFactory.newInstance().newPullParser()
        File(dir, "theme.xml").inputStream().use { input ->
            parser.setInput(input, null)
            while (parser.next() != XmlPullParser.END_DOCUMENT) {
                when (parser.eventType) {
                    XmlPullParser.START_TAG -> stack += parser.name
                    XmlPullParser.END_TAG -> stack.removeAt(stack.lastIndex)
                    XmlPullParser.TEXT -> {
                        val value = parser.text.trim()
                        if (value.isEmpty() || stack.isEmpty()) continue
                        val tag = stack.last()
                        fun file() = File(dir, value.replace('\\', '/')).canonicalFile
                            .takeIf { it.path.startsWith(dir.canonicalPath) && it.isFile }
                        when {
                            tag == "m_title" && "HomeProperty" !in stack -> title = value
                            tag == "m_imageFilePath" && "HomeProperty" in stack -> file()?.let(homeBackgrounds::add)
                            tag == "m_filePath" && "StartScreenProperty" in stack -> startScreen = file()
                            tag == "m_dateColor" -> dateColor = color(value)
                            tag == "m_barColor" -> barColor = color(value)
                            tag == "m_waveType" && waveType == null -> waveType = value.toIntOrNull()
                            tag == "m_bgmFilePath" -> bgm = file()
                            tag == "m_provider" -> provider = value
                            tag == "m_contentVer" -> version = value
                            tag == "m_homePreviewFilePath" -> homePreview = file()
                            tag == "m_startPreviewFilePath" -> startPreview = file()
                        }
                    }
                }
            }
        }
        return Theme(dir.name, title, homeBackgrounds.take(10), startScreen, dateColor, barColor, waveType, bgm, provider,
            dir, version, homePreview, startPreview)
    }

    /** Vita theme colours are written as AARRGGBB hex. */
    private fun color(value: String): Int? =
        value.removePrefix("0x").removePrefix("#").toLongOrNull(16)?.toInt()

    companion object {
        private const val MAX_THEME_BYTES = 64L * 1024 * 1024

        /**
         * BackgroundParam m_waveType -> wave effect: libpaf ScePafGraphics
         * 2E30F1B5 (0x810d4d0b) indexes the pointer table at 0x813012e8 for
         * 0..31 (`cmp r4,#0x1f; bhi`), anything else is effects_default_0512_01.
         * The shell passes the parsed value unchanged (0x810b0a46). Type 31 is
         * a custom wave from pd0:wave/waveparam.bin on the console; here it
         * uses the bundled effects_original_01 preset.
         */
        val WAVE_TYPES = listOf(
            "effects_default_0512_01", "iboot", "effects_0406_ruby", "effects_0407_purple_01",
            "effects_0408_01_orange", "effects_0411_purple_02", "effects_0415_A5", "effects_0518_dalia",
            "effects_0518_gray_FLAT", "effects_0518_ruby", "effects_A1", "effects_black",
            "effects_blue_FLAT", "effects_blueTB_0513_01", "effects_bluewhite_05", "effects_casis",
            "effects_green_0512_01", "effects_koiao_0512_01", "effects_maintosh", "effects_marrygold",
            "effects_peach_0512_001", "effects_purple_01", "effects_purplered", "effects_yellow_0512_01",
            "effects_redTB_0513_01", "effects_limegreen_0513_02", "effects_turquoise_0513_01",
            "effects_color_vari_2g_01", "effects_color_vari_2g_02", "effects_color_vari_2g_03",
            "effects_color_vari_2g_04", "effects_original_01",
        )

        fun waveEffect(type: Int): String = WAVE_TYPES.getOrNull(type) ?: WAVE_TYPES[0]

        fun decode(file: File, maxSide: Int = 1920): Bitmap? {
            if (!file.isFile) return null
            val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
            BitmapFactory.decodeFile(file.path, bounds)
            if (bounds.outWidth <= 0) return null
            var sample = 1
            while (bounds.outWidth / (sample * 2) >= maxSide || bounds.outHeight / (sample * 2) >= maxSide) sample *= 2
            return BitmapFactory.decodeFile(file.path, BitmapFactory.Options().apply { inSampleSize = sample })
        }
    }
}
