// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core.vita

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Rect
import android.graphics.RectF
import android.text.Layout
import android.text.StaticLayout
import com.sbro.emucorev.R
import com.sbro.emucorev.nativeui.shell.PafText
import com.sbro.emucorev.nativeui.shell.SettingsApp
import com.sbro.emucorev.nativeui.shell.ShellApp
import com.sbro.emucorev.nativeui.shell.ShellAppHost
import com.sbro.emucorev.nativeui.shell.ShellPage
import com.sbro.emucorev.nativeui.shell.ShellRow
import com.sbro.emucorev.nativeui.shell.decodeFile
import com.sbro.emucorev.nativeui.shell.drawTexture
import com.sbro.emucorev.ui.emulation.VitaDialogAssets
import com.sbro.emucorev.ui.emulation.VitaLoadingDialogRenderer
import java.io.File

/** One row of a list of [ListShellApp]. */
internal class ListItem(
    val label: String,
    val value: String? = null,
    val arrow: Boolean = true,
    /** A second, smaller line. */
    val detail: String? = null,
    val icon: File? = null,
    /** A check box instead of the arrow. */
    val check: Boolean? = null,
    /** Free text over the full width, not a button. */
    val text: Boolean = false,
    /** What the "?" of the row says. */
    val help: String? = null,
    val action: (() -> Unit)? = null,
)

/**
 * EmuCoreV's own applications of the PS Vita mode (Package Installer, Translations), laid out as a Vita system
 * application: the Settings list (960x64 header, 840x80 buttons 29b91f26 / d0a272a1, arrow 1845d10d) and the Vita
 * progress dialog drawn from the resource pack ([VitaLoadingDialogRenderer]; without the pack images a plain panel).
 */
internal abstract class ListShellApp(titleId: String, private val background: Int) : ShellApp(titleId) {
    private var dialogAssets: VitaDialogAssets? = null
    private var dialogAssetsLoaded = false

    override val textures: Map<Int, String> = mapOf(background to "system-apps/$titleId/app-bg.png")

    protected fun listPage(host: ShellAppHost, key: Int, title: String, items: List<ListItem>, focus: Int = -1): ShellPage {
        val text = PafText(host.resources)
        return ShellPage(titleId, key, background, header(host, text, title),
            floatArrayOf(0f, 32f, 960f, 64f), floatArrayOf(0f, 96f, 960f, 448f),
            items.map { if (it.text) textRow(text, it.label) else row(host, text, it) }, focus)
    }

    private fun header(host: ShellAppHost, text: PafText, title: String): Bitmap {
        val bitmap = Bitmap.createBitmap(960, 64, Bitmap.Config.ARGB_8888)
        val c = Canvas(bitmap)
        text.line(c, title, 480f, 32f, 760f, text.paint(32f, bold = true), Paint.Align.CENTER)
        c.drawTexture(host.texture(SettingsApp.SEPARATOR), RectF(0f, 62f, 960f, 64f))
        return bitmap
    }

    private fun row(host: ShellAppHost, text: PafText, item: ListItem): ShellRow {
        val bitmap = Bitmap.createBitmap(840, 80, Bitmap.Config.ARGB_8888)
        val c = Canvas(bitmap)
        var left = 24f
        decodeFile(item.icon)?.let { icon ->
            val s = minOf(100f / icon.width, 68f / icon.height)
            val w = icon.width * s
            val h = icon.height * s
            c.drawTexture(icon, RectF(70f - w / 2, 40f - h / 2, 70f + w / 2, 40f + h / 2))
            icon.recycle()
            left = 136f
        }
        val trailing = if (item.arrow || item.check != null) 70f else 24f
        val valuePaint = text.paint(20f, bold = true)
        val valueWidth = item.value?.let { minOf(300f, valuePaint.measureText(it) + 8f) } ?: 0f
        val helpWidth = if (item.help != null) 72f else 0f
        val width = 840f - left - trailing - valueWidth - helpWidth - 16f
        val label = text.paint(if (item.detail == null) 28f else 24f, bold = true)
        text.line(c, item.label, left, if (item.detail == null) 40f else 28f, width, label)
        item.detail?.let { text.line(c, it, left, 57f, width, text.paint(20f)) }
        item.value?.let { text.line(c, it, 840f - trailing, 40f, valueWidth, valuePaint, Paint.Align.RIGHT) }
        val help = if (item.help != null) 840f - trailing - valueWidth - 40f else 0f
        if (help > 0f) c.drawTexture(host.texture(SettingsApp.HELP_BUTTON), RectF(help - 32f, 8f, help + 32f, 72f))
        if (item.check != null) host.texture(SettingsApp.CHECK_BOX)?.let { box ->
            // two 64x64 frames: empty, ticked
            val frame = if (item.check) 64 else 0
            c.drawBitmap(box, Rect(0, frame, 64, frame + 64), RectF(766f, 8f, 830f, 72f), Paint(Paint.FILTER_BITMAP_FLAG))
        } else if (item.arrow) c.drawTexture(host.texture(SettingsApp.ARROW), RectF(774f, 17f, 820f, 63f))
        return ShellRow(bitmap, SettingsApp.ROW_PLATE, SettingsApp.ROW_GLOW, 60f, 840f, 80f, help = help, checked = item.check == true)
    }

    private fun textRow(text: PafText, value: String): ShellRow {
        val layout = StaticLayout.Builder.obtain(value, 0, value.length, text.paint(22f), 792)
            .setAlignment(Layout.Alignment.ALIGN_NORMAL).setLineSpacing(4f, 1f).build()
        val height = layout.height + 28
        val bitmap = Bitmap.createBitmap(840, height, Bitmap.Config.ARGB_8888)
        Canvas(bitmap).apply { translate(24f, 14f) }.let(layout::draw)
        return ShellRow(bitmap, 0, 0, 60f, 840f, height.toFloat(), selectable = false)
    }

    /**
     * The dialog is a full-canvas raster (page header at 0,0); [button] adds the Close button
     * as the page's only row, placed where the dialog keeps its control block.
     */
    protected fun dialogPage(host: ShellAppHost, key: Int, message: String, progress: Float?, button: Boolean): ShellPage {
        val bitmap = Bitmap.createBitmap(960, 544, Bitmap.Config.ARGB_8888)
        val canvas = Canvas(bitmap)
        val text = PafText(host.resources)
        val assets = assets(host)
        val block = if (assets != null) {
            VitaLoadingDialogRenderer.draw(canvas, 960f, 544f, assets, message, progress, null)
        } else plainDialog(canvas, text, message, progress)
        val rows = if (!button) emptyList() else {
            val label = Bitmap.createBitmap(BUTTON_W.toInt(), BUTTON_H.toInt(), Bitmap.Config.ARGB_8888)
            text.line(Canvas(label), host.string(R.string.install_dialog_close), BUTTON_W / 2f, BUTTON_H / 2f,
                BUTTON_W - 24f, text.paint(24f, bold = true), Paint.Align.CENTER)
            listOf(ShellRow(label, SettingsApp.ROW_PLATE, SettingsApp.ROW_GLOW, 0f, BUTTON_W, BUTTON_H))
        }
        val listTop = block.centerY() - BUTTON_H / 2f
        return ShellPage(titleId, key, background, bitmap, floatArrayOf(0f, 0f, 960f, 544f),
            floatArrayOf(480f - BUTTON_W / 2f, listTop, BUTTON_W, BUTTON_H), rows, focus = if (button) 0 else -1)
    }

    private fun assets(host: ShellAppHost): VitaDialogAssets? {
        if (!dialogAssetsLoaded) {
            dialogAssets = runCatching { VitaDialogAssets.load(host.resources) }.getOrNull()
            dialogAssetsLoaded = true
        }
        return dialogAssets
    }

    /** No pack images: a plain dark panel with the same layout (PROVISIONAL colours). */
    private fun plainDialog(canvas: Canvas, text: PafText, message: String, progress: Float?): RectF {
        val lines = message.split('\n')
        val panelH = 40f + lines.size * 40f + 20f + (if (progress != null) 60f else 72f)
        val top = (544f - panelH) / 2f
        val panel = RectF(210f, top, 750f, top + panelH)
        canvas.drawRoundRect(panel, 12f, 12f, Paint(Paint.ANTI_ALIAS_FLAG).apply { color = 0xF0262830.toInt() })
        lines.forEachIndexed { i, line ->
            text.line(canvas, line, 480f, top + 40f + i * 40f, 500f, text.paint(26f), Paint.Align.CENTER)
        }
        val blockTop = top + 40f + lines.size * 40f
        if (progress != null) {
            val bar = RectF(230f, blockTop + 20f, 730f, blockTop + 40f)
            canvas.drawRoundRect(bar, 10f, 10f, Paint(Paint.ANTI_ALIAS_FLAG).apply { color = 0xFF3A3C44.toInt() })
            canvas.drawRoundRect(RectF(bar.left, bar.top, bar.left + bar.width() * progress, bar.bottom), 10f, 10f,
                Paint(Paint.ANTI_ALIAS_FLAG).apply { color = 0xFFA8FF00.toInt() })
        }
        return RectF(230f, blockTop, 730f, blockTop + 72f)
    }

    private companion object {
        const val BUTTON_W = 300f
        const val BUTTON_H = 64f
    }
}
