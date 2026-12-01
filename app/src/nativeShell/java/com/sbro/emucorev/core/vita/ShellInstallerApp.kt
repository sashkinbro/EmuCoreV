package com.sbro.emucorev.core.vita

import android.app.Application
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.RectF
import android.net.Uri
import com.sbro.emucorev.R
import com.sbro.emucorev.core.DocumentPathResolver
import com.sbro.emucorev.nativeui.shell.NativeShellActivity
import com.sbro.emucorev.nativeui.shell.PafText
import com.sbro.emucorev.nativeui.shell.SettingsApp
import com.sbro.emucorev.nativeui.shell.ShellApp
import com.sbro.emucorev.nativeui.shell.ShellAppHost
import com.sbro.emucorev.nativeui.shell.ShellPage
import com.sbro.emucorev.nativeui.shell.ShellRow
import com.sbro.emucorev.nativeui.shell.ShellTransition
import com.sbro.emucorev.nativeui.shell.drawTexture
import com.sbro.emucorev.ui.emulation.VitaDialogAssets
import com.sbro.emucorev.ui.emulation.VitaLoadingDialogRenderer
import com.sbro.emucorev.ui.setup.ArchivePackageSelectionUiState
import com.sbro.emucorev.ui.setup.InstallOperation
import com.sbro.emucorev.ui.setup.InstallStatus
import com.sbro.emucorev.ui.setup.SetupInstallUiState
import com.sbro.emucorev.ui.setup.SetupInstallViewModel
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.collectLatest
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.launch

/** What the installer needs from the shell host (main thread callbacks). */
internal interface ShellInstallerActions {
    /** SAF document picker; null when dismissed. */
    fun pick(onPicked: (Uri?) -> Unit)
    /** Asks for a zRIF key ([current] prefilled); null when cancelled. */
    fun askZrif(current: String, onResult: (String?) -> Unit)
    /** A title was installed: Home must show its bubble. */
    fun installed()
}

/**
 * Package Installer: an EmuCoreV addition (the Vita installs from its store), laid out as a
 * Vita system application (Settings list: 960x64 header, 840x80 buttons 29b91f26 / d0a272a1,
 * arrow 1845d10d). Installing runs through the application's own installer
 * ([SetupInstallViewModel], the same code as the regular library), its progress and result
 * are the Vita progress dialog drawn from the resource pack ([VitaLoadingDialogRenderer];
 * without the pack images a plain panel). Supports .pkg (+ zRIF or an installed license),
 * work.bin licenses, DLC packages and VPK/ZIP (also 7z/RAR containers) archives.
 */
internal class ShellInstallerApp(
    private val application: Application,
    private val actions: ShellInstallerActions,
) : ShellApp(NativeShellActivity.INSTALLER_TITLE_ID) {
    private val engine get() = engine(application)
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Default)
    @Volatile private var host: ShellAppHost? = null
    @Volatile private var visible = false
    @Volatile private var zrif = ""
    /** A local refusal shown as the result dialog (file of the wrong type). */
    @Volatile private var refusal: String? = null
    @Volatile private var screen = ROOT
    private var watching = false
    private var lastStatus = InstallStatus.Idle
    private var choices: List<Int> = emptyList()
    private var dialogAssets: VitaDialogAssets? = null
    private var dialogAssetsLoaded = false

    override val textures: Map<Int, String> = mapOf(BACKGROUND to "system-apps/$TITLE_ID/app-bg.png")

    override fun open(host: ShellAppHost) {
        this.host = host
        visible = true
        refusal = null
        screen = -1
        watch()
        render(host, engine.uiState.value, engine.archivePackageSelection.value, ShellTransition.OPEN)
    }

    override fun onRow(host: ShellAppHost, key: Int, row: Int) {
        when (key) {
            ROOT -> when (row) {
                0 -> pick { engine.installLicense(it.toString()) }
                1 -> actions.askZrif(zrif) { value ->
                    if (value != null) {
                        zrif = value.trim()
                        if (screen == ROOT) show(host, rootPage(host), ShellTransition.REPLACE)
                    }
                }
                2 -> pick { uri -> requirePkg(host, uri) { engine.installPkg(uri.toString(), zrif.also { zrif = "" }) } }
                3 -> pick { uri -> requirePkg(host, uri) { engine.installDlc(uri.toString(), zrif.also { zrif = "" }) } }
                4 -> pick { engine.installContent(it.toString()) }
                5 -> pick { engine.installContent(it.toString(), repairArchive = true) }
            }
            RESULT -> if (row == 0) dismiss(host)
            CHOICE -> choices.getOrNull(row)?.let(engine::chooseArchivePackage)
        }
    }

    override fun onBack(host: ShellAppHost, key: Int) {
        when (key) {
            ROOT -> { visible = false; host.close() }
            PROGRESS -> engine.cancelArchivePreparation()
            RESULT -> dismiss(host)
            CHOICE -> engine.cancelArchivePackageChoice()
        }
    }

    private fun dismiss(host: ShellAppHost) {
        if (refusal != null) {
            refusal = null
            render(host, engine.uiState.value, engine.archivePackageSelection.value, ShellTransition.REPLACE)
        } else engine.dismissDialog()
    }

    private fun pick(start: (Uri) -> Unit) = actions.pick { uri -> if (uri != null) start(uri) }

    /**
     * Settings > System Update: the picked system software update file (PSP2UPDAT.PUP) is installed by the
     * application's firmware installer, its progress and result shown here.
     */
    fun installFirmware(host: ShellAppHost) = pick { uri ->
        this.host = host
        visible = true
        refusal = null
        watch()
        engine.installFirmware(uri.toString())
        render(host, engine.uiState.value, engine.archivePackageSelection.value, ShellTransition.OPEN)
    }

    private fun requirePkg(host: ShellAppHost, uri: Uri, start: () -> Unit) {
        val name = runCatching { DocumentPathResolver.getDisplayName(application, uri.toString()) }.getOrDefault("")
        if (name.substringAfterLast('.', "").equals("pkg", ignoreCase = true)) start()
        else {
            refusal = host.string(R.string.core_install_pkg_unsupported)
            render(host, engine.uiState.value, engine.archivePackageSelection.value, ShellTransition.REPLACE)
        }
    }

    /** Follows the installer state; progress pages are published at most every [PROGRESS_INTERVAL_MS]. */
    @Synchronized
    private fun watch() {
        if (watching) return
        watching = true
        scope.launch {
            combine(engine.uiState, engine.archivePackageSelection) { state, choice -> state to choice }
                .collectLatest { (state, choice) ->
                    val host = host ?: return@collectLatest
                    if (state.status == InstallStatus.Success && lastStatus != InstallStatus.Success) actions.installed()
                    lastStatus = state.status
                    if (!visible) return@collectLatest
                    render(host, state, choice, ShellTransition.REPLACE)
                    if (state.status == InstallStatus.Running) delay(PROGRESS_INTERVAL_MS)
                }
        }
    }

    @Synchronized
    private fun render(host: ShellAppHost, state: SetupInstallUiState, choice: ArchivePackageSelectionUiState?,
        transition: ShellTransition) {
        if (!visible) return
        val page = when {
            refusal != null -> dialogPage(host, RESULT, refusal.orEmpty(), null, button = true)
            choice != null -> choicePage(host, choice)
            state.status == InstallStatus.Running -> dialogPage(host, PROGRESS,
                listOfNotNull(host.string(operationTitle(state.operation)), state.detail).joinToString("\n"),
                (state.progress / 100f).coerceIn(0f, 1f), button = false)
            state.status == InstallStatus.Success || state.status == InstallStatus.Error -> dialogPage(host, RESULT,
                listOfNotNull(state.message ?: host.string(
                    if (state.status == InstallStatus.Success) R.string.install_dialog_success else R.string.install_dialog_error),
                    state.detail).joinToString("\n"), null, button = true)
            else -> rootPage(host)
        }
        show(host, page, transition)
    }

    private fun show(host: ShellAppHost, page: ShellPage, transition: ShellTransition) {
        screen = page.key
        host.show(page, transition)
    }

    private fun operationTitle(operation: InstallOperation?) = when (operation) {
        InstallOperation.License -> R.string.install_dialog_title_license
        InstallOperation.Pkg -> R.string.install_dialog_title_pkg
        InstallOperation.Dlc -> R.string.install_dialog_title_dlc
        InstallOperation.Content -> R.string.install_dialog_title_content
        InstallOperation.Firmware -> R.string.install_dialog_title_firmware
        null -> R.string.install_dialog_title_generic
    }

    // ---- list pages (Settings layout) -------------------------------------------------------

    private class Item(val label: String, val value: String? = null, val arrow: Boolean = true)

    private fun rootPage(host: ShellAppHost): ShellPage {
        val key = zrif.takeIf { it.isNotEmpty() }?.let { if (it.length > 12) it.take(12) + "…" else it }
        return listPage(host, ROOT, host.string(R.string.native_ui_installer), listOf(
            Item(host.string(R.string.setup_pkg_license_button)),
            Item(host.string(R.string.setup_pkg_zrif_label), value = key, arrow = key == null),
            Item(host.string(R.string.setup_pkg_button)),
            Item(host.string(R.string.install_choice_dlc_button)),
            Item(host.string(R.string.install_choice_archive_title)),
            Item(host.string(R.string.install_choice_archive_repair_button)),
        ))
    }

    private fun choicePage(host: ShellAppHost, choice: ArchivePackageSelectionUiState): ShellPage {
        choices = choice.choices.map { it.id }
        val text = PafText(host.resources)
        val rows = choice.choices.map { row(host, text, Item(it.label, value = it.type, arrow = false)) }
        return ShellPage(TITLE_ID, CHOICE, BACKGROUND, header(host, text, choice.message),
            floatArrayOf(0f, 32f, 960f, 64f), floatArrayOf(0f, 96f, 960f, 448f), rows)
    }

    private fun listPage(host: ShellAppHost, key: Int, title: String, items: List<Item>): ShellPage {
        val text = PafText(host.resources)
        return ShellPage(TITLE_ID, key, BACKGROUND, header(host, text, title),
            floatArrayOf(0f, 32f, 960f, 64f), floatArrayOf(0f, 96f, 960f, 448f), items.map { row(host, text, it) })
    }

    private fun header(host: ShellAppHost, text: PafText, title: String): Bitmap {
        val bitmap = Bitmap.createBitmap(960, 64, Bitmap.Config.ARGB_8888)
        val c = Canvas(bitmap)
        text.line(c, title, 480f, 32f, 760f, text.paint(32f, bold = true), Paint.Align.CENTER)
        c.drawTexture(host.texture(SettingsApp.SEPARATOR), RectF(0f, 62f, 960f, 64f))
        return bitmap
    }

    private fun row(host: ShellAppHost, text: PafText, item: Item): ShellRow {
        val bitmap = Bitmap.createBitmap(840, 80, Bitmap.Config.ARGB_8888)
        val c = Canvas(bitmap)
        val trailing = if (item.arrow) 70f else 24f
        val valuePaint = text.paint(20f, bold = true)
        val valueWidth = item.value?.let { minOf(300f, valuePaint.measureText(it) + 8f) } ?: 0f
        text.line(c, item.label, 24f, 40f, 840f - 24f - trailing - valueWidth - 16f, text.paint(28f, bold = true))
        item.value?.let { text.line(c, it, 840f - trailing, 40f, valueWidth, valuePaint, Paint.Align.RIGHT) }
        if (item.arrow) c.drawTexture(host.texture(SettingsApp.ARROW), RectF(774f, 17f, 820f, 63f))
        return ShellRow(bitmap, SettingsApp.ROW_PLATE, SettingsApp.ROW_GLOW, 60f, 840f, 80f)
    }

    // ---- Vita progress / message dialog ------------------------------------------------------

    /**
     * The dialog is a full-canvas raster (page header at 0,0); [button] adds the Close button
     * as the page's only row, placed where the dialog keeps its control block.
     */
    private fun dialogPage(host: ShellAppHost, key: Int, message: String, progress: Float?, button: Boolean): ShellPage {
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
        return ShellPage(TITLE_ID, key, BACKGROUND, bitmap, floatArrayOf(0f, 0f, 960f, 544f),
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

    companion object {
        const val TITLE_ID = NativeShellActivity.INSTALLER_TITLE_ID
        private const val ROOT = 0
        private const val PROGRESS = 1
        private const val RESULT = 2
        private const val CHOICE = 3
        private const val BUTTON_W = 300f
        private const val BUTTON_H = 64f
        private const val PROGRESS_INTERVAL_MS = 120L
        const val BACKGROUND = 0x45c50002

        // One installer per process: an install keeps running (and is shown again) when the
        // shell Activity is recreated.
        @Volatile private var shared: SetupInstallViewModel? = null
        @Synchronized private fun engine(application: Application): SetupInstallViewModel =
            shared ?: SetupInstallViewModel(application).also { shared = it }
    }
}
