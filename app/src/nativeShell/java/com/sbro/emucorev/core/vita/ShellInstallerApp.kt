package com.sbro.emucorev.core.vita

import android.app.Application
import android.net.Uri
import com.sbro.emucorev.R
import com.sbro.emucorev.core.DocumentPathResolver
import com.sbro.emucorev.nativeui.shell.NativeShellActivity
import com.sbro.emucorev.nativeui.shell.ShellAppHost
import com.sbro.emucorev.nativeui.shell.ShellPage
import com.sbro.emucorev.nativeui.shell.ShellTransition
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
 * Vita system application ([ListShellApp]). Installing runs through the application's own installer
 * ([SetupInstallViewModel], the same code as the regular library). Supports .pkg (+ zRIF or an installed license),
 * work.bin licenses, DLC packages and VPK/ZIP (also 7z/RAR containers) archives.
 */
internal class ShellInstallerApp(
    private val application: Application,
    private val actions: ShellInstallerActions,
) : ListShellApp(NativeShellActivity.INSTALLER_TITLE_ID, BACKGROUND) {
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

    private fun rootPage(host: ShellAppHost): ShellPage {
        val key = zrif.takeIf { it.isNotEmpty() }?.let { if (it.length > 12) it.take(12) + "…" else it }
        return listPage(host, ROOT, host.string(R.string.native_ui_installer), listOf(
            ListItem(host.string(R.string.setup_pkg_license_button)),
            ListItem(host.string(R.string.setup_pkg_zrif_label), value = key, arrow = key == null),
            ListItem(host.string(R.string.setup_pkg_button)),
            ListItem(host.string(R.string.install_choice_dlc_button)),
            ListItem(host.string(R.string.install_choice_archive_title)),
            ListItem(host.string(R.string.install_choice_archive_repair_button)),
        ))
    }

    private fun choicePage(host: ShellAppHost, choice: ArchivePackageSelectionUiState): ShellPage {
        choices = choice.choices.map { it.id }
        return listPage(host, CHOICE, choice.message, choice.choices.map { ListItem(it.label, value = it.type, arrow = false) })
    }

    companion object {
        private const val ROOT = 0
        private const val PROGRESS = 1
        private const val RESULT = 2
        private const val CHOICE = 3
        private const val PROGRESS_INTERVAL_MS = 120L
        const val BACKGROUND = 0x45c50002

        // One installer per process: an install keeps running (and is shown again) when the
        // shell Activity is recreated.
        @Volatile private var shared: SetupInstallViewModel? = null
        @Synchronized private fun engine(application: Application): SetupInstallViewModel =
            shared ?: SetupInstallViewModel(application).also { shared = it }
    }
}
