// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.nativeui

import java.io.File
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.PorterDuff
import android.graphics.PorterDuffXfermode
import android.graphics.Rect
import android.text.TextPaint
import android.text.TextUtils
import android.text.Layout
import android.text.StaticLayout
import android.graphics.Typeface
import android.util.Log
import org.json.JSONObject
import javax.xml.parsers.DocumentBuilderFactory
import org.xml.sax.InputSource
import org.xml.sax.SAXException
import org.w3c.dom.Element
import org.w3c.dom.Node
import java.io.ByteArrayInputStream
import java.time.Instant
import java.time.ZoneId
import java.time.format.DateTimeFormatter
import java.util.Locale
import kotlin.math.ceil

/** Decode packaged images and rasterize changed text; the C++ scene owns layout. */
class BundledImages(
    private val resources: File,
    private val upload: (Int, Int, Int, ByteArray) -> Unit,
) {
    /** Text layout from power_manage_plugin RCO template f5228777 (group de1f6be8). */
    private object LockRcoLayout {
        const val canvasWidth = 960f
        const val canvasHeight = 544f
        const val groupX = -430f
        const val groupY = -222f
        const val dateX = 10f
        const val dateY = 108f
        const val hourX = 160f
        const val minuteX = 380f
        const val separatorX = -52f
        const val amPmX = 390f
        const val textY = 0f

        // PAF text layout uses a centered widget origin and a Y-up coordinate system.
        fun screenX(localX: Float) = canvasWidth * .5f + groupX + localX
        fun screenBaseline(localY: Float) = canvasHeight * .5f - (groupY + localY)
    }

    private val clockPaint by lazy {
        Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.WHITE
            pafBold(resources, 22f)
        }
    }
    // Size measured on a real Vita (firmware 3.65).
    private val batteryPercentPaint by lazy {
        Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.WHITE
            pafBold(resources, 20f)
        }
    }
    private var previousBatteryPercent = Int.MIN_VALUE
    private val clockAmPmPaint by lazy {
        Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.WHITE
            pafBold(resources, 15f)
        }
    }
    private val lockClockPaint by lazy {
        Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = 0xfff2f2f2.toInt()
            textSize = 120f // power_manage_plugin RCO textobj 6232
            // The reference lock text is SCE Rodin Cattleya LATIN Regular (ltn0),
            // not its Bold sibling ltn4 used by the shell status clock.
            typeface = shellTypeface(resources, "ltn0", bold = false)
            setShadowLayer(1f, 0f, 1f, Color.argb(128, 0, 0, 0))
        }
    }
    private val lockAmPmPaint by lazy {
        Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = 0xfff2f2f2.toInt()
            pafBold(resources, 52f) // RCO textobj 6552, bold=true
            setShadowLayer(1f, 0f, 1f, Color.argb(128, 0, 0, 0))
        }
    }
    private val lockDatePaint by lazy {
        Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = 0xfff2f2f2.toInt()
            textSize = 32f // RCO textobj 6064
            typeface = shellTypeface(resources, "ltn0", bold = false)
            setShadowLayer(1f, 0f, 1f, Color.argb(128, 0, 0, 0))
        }
    }
    private val lockSeparatorPaint by lazy {
        Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = 0xfff2f2f2.toInt()
            textSize = 120f // RCO textobj 6736
            typeface = shellTypeface(resources, "ltn0", bold = false)
            setShadowLayer(1f, 0f, 1f, Color.argb(128, 0, 0, 0))
        }
    }
    private var previousClock: String? = null
    private var rawKeylock: Bitmap? = null
    private var lockWallpaper: Bitmap? = null

    /**
     * Translations for firmware LiveArea texts (system applications) used when
     * the UI language is none of the Vita's (its LiveArea items are then the
     * English ones, [VitaLanguage]), keyed by the English text.
     */
    var liveAreaFallbackTexts: Map<String, String> = emptyMap()

    /** Labels of the Home options (image id -> localized firmware string), set by the shell. */
    var homeOptionLabels: Map<Int, String> = emptyMap()
    private var lockTextColor: Int? = null
    private var lockDefaultColors: IntArray? = null

    /**
     * Theme Start Screen (StartScreenProperty): the image fills the page
     * surface (896x448 at 32,64 of the 960x544 lock canvas, cover-scaled) and
     * m_dateColor tints the date and clock. Null restores the default page.
     */
    fun setLockTheme(wallpaper: Bitmap?, textColor: Int?) {
        lockWallpaper?.let { if (!it.isRecycled) it.recycle() }
        lockWallpaper = wallpaper
        lockTextColor = textColor
        previousLockText = null
    }
    private var previousLockText: String? = null

    /** Uploads one pack texture under its resource id (shell applications). */
    fun loadTexture(id: Int, relativePath: String) {
        if (File(resources, relativePath).isFile) loadPngResource(id, relativePath)
    }

    /** Uploads a host raster (shell application rows and headers). */
    fun uploadBitmap(id: Int, bitmap: Bitmap) = send(id, bitmap)

    /** The text of the folder name field being edited (style 2b95f04f: 28 bold white), image [FOLDER_EDIT_TEXT_IMAGE]. */
    fun uploadFolderEditText(text: String, maxWidth: Float = 476f) {
        val bitmap = rasterFolderName(text, maxWidth)
        try { send(FOLDER_EDIT_TEXT_IMAGE, bitmap) } finally { bitmap.recycle() }
    }

    /**
     * The name of an open folder, in the title and in its edit field (real Vita: bold 28 with a soft shadow down and to
     * the right). A name too long for the field is shown with its end, the caret side.
     */
    private fun rasterFolderName(label: String, maxWidth: Float): Bitmap {
        val paint = TextPaint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.WHITE
            pafBold(resources, 28f)
            setShadowLayer(1.5f, 2.5f, 2.5f, 0x70000000)
        }
        val shown = ShellTextDirection.bidi(label)
        var start = 0
        while (start < shown.length - 1 && paint.measureText(shown, start, shown.length) > maxWidth) {
            start = shown.offsetByCodePoints(start, 1)
        }
        val text = shown.substring(start)
        // The same room on every side keeps the text centred and leaves space for the shadow.
        val pad = FOLDER_NAME_PAD
        val width = ceil(paint.measureText(text)).toInt() + 2 * pad
        val height = ceil(paint.descent() - paint.ascent()).toInt() + 2 * pad
        val bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
        // An empty name draws nothing (the stroke would leave a dot for the invisible direction marks).
        if (label.isNotEmpty()) Canvas(bitmap).drawText(text, pad.toFloat(), pad + 1f - paint.ascent(), paint)
        return bitmap
    }

    /** Title images of one folder: [FOLDER_TITLE_IMAGE_BASE] + 2 * slot (under its bubble), + 1 (open view pill). */
    fun uploadFolderTitle(slot: Int, title: String) {
        val bubble = rasterHomeTitle(title)
        try { send(FOLDER_TITLE_IMAGE_BASE + slot * 2, bubble) } finally { bubble.recycle() }
        val pill = rasterFolderName(title, 760f)
        try { send(FOLDER_TITLE_IMAGE_BASE + slot * 2 + 1, pill) } finally { pill.recycle() }
    }

    private fun loadPngResource(id: Int, relativePath: String) {
        // Straight alpha, as in the firmware texture: a premultiplied bitmap turns its transparent texels black, which
        // the linear filter then draws as a dark line along the edges.
        val straight = BitmapFactory.Options().apply { inPremultiplied = false }
        val bitmap = runCatching {
            File(resources, relativePath).inputStream().use { BitmapFactory.decodeStream(it, null, straight) }
        }.getOrNull()
        if (bitmap == null) {
            // Absent or unreadable firmware image: a neutral transparent texel, never a crash.
            Log.w("BundledImages", "Missing pack image: $relativePath")
            upload(id, 1, 1, byteArrayOf(0, 0, 0, 0))
            return
        }
        try { send(id, bitmap) } finally { bitmap.recycle() }
    }

    fun loadShellImages() {
        // Resource hashes from the reviewed indicator document, not guessed names.
        listOf("ca76be07", "4c4c733a", "d9984a1c", "78600544", "4a8ae255", "9e9cfcab", "f85f0b80",
            "56e72f16", "a5aafd9b", "32465c57", "00ea236e", "89dc8410",
            "2278fb2a", "ee958f99", "a13376bc",
            "bef34d7f", "6821404a", "94de0b89", "fbc7297e",
            "e062c41f", "fede49bf", "d29cb815", "fec9dfd8",
            // Notification list: download / application icons, button bg and glow, entry plates, frame.
            "bb2891ac", "7fe74d8e", "e1e2f764", "a753c6d6",
            "21e6334f", "0d60dc18", "fc9e90f4", "b0b3f4ad", "5a6ce783").forEach { id ->
            loadPngResource(id.toLong(16).toInt(), "images/indicator_plugin/$id.png")
        }
        // indicator_plugin progressbar style db7e2ecd: base, fore, back and signal planes.
        listOf("53e25bfa", "301ef5d2", "3315b17b", "a9315c75").forEach { id ->
            loadTexture(id.toLong(16).toInt(), "images/paf-common-resource/$id.png")
        }
        // applauncher dialog style 5515d341: base_frame and base_fill planes (Home dialogs); the
        // popup list items of type 3 (shell.elf FUN_8134513e table 8151ee6c: single / top / middle /
        // bottom plate, each with its glow); common dialog button style 41b7f005 (bg, glow).
        listOf("60501e4b", "65fe4933",
            "8c2646d7", "8cfd89bf", "7717044e", "5bc99fc5", "6d3f263e", "c54cddaa", "a80b82f6", "daed2de8",
            "74319925", "9b7bed4b",
            // Popup balloon planes with their pointer (shell.elf tables 8151eda4 / 8151ecfc).
            "97764502", "8d37c3f6", "a4e24c7b", "581892ba", "4eb6e6dc",
            // Quick menu (impose_plugin styles): button bg, close button + glow, check box + glow.
            "3d132ed4", "11c027f5", "f5b88e4a", "23f741a2", "ad721c77",
            // The round button plate under the "..." of a bubble in edit mode.
            "b86fdfd9",
            // Busy indicator ball of the waiting dialog (applauncher busyindicator texture).
            "ba195a37",
            // Folder name text_box (applauncher style 2b95f04f): plate and focus glow.
            "35e0295d", "5cd8fdbb",
            // Page background list: tick, focus frame, scroll bar base and knob.
            "3e7e52e9", "dbc4fa78", "6ec95ce2", "447350aa", "7c11e410").forEach { id ->
            loadTexture(id.toLong(16).toInt(), "images/paf-common-resource/$id.png")
        }
        loadPngResource(STATUS_HOME_ICON, "images/applauncher_plugin/56aebd5f.png")
        // Quick menu images (impose_plugin): row icons, slider knob and end icons, separator,
        // gradient, network switch icons, music transport.
        listOf("8c2e658d", "0a829e02", "375407d1", "407d36fe", "48bebf9f", "9684c4d6", "54db00a6",
            "68744fc2", "84aeb193", "5dd183bf", "5c34680b", "7937bed4", "3464cf21", "1c76b622", "ffdd8dc3",
            "cc20a8b7", "5407d026", "c6573aa8", "9aa5cd22", "03e9e310",
            // Network lamps (off, on), the "?" button and its glow.
            "dc08d24d", "932502a0", "71933f72", "72eba1cb",
            // Volume bar.
            "a662cfbb", "edd9d029", "1d5fa3cb", "7f0fbc22").forEach { id ->
            loadTexture(id.toLong(16).toInt(), "images/impose_plugin/$id.png")
        }
        // Application corner button (paf-common corner_button style 35ca8ee7).
        // Options corner button (style d7220c5c) icon 4fdb2f08.
        listOf("fb2979d5", "352ffde1", "c903feec", "60a6dc16", "4fdb2f08").forEach { id ->
            loadTexture(id.toLong(16).toInt(), "images/paf-common-resource/$id.png")
        }
        listOf(
            TOPMENU_ARROW_LEFT to "images/topmenu_plugin/8ca9d181.png",
            TOPMENU_ARROW_RIGHT to "images/topmenu_plugin/168e9e6b.png",
        ).forEach { (id, rel) ->
            if (File(resources, rel).isFile) loadPngResource(id, rel)
        }
        loadBusyImage()
        upload(0, 1, 1, byteArrayOf(-1, -1, -1, -1))
    }

    fun loadLockImages(
        catalog: List<HomeCatalogSource>,
        onHomeCatalogLoaded: (List<HomeCatalogEntry>) -> Unit = {},
    ) {
        loadShellImages()
        loadHomeImages(catalog, onHomeCatalogLoaded)
        // Lock wallpaper, original corner texture, inner peel background, and exponential lookup.
        listOf(
            CORNER_IMAGE to "effects/page_turn/textures/page_corner/mip-0.png",
            EXP_MINUS_IMAGE to "effects/lookups/exp-minus.png",
            LOCK_EMPTY_BG_IMAGE to "images/power_manage_plugin/ca707736.png",
        ).forEach { (id, path) -> loadPngResource(id, path) }
        val keylockFile = File(resources, "effects/keylock.png")
        val base = runCatching { keylockFile.inputStream().use { BitmapFactory.decodeStream(it) } }.getOrNull()
            ?: Bitmap.createBitmap(1, 1, Bitmap.Config.ARGB_8888).apply { eraseColor(Color.BLACK) }
        releaseLockWallpaper()
        rawKeylock = base
        send(RAW_KEYLOCK_IMAGE, base)
    }

    /**
     * One Home bubble supplied by the host: an installed game (its sce_sys
     * icon and LiveArea directory) or a system application.
     */
    data class HomeCatalogSource(
        val id: String,
        val title: String,
        val contentId: String,
        val icon: File,
        /** Directory holding template.xml and the images it references. */
        val liveAreaRoot: File?,
    )

    data class HomeCatalogEntry(
        val id: String,
        val title: String,
        val contentId: String,
        val iconImageId: Int,
        val labelImageId: Int,
        val icon: File,
        val liveAreaRoot: File?,
    )

    data class HomeLiveAreaSnapshot(
        val titleId: String,
        val backgroundImageId: Int,
        val backgroundRect: FloatArray,
        val gateImageId: Int,
        val gateRect: FloatArray,
        val gateStartLabelImageId: Int,
        val gateControlImageId: Int,
        val frameImageIds: IntArray,
        val frameRects: FloatArray,
        val textImageIds: IntArray,
        val textRects: FloatArray,
        val textColors: IntArray,
        val targetIds: Array<String>,
        val targetRects: FloatArray,
    )

    fun loadHomeImages(
        catalog: List<HomeCatalogSource>,
        onLoaded: (List<HomeCatalogEntry>) -> Unit = {},
    ): List<HomeCatalogEntry> {
        loadHomeLiveAreaChromeImages()
        require(catalog.size <= HOME_CATALOG_MAX_GAMES) { "Home catalog contains too many games" }
        val entries = ArrayList<HomeCatalogEntry>(catalog.size)
        val seenIds = HashSet<String>(catalog.size)
        val chipMask = File(resources, "images/indicator_plugin/fbc7297e.png")
            .takeIf { it.isFile }
            ?.inputStream()?.use { BitmapFactory.decodeStream(it) }
        try {
            for ((index, game) in catalog.withIndex()) {
                require(game.id.isNotBlank() && game.title.isNotBlank()) {
                    "Home catalog contains an empty game field"
                }
                if (!seenIds.add(game.id)) continue
                val iconImageId = HOME_ICON_IMAGE_BASE + index
                val labelImageId = HOME_LABEL_IMAGE_BASE + index
                val icon = runCatching {
                    game.icon.inputStream().use { BitmapFactory.decodeStream(it) }
                }.getOrNull() ?: continue
                try {
                    send(iconImageId, icon)
                    val chip = rasterCircularChip(icon, chipMask)
                    try {
                        send(HOME_CHIP_IMAGE_BASE + index, chip)
                    } finally {
                        chip.recycle()
                    }
                } finally {
                    icon.recycle()
                }
                val label = rasterHomeTitle(game.title)
                try {
                    send(labelImageId, label)
                } finally {
                    label.recycle()
                }
                entries += HomeCatalogEntry(
                    id = game.id,
                    title = game.title,
                    contentId = game.contentId,
                    iconImageId = iconImageId,
                    labelImageId = labelImageId,
                    icon = game.icon,
                    liveAreaRoot = game.liveAreaRoot,
                )
            }
        } finally {
            chipMask?.recycle()
        }
        // Original Home shell RCO chrome: focus halo quadrant, page dots, edit/folder chrome, Home house.
        listOf(
            HOME_FOCUS_GLOW_IMAGE to "images/applauncher_plugin/a952ef1e.png",
            HOME_FOCUS_RING_IMAGE to "images/applauncher_plugin/cf115394.png",
            HOME_PAGE_DOT_ACTIVE to "images/applauncher_plugin/21ad6d05.png",
            HOME_PAGE_DOT_INACTIVE to "images/applauncher_plugin/266627f6.png",
            STATUS_HOME_ICON to "images/applauncher_plugin/56aebd5f.png",
            EDIT_NEW_PAGE_ICON to "images/applauncher_plugin/23ab06c5.png",
            EDIT_WALLPAPER_ICON to "images/applauncher_plugin/02024c2c.png",
            FOLDER_PANEL_BG to "images/applauncher_plugin/d8cdfae1.png",
            FOLDER_TITLE_PILL to "images/applauncher_plugin/f1455f7e.png",
            FOLDER_RING to "images/applauncher_plugin/f9b2f483.png",
            // Page background list: the image tile's folder and the wave mask of the colour tiles.
            0xbce44a5c.toInt() to "images/applauncher_plugin/bce44a5c.png",
            0xe3d268a9.toInt() to "images/applauncher_plugin/e3d268a9.png",
        ).forEach { (id, relPath) ->
            if (File(resources, relPath).isFile) loadPngResource(id, relPath)
        }
        loadHomeEditLabels()
        onLoaded(entries)
        return entries
    }

    object Fixture {
        /** Parses a development catalog (preview fixture) into host sources. */
        fun fixtureCatalog(homeRoot: File): List<HomeCatalogSource> {
            val root = homeRoot.canonicalFile
            val prefix = root.path + File.separator
            fun inside(relative: String): File = File(root, relative).canonicalFile.also {
                require(it.path.startsWith(prefix)) { "Invalid fixture path: $relative" }
            }
            val catalog = JSONObject(File(root, "catalog.json").readText())
            require(catalog.getInt("version") == 1) { "Unsupported Home catalog version" }
            val games = catalog.getJSONArray("games")
            return (0 until games.length()).map { index ->
                val game = games.getJSONObject(index)
                HomeCatalogSource(
                    id = game.getString("id"),
                    title = game.getString("title"),
                    contentId = game.optString("contentId"),
                    icon = inside(game.getString("icon")),
                    liveAreaRoot = game.optJSONObject("liveArea")?.optString("template")
                        ?.takeIf { it.isNotBlank() }?.let { inside(it).parentFile },
                )
            }
        }
    }

    private fun loadHomeLiveAreaChromeImages() {
        listOf(
            0xca6a6db1.toInt() to "images/livearea_plugin/ca6a6db1.png",
            0x1e6a33de to "images/livearea_plugin/1e6a33de.png",
            LIVEAREA_GATE_GLOW_IMAGE to "images/livearea_plugin/d5dd35e7.png",
            EDIT_BACK_ICON to "images/livearea_plugin/2cac72e8.png",
            BUTTON_MANUAL to "images/livearea_plugin/2f88f589.png",
            BUTTON_SEARCH to "images/livearea_plugin/6df5c7c2.png",
            BUTTON_HELP to "images/livearea_plugin/e766f27f.png",
            0x1ed8a12d to "images/livearea_plugin/1ed8a12d.png",
            // The viewer of the games' manuals (manual_viewer.h).
            0x37a70a94 to "images/game_manual_plugin/37a70a94.png",
            0xb8fceba3.toInt() to "images/game_manual_plugin/b8fceba3.png",
            0x3afadf3a to "images/game_manual_plugin/3afadf3a.png",
            0x88312add.toInt() to "images/game_manual_plugin/88312add.png",
            0x9800b842.toInt() to "images/game_manual_plugin/9800b842.png",
            0xe1377ed4.toInt() to "images/game_manual_plugin/e1377ed4.png",
            0x7faeb297 to "images/game_manual_plugin/7faeb297.png",
            0xfa867cf0.toInt() to "images/game_manual_plugin/fa867cf0.png",
            // The passcode dialog and its number pad (passcode_pad.h).
            0xb9529baf.toInt() to "images/auth_plugin/b9529baf.png",
            0xc0375024.toInt() to "images/auth_plugin/c0375024.png",
            0xd155cab6.toInt() to "images/auth_plugin/d155cab6.png",
            0x4bdaa672 to "images/ime_plugin/4bdaa672.png",
            0x1cebb6f5 to "images/ime_plugin/1cebb6f5.png",
            0xa5e52b9c.toInt() to "images/ime_plugin/a5e52b9c.png",
            0x26ab1f0d to "images/ime_plugin/26ab1f0d.png",
            0xc4c098e0.toInt() to "images/ime_plugin/c4c098e0.png",
            0x1583cfc3 to "images/ime_plugin/1583cfc3.png",
            0xb1b8e234.toInt() to "images/ime_plugin/b1b8e234.png",
            0xffa22400.toInt() to "images/ime_plugin/ffa22400.png",
            0x2bec6256 to "images/ime_plugin/2bec6256.png",
            0x9f349c1a.toInt() to "images/ime_plugin/9f349c1a.png",
            0xc7fe4d54.toInt() to "images/ime_plugin/c7fe4d54.png",
            0xf43ea615.toInt() to "images/ime_plugin/f43ea615.png",
            0xd56c716a.toInt() to "images/ime_plugin/d56c716a.png",
            0xa6caecc6.toInt() to "images/ime_plugin/a6caecc6.png",
            0x4c875163 to "images/ime_plugin/4c875163.png",
            0x968627a0.toInt() to "images/ime_plugin/968627a0.png",
            0x505fe64e to "images/ime_plugin/505fe64e.png",
            0x3ace341c to "images/ime_plugin/3ace341c.png",
            EXP_MINUS_IMAGE to "effects/lookups/exp-minus.png",
        ).forEach { (imageId, path) ->
            if (File(resources, path).isFile) loadPngResource(imageId, path)
        }
    }

    /** [relative] under [root] with '\' read as '/' and each component matched ignoring case when the exact name is absent. */
    internal fun resolveVitaPath(root: File, relative: String): File {
        var current = root
        for (part in relative.replace('\\', '/').split('/')) {
            if (part.isEmpty() || part == ".") continue
            val exact = File(current, part)
            current = if (exact.exists() || part == "..") exact
            else current.listFiles()?.firstOrNull { it.name.equals(part, ignoreCase = true) } ?: exact
        }
        return current
    }

    /**
     * Decodes one LiveArea on demand (opening a bubble), so a large library
     * never keeps every background image resident.
     */
    fun loadHomeLiveArea(
        entry: HomeCatalogEntry,
        gameIndex: Int,
        gateStartLabel: String,
    ): HomeLiveAreaSnapshot? {
        val liveAreaRoot = entry.liveAreaRoot?.canonicalFile ?: return null
        val rootPrefix = liveAreaRoot.path + File.separator
        fun asset(relative: String): File {
            // The Vita file system takes '\' as a separator and ignores case: templates name
            // "gates\startup_german.PNG" for gates/startup_german.png (God of War Collection).
            val file = resolveVitaPath(liveAreaRoot, relative).canonicalFile
            require(file.path.startsWith(rootPrefix) && file.isFile) {
                "Invalid LiveArea asset path: $relative"
            }
            return file
        }
        val template = File(liveAreaRoot, "template.xml").takeIf { it.isFile } ?: return null
        require(template.length() <= MAX_LIVEAREA_TEMPLATE_BYTES) {
            "LiveArea template is too large for ${entry.id}"
        }
        val templateBytes = template.readBytes()
        // Reject DTDs before invoking platform XML parsers. Some Android XML
        // implementations do not support the JAXP feature flags used on desktop.
        val markupForDtdCheck = templateBytes.filter { it != 0.toByte() }
            .toByteArray().toString(Charsets.ISO_8859_1)
        require(!DOCTYPE_PATTERN.containsMatchIn(markupForDtdCheck)) {
            "LiveArea template must not contain a DOCTYPE: ${entry.id}"
        }
        val documentFactory = DocumentBuilderFactory.newInstance().apply {
            isExpandEntityReferences = false
        }
        val builder = documentFactory.newDocumentBuilder().apply {
            setEntityResolver { _, _ ->
                throw SAXException("External entities are not allowed in LiveArea templates")
            }
        }
        val document = builder.parse(InputSource(ByteArrayInputStream(templateBytes)))
        val root = document.documentElement
        require(root.tagName == "livearea") {
            "Unsupported LiveArea root tag for ${entry.id}"
        }
        val styleSpec = LiveAreaStyles.resolve(root.getAttribute("style"))
        var nextImageId = LIVEAREA_IMAGE_BASE + gameIndex * LIVEAREA_IMAGE_SLOTS_PER_GAME
        fun uploadAsset(relative: String): Pair<Int, Bitmap> {
            require(nextImageId < LIVEAREA_IMAGE_BASE + (gameIndex + 1) * LIVEAREA_IMAGE_SLOTS_PER_GAME) {
                "Too many LiveArea images for ${entry.id}"
            }
            val imageId = nextImageId++
            val bitmap = asset(relative).inputStream().use {
                requireNotNull(BitmapFactory.decodeStream(it)) { "Invalid LiveArea image: $relative" }
            }
            try {
                send(imageId, bitmap)
            } catch (error: Exception) {
                bitmap.recycle()
                throw error
            }
            return imageId to bitmap
        }

        val backgroundRect = styleSpec.backgroundRect
        // The shell's own applications speak its UI language, as their names do; games follow the system language.
        val systemApp = liveAreaRoot.startsWith(File(resources, "system-apps").canonicalFile)
        val language = if (systemApp) VitaLanguage.forLocale(Locale.getDefault()) else VitaLanguage.current()
        val selectedBackground = LiveAreaItemSelection.chosenImage(
            root.children("livearea-background").firstOrNull()?.children("image").orEmpty(), language)
            ?.directText().orEmpty()
        val backgroundPair = selectedBackground.takeIf { it.isNotBlank() }?.let { uploadAsset(it) }
        val backgroundId = backgroundPair?.first ?: 0
        backgroundPair?.second?.recycle()

        val startupImage = LiveAreaItemSelection.chosenImage(
            root.children("gate").firstOrNull()?.children("startup-image").orEmpty(), language)
            ?.directText().orEmpty()
        val gatePair = startupImage.takeIf { it.isNotBlank() }
            ?.let { uploadAsset(it) }
        val gateId = gatePair?.first ?: 0
        gatePair?.second?.recycle()

        var gateStartLabelImageId = 0
        if (gateStartLabel.isNotBlank()) {
            require(nextImageId < LIVEAREA_IMAGE_BASE + (gameIndex + 1) * LIVEAREA_IMAGE_SLOTS_PER_GAME) {
                "Too many LiveArea images for ${entry.id}"
            }
            val label = rasterGateStartLabel(gateStartLabel)
            try {
                gateStartLabelImageId = nextImageId++
                send(gateStartLabelImageId, label)
            } finally {
                label.recycle()
            }
        }

        val frameImageIds = ArrayList<Int>()
        val frameRects = ArrayList<Float>()
        val textImageIds = ArrayList<Int>()
        val textRects = ArrayList<Float>()
        val textColors = ArrayList<Int>()
        val targetIds = ArrayList<String>()
        val targetRects = ArrayList<Float>()
        targetIds += entry.id
        targetRects += styleSpec.gateRect.toList()
        // The buttons hanging from the upper edge of the page (template f88dee04), 112 px apart around its middle. Only
        // those that do something here: the store, the update and the PlayStation Plus buttons are left out.
        val buttons = when {
            systemApp -> if (entry.id == SETTINGS_ID) listOf(BUTTON_HELP to TARGET_HELP) else emptyList()
            else -> listOfNotNull(BUTTON_SEARCH to TARGET_SEARCH,
                (BUTTON_MANUAL to TARGET_MANUAL).takeIf { GameManual.pages(entry.liveAreaRoot).isNotEmpty() })
        }
        buttons.forEachIndexed { index, (image, target) ->
            val rect = listOf(440f + 112f * (index - (buttons.size - 1) * .5f), 39f, 80f, 77.5f)
            frameImageIds += image
            frameRects += rect
            targetIds += target
            targetRects += rect
        }

        for (frame in root.children("frame")) {
            val frameId = frame.getAttribute("id")
            val frameRect = styleSpec.frameRects[frameId] ?: continue
            // One liveitem per frame, chosen as the firmware does (LiveAreaItemSelection).
            for (liveItem in listOfNotNull(LiveAreaItemSelection.shownItem(frame, language))) {
                var itemImageRect: FloatArray? = null
                val imageElement = liveItem.children("image").firstOrNull()
                if (imageElement != null) {
                    val relative = imageElement.directText()
                    if (relative.isNotBlank()) {
                        val pair = uploadAsset(relative)
                        val bitmap = pair.second
                        val rect = styleSpec.imageRect(frameId, imageElement, bitmap.width, bitmap.height)
                        itemImageRect = rect
                        bitmap.recycle()
                        frameImageIds += pair.first
                        frameRects += rect.toList()
                    }
                }

                val textElement = liveItem.children("text").firstOrNull()
                if (textElement != null) {
                    val align = textElement.getAttribute("align").ifBlank { "center" }
                    val valign = textElement.getAttribute("valign").ifBlank { "center" }
                    val yOffset = textElement.getAttribute("y").toFloatOrNull() ?: 0f
                    // System applications' firmware texts (their templates have one item per Vita
                    // language) in the UI language when the Vita has no such language.
                    val translate = systemApp && !VitaLanguage.isVitaLanguage(Locale.getDefault())
                    val runs = textElement.children("str").mapNotNull { str ->
                        val content = str.textContent.orEmpty().let { text ->
                            if (translate) liveAreaFallbackTexts[text.trim()] ?: text else text
                        }
                        if (content.isBlank()) return@mapNotNull null
                        LiveAreaTextRun(
                            text = content,
                            size = str.getAttribute("size").toFloatOrNull() ?: 19.2f,
                            color = str.getAttribute("color").let {
                                liveAreaColor(it)
                            },
                        )
                    }
                    // The <str> runs of one <text> follow each other on one line; they are not
                    // alternatives to draw on top of each other.
                    if (runs.isNotEmpty()) {
                        // A text box is as wide as its width attribute (the frame when there is none) and wraps inside it:
                        // a long description must not become one line wider than a texture (Virtua Tennis 4).
                        val boxWidth = textElement.getAttribute("width").toFloatOrNull()?.takeIf { it > 0f } ?: frameRect[2]
                        val boxHeight = textElement.getAttribute("height").toFloatOrNull()?.takeIf { it > 0f } ?: frameRect[3]
                        val textBitmap = if (runs.size == 1) rasterLiveAreaText(runs[0].text, runs[0].size, boxWidth, boxHeight)
                            else rasterLiveAreaRuns(runs)
                        // One run is tinted by native; several carry their own colours.
                        val color = if (runs.size == 1) runs[0].color else Color.WHITE
                        try {
                            val image = itemImageRect
                            val rect = if (textElement.getAttribute("origin") == "image" && image != null) {
                                // Text placed against its item's image (e.g. outside-right).
                                val w = textBitmap.width.toFloat()
                                val h = textBitmap.height.toFloat()
                                val x = when (align) {
                                    "outside-right" -> image[0] + image[2]
                                    "outside-left" -> image[0] - w
                                    "left" -> image[0]
                                    "right" -> image[0] + image[2] - w
                                    else -> image[0] + (image[2] - w) * .5f
                                }
                                val y = when (valign) {
                                    "outside-top" -> image[1] - h
                                    "outside-bottom" -> image[1] + image[3]
                                    "top" -> image[1]
                                    "bottom" -> image[1] + image[3] - h
                                    else -> image[1] + (image[3] - h) * .5f
                                } - yOffset
                                floatArrayOf(x, y, w, h)
                            } else styleSpec.textRect(
                                frameRect, textBitmap.width.toFloat(), textBitmap.height.toFloat(),
                                align, valign, yOffset,
                            )
                            val imageId = nextImageId++
                            require(imageId < LIVEAREA_IMAGE_BASE + (gameIndex + 1) * LIVEAREA_IMAGE_SLOTS_PER_GAME) {
                                "Too many LiveArea images for ${entry.id}"
                            }
                            send(imageId, textBitmap)
                            textImageIds += imageId
                            textRects += rect.toList()
                            textColors += color
                        } finally {
                            textBitmap.recycle()
                        }
                    }
                }

                val target = liveItem.children("target").firstOrNull()?.textContent.orEmpty()
                    .replace(Regex("\\s+"), "")
                if (target.isNotBlank()) {
                    targetIds += target
                    targetRects += frameRect.toList()
                }
            }
        }
        // <title color>: the name of the application in the top left corner of the page (real Vita, system applications).
        root.children("title").firstOrNull()?.takeIf { it.getAttribute("hidden") != "on" && entry.title.isNotBlank() }?.let {
            val bitmap = rasterLiveAreaText(entry.title, 28f, 320f, 40f)
            try {
                val imageId = nextImageId++
                send(imageId, bitmap)
                textImageIds += imageId
                textRects += listOf(TITLE_X, TITLE_CENTER_Y - bitmap.height * .5f, bitmap.width.toFloat(), bitmap.height.toFloat())
                textColors += liveAreaColor(it.getAttribute("color"))
            } finally {
                bitmap.recycle()
            }
        }
        sendIndexImages(entry)
        val snapshot = HomeLiveAreaSnapshot(
            titleId = entry.id,
            backgroundImageId = backgroundId,
            backgroundRect = if (backgroundId == 0) FloatArray(4) else backgroundRect,
            gateImageId = gateId,
            gateRect = if (gateId == 0) FloatArray(4) else styleSpec.gateRect,
            gateStartLabelImageId = gateStartLabelImageId,
            gateControlImageId = if (gateId == 0) 0 else LIVEAREA_START_CONTROL_IMAGE,
            frameImageIds = frameImageIds.toIntArray(),
            frameRects = frameRects.toFloatArray(),
            textImageIds = textImageIds.toIntArray(),
            textRects = textRects.toFloatArray(),
            textColors = textColors.toIntArray(),
            targetIds = targetIds.toTypedArray(),
            targetRects = targetRects.toFloatArray(),
        )
        return snapshot
    }

    /** Icon and vertical title of a page in the index of open pages (paf/page_index). */
    private fun sendIndexImages(entry: HomeCatalogEntry) {
        val base = INDEX_IMAGE_BASE + 2 * (entry.iconImageId - HOME_ICON_IMAGE_BASE)
        runCatching { entry.icon.inputStream().use { BitmapFactory.decodeStream(it) } }.getOrNull()?.let { icon ->
            val mask = File(resources, "images/indicator_plugin/fbc7297e.png").takeIf { it.isFile }
                ?.inputStream()?.use { BitmapFactory.decodeStream(it) }
            val chip = rasterCircularChip(icon, mask, 156)
            try { send(base, chip) } finally { chip.recycle(); icon.recycle(); mask?.recycle() }
        }
        val title = rasterIndexTitle(entry.title)
        try { send(base + 1, title) } finally { title.recycle() }
    }

    /** At most two lines of 29 px, drawn at twice that size: the shell turns the picture a quarter to the right. */
    private fun rasterIndexTitle(title: String): Bitmap {
        val paint = TextPaint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.WHITE
            textSize = 58f
            typeface = homeTitleTypeface
            style = Paint.Style.FILL_AND_STROKE
            strokeWidth = 2.4f
            strokeJoin = Paint.Join.ROUND
            setShadowLayer(4f, 2f, 4f, 0xB0000000.toInt())
        }
        val pitch = 69f
        val layout = StaticLayout.Builder.obtain(title, 0, title.length, paint, INDEX_TITLE_WIDTH - 12)
            .setMaxLines(2).setEllipsize(TextUtils.TruncateAt.END).setIncludePad(false)
            .setLineSpacing(pitch - (paint.descent() - paint.ascent()), 1f).build()
        val bitmap = Bitmap.createBitmap(INDEX_TITLE_WIDTH, INDEX_TITLE_HEIGHT, Bitmap.Config.ARGB_8888)
        val canvas = Canvas(bitmap)
        // The middle of the capitals of all lines together stands on the middle of the picture.
        val capital = Rect().also { paint.getTextBounds("H", 0, 1, it) }.height()
        val first = layout.getLineBaseline(0) - capital * .5f
        canvas.translate(4f, INDEX_TITLE_HEIGHT * .5f - first - (layout.lineCount - 1) * pitch * .5f)
        layout.draw(canvas)
        return bitmap
    }

    /** A template colour: "#rrggbb" or "#rrggbbaa" (alpha last, unlike Android). */
    private fun liveAreaColor(value: String): Int {
        val digits = value.trim().removePrefix("#")
        val number = digits.toLongOrNull(16) ?: return Color.WHITE
        return when (digits.length) {
            6 -> (0xff000000L or number).toInt()
            8 -> ((number ushr 8) or ((number and 0xff) shl 24)).toInt()
            else -> Color.WHITE
        }
    }

    private class LiveAreaTextRun(val text: String, val size: Float, val color: Int)

    /** Several <str> runs of one <text>, side by side on a shared baseline, in their own colours. */
    private fun rasterLiveAreaRuns(runs: List<LiveAreaTextRun>): Bitmap {
        val typeface = shellTypeface(resources, "ltn0", bold = false)
        val paints = runs.map { run ->
            TextPaint(LIVEAREA_TEXT_FLAGS).apply {
                color = run.color
                textSize = pafTextSize(run.size)
                this.typeface = typeface
            }
        }
        val ascent = paints.maxOf { -it.ascent() }
        val descent = paints.maxOf { it.descent() }
        val width = ceil(runs.indices.sumOf { paints[it].measureText(runs[it].text).toDouble() }).toInt().coerceAtLeast(1)
        val bitmap = Bitmap.createBitmap(width, ceil(ascent + descent).toInt().coerceAtLeast(1), Bitmap.Config.ARGB_8888)
        val canvas = Canvas(bitmap)
        var x = 0f
        runs.forEachIndexed { index, run ->
            canvas.drawText(run.text, x, ascent + run.size * TEXT_DROP, paints[index])
            x += paints[index].measureText(run.text)
        }
        return bitmap
    }

    private fun rasterLiveAreaText(text: String, size: Float, maxWidth: Float, maxHeight: Float): Bitmap {
        val paint = TextPaint(LIVEAREA_TEXT_FLAGS).apply {
            color = Color.WHITE
            textSize = pafTextSize(size)
            typeface = shellTypeface(resources, "ltn0", bold = false)
        }
        val single = text.trim()
        if ('\n' in single || paint.measureText(single) > maxWidth) {
            // Wrapped inside the box; lines that do not fit its height are cut (PROVISIONAL: no word-scroll animation).
            val boxWidth = maxWidth.toInt().coerceAtLeast(1)
            val paragraph = single.lines().joinToString(" ") { it.trim() }.replace(Regex(" +"), " ")
            val layout = StaticLayout.Builder.obtain(paragraph, 0, paragraph.length, paint, boxWidth)
                .setAlignment(Layout.Alignment.ALIGN_NORMAL)
                .setIncludePad(false)
                .build()
            val height = layout.height.coerceAtMost(maxHeight.toInt()).coerceAtLeast(1)
            val bitmap = Bitmap.createBitmap(boxWidth, height, Bitmap.Config.ARGB_8888)
            layout.draw(Canvas(bitmap))
            return bitmap
        }
        val width = ceil(paint.measureText(text)).toInt().coerceAtLeast(1)
        val height = ceil(paint.descent() - paint.ascent()).toInt().coerceAtLeast(1)
        val bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
        Canvas(bitmap).drawText(text, 0f, -paint.ascent() + size * TEXT_DROP, paint)
        return bitmap
    }

    fun rasterGateStartLabel(label: String): Bitmap {
        val text = ShellTextDirection.bidi(label)
        val paint = TextPaint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.WHITE
            pafBold(resources, 24f)
        }
        // The original control is 136 px wide; longer translations widen it
        // (16 px side padding inside the 3x1 slices) up to 260 px, beyond which
        // the label is condensed to fit rather than overflowing the capsule.
        val textWidth = paint.measureText(text)
        val width = ceil(textWidth + 32f).toInt().coerceIn(136, 260)
        if (textWidth > width - 32f) paint.textScaleX = (width - 32f) / textWidth
        val bitmap = Bitmap.createBitmap(width, 36, Bitmap.Config.ARGB_8888)
        val baseline = (36f - (paint.descent() + paint.ascent())) * 0.5f
        val x = (width - paint.measureText(text)) * 0.5f
        Canvas(bitmap).drawText(text, x, baseline, paint)
        return bitmap
    }

    private fun rasterCircularChip(icon: Bitmap, mask: Bitmap?, size: Int = 48): Bitmap {
        val out = Bitmap.createBitmap(size, size, Bitmap.Config.ARGB_8888)
        val canvas = Canvas(out)
        val paint = Paint(Paint.ANTI_ALIAS_FLAG or Paint.FILTER_BITMAP_FLAG)
        canvas.drawBitmap(icon, null, Rect(0, 0, size, size), paint)
        if (mask != null) {
            paint.xfermode = PorterDuffXfermode(PorterDuff.Mode.DST_IN)
            canvas.drawBitmap(mask, null, Rect(0, 0, size, size), paint)
        }
        return out
    }

    /**
     * Popup list item label (paf common style a41017d6, textobj: font_size 28, bold, emboss, white;
     * the 19/18 firmware font scale of the shell). Emboss = libpaf draw mode 3 (graph text draw
     * FUN_81092a8e, TextStyle attribute 0xd) through paf/cg/drawobj/basic_emboss.fp: with C the
     * glyph sample and P the premultiplied samples one offset (uniform sa2) away,
     * rgb = C.rgb + (P(-1,-1) + P(0,-1) + P(1,-1) - P(-1,1) - P(0,1) - P(1,1)) * 1/6 (literal
     * 0x3156), alpha = C.a, times the text colour. PROVISIONAL: the offset uniform is taken as one
     * texel down-positive (its value is set by code not traced).
     */
    fun rasterOptionLabel(label: String): Bitmap {
        val text = ShellTextDirection.bidi(label)
        val paint = TextPaint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.WHITE
            pafBold(resources, 28f)
        }
        // A label wider than the longest list row gets a smaller font (real Vita: 636 px for "Intellectual Property
        // Notices" in Russian, which is 733 px at the full size).
        val full = paint.measureText(text)
        if (full > OPTION_LABEL_MAX) paint.pafBold(paint.typeface, paint.textSize * OPTION_LABEL_MAX / full)
        val width = ceil(paint.measureText(text)).toInt().coerceIn(1, OPTION_LABEL_MAX.toInt() + 2)
        val height = ceil(paint.descent() - paint.ascent()).toInt() + 2
        val bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
        Canvas(bitmap).drawText(text, 0f, -paint.ascent(), paint)
        emboss(bitmap)
        return bitmap
    }

    // basic_emboss.fp on a glyph image of one grey [level] (premultiplied white = alpha), in place.
    private fun emboss(bitmap: Bitmap, level: Int = 255) {
        val w = bitmap.width
        val h = bitmap.height
        val src = IntArray(w * h)
        bitmap.getPixels(src, 0, w, 0, 0, w, h)
        fun a(x: Int, y: Int): Int = if (x < 0 || y < 0 || x >= w || y >= h) 0 else src[y * w + x] ushr 24
        val out = IntArray(w * h)
        for (y in 0 until h) for (x in 0 until w) {
            val alpha = a(x, y)
            if (alpha == 0) continue
            val edge = (a(x - 1, y - 1) + a(x, y - 1) + a(x + 1, y - 1) -
                a(x - 1, y + 1) - a(x, y + 1) - a(x + 1, y + 1)) / 6f
            val c = (level + edge).coerceIn(0f, 255f).toInt()
            out[y * w + x] = (alpha shl 24) or (c shl 16) or (c shl 8) or c
        }
        bitmap.setPixels(out, 0, w, 0, 0, w, h)
    }

    /**
     * Notification balloon message (indicator_plugin string 187da0f4), matched on a real Vita frame: bold 28, grey
     * 0x6E, embossed; baseline 32 px into a 44 px tall image.
     */
    fun loadNotificationText(message: String) {
        val text = ShellTextDirection.bidi(message)
        val paint = TextPaint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.WHITE
            pafBold(resources, 28f)
        }
        val width = ceil(paint.measureText(text)).toInt() + 8
        val bitmap = Bitmap.createBitmap(width.coerceIn(8, 900), 44, Bitmap.Config.ARGB_8888)
        try {
            Canvas(bitmap).drawText(text, 4f, 32f, paint)
            emboss(bitmap, 0x6E)
            send(NOTIFICATION_TEXT_IMAGE, bitmap)
        } finally { bitmap.recycle() }
    }

    private fun loadHomeEditLabels() {
        // A folder's title under its bubble: folders carry the firmware default name (applauncher
        // ec7f98d1, native_ui_new_folder) and are not renamed here.
        homeOptionLabels[FOLDER_LABEL_IMAGE]?.let { text ->
            val folderTitle = rasterHomeTitle(text)
            try { send(FOLDER_LABEL_IMAGE, folderTitle) } finally { folderTitle.recycle() }
            val pillTitle = rasterFolderName(text, 760f)
            try { send(FOLDER_PILL_TITLE_IMAGE, pillTitle) } finally { pillTitle.recycle() }
        }

        homeOptionLabels[INDEX_HOME_TITLE_IMAGE]?.let { text ->
            val title = rasterIndexTitle(text)
            try { send(INDEX_HOME_TITLE_IMAGE, title) } finally { title.recycle() }
        }

        // Title options (shell.cpp edit_*_label_id): localized firmware strings in the popup list
        // item label style a41017d6 (paf common: 28 px, bold, emboss, white).
        for (id in listOf(EDIT_CREATE_FOLDER_LABEL, EDIT_DELETE_LABEL, EDIT_UPDATE_HISTORY_LABEL, EDIT_INFORMATION_LABEL)) {
            val text = homeOptionLabels[id] ?: continue
            val label = rasterOptionLabel(text)
            try { send(id, label) } finally { label.recycle() }
        }
    }

    private class LiveAreaStyleSpec(
        val gateRect: FloatArray,
        val frameRects: Map<String, FloatArray>,
    ) {
        val backgroundRect = floatArrayOf(60f, 44f, 840f, 500f)

        fun imageRect(frameId: String, element: Element, sourceWidth: Int, sourceHeight: Int): FloatArray {
            val frame = requireNotNull(frameRects[frameId]) { "Unsupported frame: $frameId" }
            val width = minOf(sourceWidth.toFloat(), frame[2])
            val height = minOf(sourceHeight.toFloat(), frame[3])
            val xOffset = element.getAttribute("x").toFloatOrNull() ?: 0f
            val yOffset = element.getAttribute("y").toFloatOrNull() ?: 0f
            val align = element.getAttribute("align").ifBlank { "center" }
            val valign = element.getAttribute("valign").ifBlank { "center" }
            var x = frame[0] + when (align) {
                "left" -> if (xOffset >= 0) 0f else (frame[2] - width) * .5f + xOffset
                "right" -> if (xOffset <= 0) frame[2] - width + xOffset else (frame[2] - width) * .5f + xOffset
                else -> (frame[2] - width) * .5f + xOffset
            }
            var y = frame[1] + when (valign) {
                "top" -> if (yOffset <= 0) 0f else (frame[3] - height) * .5f - yOffset
                "bottom" -> if (yOffset >= 0) frame[3] - height - yOffset else (frame[3] - height) * .5f - yOffset
                else -> (frame[3] - height) * .5f - yOffset
            }
            x = x.coerceIn(frame[0], frame[0] + frame[2] - width)
            y = y.coerceIn(frame[1], frame[1] + frame[3] - height)
            return floatArrayOf(x, y, width, height)
        }

        fun textRect(
            frame: FloatArray,
            width: Float,
            height: Float,
            align: String,
            valign: String,
            yOffset: Float,
        ): FloatArray {
            val x = frame[0] + when (align) {
                "left" -> 0f
                "right" -> frame[2] - width
                else -> (frame[2] - width) * .5f
            }
            val y = frame[1] + when (valign) {
                "top" -> 0f
                "bottom" -> frame[3] - height
                else -> (frame[3] - height) * .5f
            } - yOffset
            return floatArrayOf(x, y, width, height)
        }
    }

    /** Reconstructed LiveArea A1..A5 / Browser / CM / PSMobile coordinate specs from live_area.cpp. */
    private object LiveAreaStyles {
        private fun rect(posX: Float, posY: Float, w: Float, h: Float) =
            floatArrayOf(960f - posX, 544f - posY, w, h)

        private val specs = mapOf(
            "a1" to LiveAreaStyleSpec(
                gateRect = rect(620f, 361f, 280f, 158f),
                frameRects = mapOf(
                    "frame1" to rect(900f, 414f, 260f, 260f),
                    "frame2" to rect(320f, 414f, 260f, 260f),
                    "frame3" to rect(900f, 154f, 840f, 150f),
                ),
            ),
            "a2" to LiveAreaStyleSpec(
                gateRect = rect(620f, 395f, 280f, 158f),
                frameRects = mapOf(
                    "frame1" to rect(900f, 404f, 260f, 400f),
                    "frame2" to rect(320f, 404f, 260f, 400f),
                    "frame3" to rect(640f, 204f, 320f, 200f),
                ),
            ),
            "a3" to LiveAreaStyleSpec(
                gateRect = rect(620f, 395f, 280f, 158f),
                frameRects = mapOf(
                    "frame1" to rect(900f, 414f, 260f, 200f),
                    "frame2" to rect(320f, 414f, 260f, 200f),
                    "frame3" to rect(900f, 214f, 260f, 210f),
                    "frame4" to rect(640f, 214f, 320f, 210f),
                    "frame5" to rect(320f, 214f, 260f, 210f),
                ),
            ),
            "a4" to LiveAreaStyleSpec(
                gateRect = rect(620f, 395f, 280f, 158f),
                frameRects = mapOf(
                    "frame1" to rect(900f, 414f, 260f, 200f),
                    "frame2" to rect(320f, 414f, 260f, 200f),
                    "frame3" to rect(900f, 214f, 840f, 70f),
                    "frame4" to rect(900f, 144f, 840f, 70f),
                    "frame5" to rect(900f, 74f, 840f, 70f),
                ),
            ),
            "a5" to LiveAreaStyleSpec(
                gateRect = rect(380f, 395f, 280f, 158f),
                frameRects = mapOf(
                    "frame1" to rect(900f, 412f, 480f, 68f),
                    "frame2" to rect(900f, 344f, 480f, 68f),
                    "frame3" to rect(900f, 276f, 480f, 68f),
                    "frame4" to rect(900f, 208f, 480f, 68f),
                    "frame5" to rect(900f, 140f, 480f, 68f),
                    "frame6" to rect(900f, 72f, 480f, 68f),
                    "frame7" to rect(420f, 214f, 360f, 210f),
                ),
            ),
            "browser" to LiveAreaStyleSpec(
                gateRect = rect(381f, 395f, 280f, 158f),
                frameRects = mapOf(
                    "frame1" to rect(890f, 405f, 472f, 50f),
                    "frame2" to rect(890f, 355f, 472f, 50f),
                    "frame3" to rect(890f, 305f, 472f, 50f),
                    "frame4" to rect(890f, 255f, 472f, 50f),
                    "frame5" to rect(890f, 205f, 472f, 50f),
                    "frame6" to rect(890f, 155f, 472f, 50f),
                    "frame7" to rect(890f, 105f, 472f, 50f),
                    "frame8" to rect(890f, 55f, 472f, 50f),
                    "frame9" to rect(381f, 223f, 282f, 108f),
                    "frame10" to rect(381f, 115f, 282f, 108f),
                ),
            ),
            "content_manager" to LiveAreaStyleSpec(
                gateRect = rect(620f, 361f, 280f, 158f),
                frameRects = emptyMap(),
            ),
            "psmobile" to LiveAreaStyleSpec(
                gateRect = rect(380f, 345f, 280f, 158f),
                frameRects = mapOf(
                    "frame1" to rect(866f, 414f, 446f, 154f),
                    "frame2" to rect(866f, 249.5f, 446f, 109f),
                    "frame3" to rect(866f, 119f, 196f, 58f),
                    "frame4" to rect(866f, 34f, 772f, 30f),
                ),
            ),
        )

        fun resolve(style: String): LiveAreaStyleSpec =
            specs[style.lowercase(Locale.ROOT)] ?: specs.getValue("a3")
    }

    private fun Element.children(tag: String): List<Element> {
        val result = ArrayList<Element>()
        var child = firstChild
        while (child != null) {
            if (child.nodeType == Node.ELEMENT_NODE) {
                val element = child as Element
                if (element.tagName == tag) result += element
            }
            child = child.nextSibling
        }
        return result
    }

    private fun Element.directText(): String {
        var child = firstChild
        while (child != null) {
            if (child.nodeType == Node.TEXT_NODE || child.nodeType == Node.CDATA_SECTION_NODE) {
                val text = child.textContent.trim()
                if (text.isNotEmpty()) return text
            }
            child = child.nextSibling
        }
        return ""
    }

    private fun rasterHomeTitle(title: String): Bitmap {
        // Metrics matched against genuine SceShell Home frames rendered by the
        // emulated firmware on the same panel (tools/shell-research/completion-fix-home.png):
        // Rodin LATIN Regular (ltn0) at an effective 19 px em with ~0.5 px glyph
        // emboldening (IoU 0.70 vs 0.35 for the former plain 18 px), 23 px line
        // pitch, wrap width between 148 and 159 px, and the LAST line's baseline
        // anchored 92 px below the bubble centre (two-line titles grow upward).
        val paint = TextPaint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.WHITE
            textSize = HOME_LABEL_TEXT_SIZE
            typeface = homeTitleTypeface
            style = Paint.Style.FILL_AND_STROKE
            strokeWidth = HOME_LABEL_EMBOLDEN
            strokeJoin = Paint.Join.ROUND
            setShadowLayer(2.2f, 0.8f, 1.5f, 0xD8000000.toInt())
        }
        // Wrap greedily into at most two lines; an overflowing second line is
        // cut at a character boundary with trailing spaces removed before the
        // ellipsis, as the original shell shows "Speed™ Most…".
        val width = HOME_LABEL_MAX_WIDTH
        val wrapped = StaticLayout.Builder.obtain(title, 0, title.length, paint, width.toInt())
            .setAlignment(Layout.Alignment.ALIGN_CENTER)
            .setIncludePad(false)
            .build()
        val lines = ArrayList<String>(2)
        for (line in 0 until minOf(2, wrapped.lineCount)) {
            val end = if (line == 1) title.length else wrapped.getLineEnd(line)
            lines += title.substring(wrapped.getLineStart(line), end).trim()
        }
        // Cut by whole grapheme clusters (never half a surrogate pair, combining mark or emoji).
        fun ellipsized(line: String): String {
            val breaks = java.text.BreakIterator.getCharacterInstance(Locale.getDefault()).apply { setText(line) }
            var end = breaks.last()
            while (end > 0 && paint.measureText(line.substring(0, end).trimEnd() + ELLIPSIS) > width) end = breaks.previous()
            return line.substring(0, end.coerceAtLeast(0)).trimEnd() + ELLIPSIS
        }
        if (lines.size == 2 && (wrapped.lineCount > 2 || paint.measureText(lines[1]) > width)) {
            lines[1] = ellipsized(lines[1])
        } else if (lines.size == 1 && paint.measureText(lines[0]) > width) {
            lines[0] = ellipsized(lines[0])
        }
        val bitmap = Bitmap.createBitmap(
            HOME_LABEL_BITMAP_WIDTH, HOME_LABEL_HEIGHT, Bitmap.Config.ARGB_8888,
        )
        val canvas = Canvas(bitmap)
        lines.forEachIndexed { index, text ->
            val baseline = HOME_LABEL_LAST_BASELINE - (lines.size - 1 - index) * HOME_LABEL_LINE_PITCH
            canvas.drawText(text, (HOME_LABEL_BITMAP_WIDTH - paint.measureText(text)) * .5f, baseline, paint)
        }
        return bitmap
    }

    private val homeTitleTypeface: Typeface by lazy {
        shellTypeface(resources, "ltn0", bold = false)
    }

    /**
     * Settings > Date & Time > Date Format (SceSystemParamDateFormat: 0 YYYY/MM/DD, 1 DD/MM/YYYY,
     * 2 MM/DD/YYYY): the lock date puts the day first for DD/MM/YYYY (PROVISIONAL: the firmware's
     * per-format lock date pattern is not traced).
     */
    @Volatile var lockDateFormat = 2

    fun updateLockClock(status: DeviceStatusSource.Snapshot) {
        val instant = Instant.ofEpochSecond(status.epochMinute * 60)
        val zone = ZoneId.of(status.timeZoneId)
        val locale = Locale.getDefault()
        val hourText = DateTimeFormatter.ofPattern(if (status.use24HourClock) "HH" else "h", locale)
            .withZone(zone).format(instant)
        val minuteText = DateTimeFormatter.ofPattern("mm", locale).withZone(zone).format(instant)
        val amPmText = if (!status.use24HourClock) {
            DateTimeFormatter.ofPattern("a", locale).withZone(zone).format(instant)
        } else ""
        // The source lock date (English firmware) is a full month, day, and parenthesized weekday;
        // other languages take the order and punctuation of their own locale for the same fields.
        val dayFirst = lockDateFormat == 1
        val datePattern = if (locale.language == "en") (if (dayFirst) "d MMMM (EEEE)" else "MMMM d (EEEE)")
            else android.text.format.DateFormat.getBestDateTimePattern(locale, if (dayFirst) "dMMMMEEEE" else "MMMMdEEEE")
        val dateText = DateTimeFormatter.ofPattern(datePattern, locale)
            .withZone(zone).format(instant)

        val combinedKey = "$hourText|$minuteText|$amPmText|$dateText"
        if (combinedKey == previousLockText) return
        val base = rawKeylock ?: return
        val composited = base.copy(Bitmap.Config.ARGB_8888, true)
        val canvas = Canvas(composited)
        lockWallpaper?.takeIf { !it.isRecycled }?.let { image ->
            val page = android.graphics.RectF(32f, 64f, 928f, 512f)
            val scale = maxOf(page.width() / image.width, page.height() / image.height)
            val w = page.width() / scale
            val h = page.height() / scale
            val src = android.graphics.Rect(((image.width - w) / 2).toInt(), ((image.height - h) / 2).toInt(),
                ((image.width + w) / 2).toInt(), ((image.height + h) / 2).toInt())
            canvas.drawBitmap(image, src, page, Paint(Paint.FILTER_BITMAP_FLAG))
        }
        val textPaints = listOf(lockDatePaint, lockClockPaint, lockSeparatorPaint, lockAmPmPaint)
        if (lockDefaultColors == null) lockDefaultColors = textPaints.map { it.color }.toIntArray()
        textPaints.forEachIndexed { i, paint -> paint.color = lockTextColor ?: lockDefaultColors!![i] }
        val dateX = LockRcoLayout.screenX(LockRcoLayout.dateX)
        val dateBaseline = LockRcoLayout.screenBaseline(LockRcoLayout.dateY)
        canvas.drawText(dateText, dateX, dateBaseline, lockDatePaint)

        // These are the source widget anchors: hour at 160, minute at 380, with
        // the minute field right-aligned. The nested separator sits 52 units left.
        val clockBaseline = LockRcoLayout.screenBaseline(LockRcoLayout.textY)
        val hourRight = LockRcoLayout.screenX(LockRcoLayout.hourX)
        val minuteRight = LockRcoLayout.screenX(LockRcoLayout.minuteX)
        val minuteLeftInGroup = LockRcoLayout.minuteX - lockClockPaint.measureText(minuteText)
        canvas.drawText(hourText, hourRight - lockClockPaint.measureText(hourText),
            clockBaseline, lockClockPaint)
        canvas.drawText(":", LockRcoLayout.screenX(minuteLeftInGroup + LockRcoLayout.separatorX),
            clockBaseline, lockSeparatorPaint)
        canvas.drawText(minuteText, minuteRight - lockClockPaint.measureText(minuteText),
            clockBaseline, lockClockPaint)
        if (amPmText.isNotEmpty()) {
            canvas.drawText(amPmText, LockRcoLayout.screenX(LockRcoLayout.amPmX),
                clockBaseline, lockAmPmPaint)
        }
        try {
            send(KEYLOCK_IMAGE, composited)
            previousLockText = combinedKey
        } finally {
            composited.recycle()
        }
    }

    fun release() {
        releaseLockWallpaper()
    }

    private fun releaseLockWallpaper() {
        rawKeylock?.let { if (!it.isRecycled) it.recycle() }
        rawKeylock = null
        lockWallpaper?.let { if (!it.isRecycled) it.recycle() }
        lockWallpaper = null
        previousLockText = null
    }

    fun loadBusyImage() {
        val busy = runCatching {
            File(resources, "images/topmenu_plugin/754463d1.png").inputStream().use { BitmapFactory.decodeStream(it) }
        }.getOrNull() ?: placeholderBusyDot()
        try { loadBusyImage(busy) } finally { busy.recycle() }
    }

    /** Publish an early standalone busy image before the full offline pack is extracted. */
    fun loadBusyImage(busy: Bitmap) {
        send(0x754463d1.toInt(), busy)
    }

    fun updateClock(status: DeviceStatusSource.Snapshot) {
        val instant = Instant.ofEpochSecond(status.epochMinute * 60)
        val zone = ZoneId.of(status.timeZoneId)
        val locale = Locale.getDefault()
        val timePattern = if (status.use24HourClock) "HH:mm" else "h:mm"
        val timeText = DateTimeFormatter.ofPattern(timePattern, locale).withZone(zone).format(instant)
        val amPmText = if (status.use24HourClock) "" else {
            DateTimeFormatter.ofPattern("a", locale).withZone(zone).format(instant)
        }
        val combinedKey = "$timeText|$amPmText"
        if (combinedKey == previousClock) return
        val paint = clockPaint
        val amPmPaint = clockAmPmPaint
        val timeWidth = paint.measureText(timeText)
        val gap = if (amPmText.isNotEmpty()) 4f else 0f
        val amPmWidth = if (amPmText.isNotEmpty()) amPmPaint.measureText(amPmText) else 0f
        val width = ceil(timeWidth + gap + amPmWidth).toInt() + 6
        val bitmap = Bitmap.createBitmap(width, 32, Bitmap.Config.ARGB_8888)
        try {
            val baseline = (32f - paint.ascent() - paint.descent()) * .5f
            val canvas = Canvas(bitmap)
            canvas.drawText(timeText, 3f, baseline, paint)
            if (amPmText.isNotEmpty()) {
                canvas.drawText(amPmText, 3f + timeWidth + gap, baseline, amPmPaint)
            }
            send(CLOCK_IMAGE, bitmap)
            previousClock = combinedKey
        } finally { bitmap.recycle() }
    }

    /** Status bar battery level text (PROVISIONAL option): the clock's font, a smaller size. Unknown level draws nothing. */
    fun updateBatteryPercent(percent: Int) {
        if (percent == previousBatteryPercent) return
        if (percent < 0) {
            previousBatteryPercent = percent
            send(BATTERY_PERCENT_IMAGE, Bitmap.createBitmap(1, 1, Bitmap.Config.ARGB_8888))
            return
        }
        val paint = batteryPercentPaint
        // As on a real Vita: the digits, then a smaller percent sign on the same baseline.
        val digits = percent.toString()
        val sign = clockAmPmPaint
        val digitsWidth = paint.measureText(digits)
        val bitmap = Bitmap.createBitmap(ceil(digitsWidth + 1f + sign.measureText("%")).toInt() + 6, 32, Bitmap.Config.ARGB_8888)
        try {
            val baseline = (32f - paint.ascent() - paint.descent()) * .5f
            val canvas = Canvas(bitmap)
            canvas.drawText(digits, 3f, baseline, paint)
            canvas.drawText("%", 3f + digitsWidth + 1f, baseline, sign)
            send(BATTERY_PERCENT_IMAGE, bitmap)
            previousBatteryPercent = percent
        } finally { bitmap.recycle() }
    }

    private fun send(id: Int, bitmap: Bitmap) {
        // Native accepts images up to MAX_NATIVE_IMAGE px per side (shell.cpp nativeImage) and rejects larger ones,
        // which used to drop a whole LiveArea; a larger image is scaled down to fit (it is drawn into its rect anyway).
        if (bitmap.width > MAX_NATIVE_IMAGE || bitmap.height > MAX_NATIVE_IMAGE) {
            val scale = minOf(MAX_NATIVE_IMAGE.toFloat() / bitmap.width, MAX_NATIVE_IMAGE.toFloat() / bitmap.height)
            val scaled = Bitmap.createScaledBitmap(bitmap,
                (bitmap.width * scale).toInt().coerceIn(1, MAX_NATIVE_IMAGE), (bitmap.height * scale).toInt().coerceIn(1, MAX_NATIVE_IMAGE), true)
            try { send(id, scaled) } finally { if (scaled !== bitmap) scaled.recycle() }
            return
        }
        // getPixels returns non-premultiplied ARGB, independent of native bitmap
        // byte order. The GLES renderer consumes explicit straight-alpha RGBA.
        val pixels = IntArray(bitmap.width * bitmap.height)
        bitmap.getPixels(pixels, 0, bitmap.width, 0, 0, bitmap.width, bitmap.height)
        val rgba = ByteArray(pixels.size * 4)
        pixels.forEachIndexed { index, argb ->
            val offset = index * 4
            rgba[offset] = (argb ushr 16).toByte()
            rgba[offset + 1] = (argb ushr 8).toByte()
            rgba[offset + 2] = argb.toByte()
            rgba[offset + 3] = (argb ushr 24).toByte()
        }
        upload(id, bitmap.width, bitmap.height, rgba)
    }

    companion object {
        private const val OPTION_LABEL_MAX = 636f
        private const val FOLDER_NAME_PAD = 5  // shell.cpp kFolderNamePad

        /**
         * Generated stand-in for the shell's busy dot (a 16x16 anti-aliased light disc),
         * used while the firmware pack is not available; the firmware image replaces it.
         */
        fun placeholderBusyDot(): Bitmap {
            val size = 16
            val pixels = IntArray(size * size)
            for (y in 0 until size) for (x in 0 until size) {
                val distance = kotlin.math.hypot(x + 0.5 - size / 2.0, y + 0.5 - size / 2.0)
                val alpha = (((size / 2.0 + 0.5) - distance).coerceIn(0.0, 1.0) * 255.0).toInt()
                pixels[y * size + x] = Color.argb(alpha, 210, 210, 210)
            }
            return Bitmap.createBitmap(pixels, size, size, Bitmap.Config.ARGB_8888)
        }

        const val CLOCK_IMAGE = 1
        const val BATTERY_PERCENT_IMAGE = 2
        const val KEYLOCK_IMAGE = 100
        const val CORNER_IMAGE = 101
        const val EXP_MINUS_IMAGE = 102
        const val RAW_KEYLOCK_IMAGE = 103
        const val HOME_ICON_IMAGE_BASE = 1000
        const val HOME_LABEL_IMAGE_BASE = 2000
        const val HOME_FOCUS_GLOW_IMAGE = 0xa952ef1e.toInt()
        const val HOME_FOCUS_RING_IMAGE = 0xcf115394.toInt()
        const val HOME_PAGE_DOT_ACTIVE = 0x21ad6d05
        const val HOME_PAGE_DOT_INACTIVE = 0x266627f6
        const val LOCK_EMPTY_BG_IMAGE = 0xca707736.toInt()
        const val STATUS_BAR_BG = 0xbef34d7f.toInt()
        const val STATUS_HOME_ICON = 0x56aebd5f
        const val STATUS_NOTIF_ORB_IDLE = 0x6821404a
        const val STATUS_NOTIF_ORB_GLOW = 0x94de0b89.toInt()
        const val STATUS_NOTIF_ORB_ACTIVE = 0xe062c41f.toInt()
        const val STATUS_APP_CHIP_MASK = 0xfbc7297e.toInt()
        const val TOPMENU_ARROW_LEFT = 0x8ca9d181.toInt()
        const val TOPMENU_ARROW_RIGHT = 0x168e9e6b
        const val EDIT_NEW_PAGE_ICON = 0x23ab06c5
        const val EDIT_WALLPAPER_ICON = 0x02024c2c
        const val EDIT_DOTS_BADGE = 0xfede49bf.toInt()
        const val EDIT_CALLOUT_BG = 0xd29cb815.toInt()
        const val EDIT_BACK_ICON = 0x2cac72e8
        const val FOLDER_PANEL_BG = 0xd8cdfae1.toInt()
        const val FOLDER_TITLE_PILL = 0xf1455f7e.toInt()
        const val FOLDER_RING = 0xf9b2f483.toInt()
        const val LIVEAREA_GATE_GLOW_IMAGE = 0xd5dd35e7.toInt()
        const val LIVEAREA_START_CONTROL_IMAGE = 0x1e6a33de
        const val HOME_CHIP_IMAGE_BASE = 40000
        const val FOLDER_LABEL_IMAGE = 45000
        const val FOLDER_PILL_TITLE_IMAGE = 45012
        const val FOLDER_TITLE_IMAGE_BASE = 48000
        /** Index of open pages: icon and title of each title, + 2 * its place among the icons. */
        private const val INDEX_IMAGE_BASE = 50000
        const val INDEX_HOME_TITLE_IMAGE = 45040
        private const val INDEX_TITLE_WIDTH = 452
        private const val INDEX_TITLE_HEIGHT = 168
        /** Largest side native accepts for a host image (shell.cpp nativeImage). */
        const val MAX_NATIVE_IMAGE = 4096
        const val FOLDER_EDIT_TEXT_IMAGE = 45013
        const val EDIT_CREATE_FOLDER_LABEL = 45001
        const val EDIT_DELETE_LABEL = 45004
        const val EDIT_UPDATE_HISTORY_LABEL = 45005
        const val EDIT_INFORMATION_LABEL = 45006
        const val NOTIFICATION_TEXT_IMAGE = 45010
        private const val LIVEAREA_IMAGE_BASE = 3000
        // Name of the application on its LiveArea.
        private const val TITLE_X = 70f
        private const val SETTINGS_ID = "NPXS10015"
        private const val BUTTON_MANUAL = 0x2f88f589
        private const val BUTTON_SEARCH = 0x6df5c7c2
        private const val BUTTON_HELP = 0xe766f27f.toInt()
        /** Targets of the buttons over a LiveArea page; no template can name these. */
        const val TARGET_MANUAL = "shell:manual"
        const val TARGET_SEARCH = "shell:search"
        const val TARGET_HELP = "shell:help"
        private const val LIVEAREA_TEXT_FLAGS = Paint.ANTI_ALIAS_FLAG or Paint.SUBPIXEL_TEXT_FLAG or Paint.LINEAR_TEXT_FLAG
        /** LiveArea texts sit this part of their size lower in their line than Android puts them (real Vita). */
        private const val TEXT_DROP = 0.09f
        private const val TITLE_CENTER_Y = 63f
        private const val LIVEAREA_IMAGE_SLOTS_PER_GAME = 64
        private const val HOME_CATALOG_MAX_GAMES = 512
        private const val MAX_LIVEAREA_TEMPLATE_BYTES = 1024L * 1024L
        private val DOCTYPE_PATTERN = Regex("<!\\s*DOCTYPE\\b", RegexOption.IGNORE_CASE)
        private const val HOME_LABEL_MAX_WIDTH = 152f
        private const val HOME_LABEL_BITMAP_WIDTH = 168
        private const val HOME_LABEL_HEIGHT = 60
        // The native renderer places the label bitmap top 40 px below the
        // bubble centre; the last baseline lands 92 px below it.
        private const val HOME_LABEL_LAST_BASELINE = 52f
        private const val HOME_LABEL_TEXT_SIZE = 19f
        private const val HOME_LABEL_EMBOLDEN = 1.0f
        private const val HOME_LABEL_LINE_PITCH = 23f
        private const val ELLIPSIS = "…"
    }
}
