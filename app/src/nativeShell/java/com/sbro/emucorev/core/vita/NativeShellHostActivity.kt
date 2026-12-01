package com.sbro.emucorev.core.vita

import android.content.Intent
import android.widget.Toast
import com.sbro.emucorev.MainActivity
import com.sbro.emucorev.R
import com.sbro.emucorev.core.EmulatorStorage
import com.sbro.emucorev.core.SaveStateHeader
import com.sbro.emucorev.core.SaveStateRepository
import com.sbro.emucorev.core.VitaLaunchBridge
import com.sbro.emucorev.core.downloads.GuestDownloads
import com.sbro.emucorev.core.downloads.GuestTransfer
import com.sbro.emucorev.nativeui.shell.ShellSaveGame
import com.sbro.emucorev.nativeui.shell.ShellSaveSlot
import com.sbro.emucorev.nativeui.shell.ShellSaveSource
import com.sbro.emucorev.data.InstalledGameRepository
import com.sbro.emucorev.data.TrophyRepository
import com.sbro.emucorev.data.VitaTrophyGrade
import com.sbro.emucorev.nativeui.shell.ShellTrophy
import com.sbro.emucorev.nativeui.shell.ShellTrophyGame
import com.sbro.emucorev.nativeui.shell.ShellTrophySource
import com.sbro.emucorev.nativeui.BundledImages
import com.sbro.emucorev.nativeui.shell.NativeShellActivity
import com.sbro.emucorev.nativeui.shell.ShellTitleInformation
import com.sbro.emucorev.nativeui.shell.ShellTransfer
import com.sbro.emucorev.nativeui.shell.ShellUpdateHistoryEntry
import com.sbro.emucorev.nativeui.shell.ShellAppHost
import com.sbro.emucorev.nativeui.shell.ShellSystemSettings
import com.sbro.emucorev.core.FirmwareInstallState
import com.sbro.emucorev.core.VitaCoreConfigRepository
import com.sbro.emucorev.nativeui.VitaLanguage
import com.sbro.emucorev.core.VitaSfoParser
import com.sbro.emucorev.data.readInstalledGameMetadata
import java.io.File
import java.util.concurrent.atomic.AtomicBoolean
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/**
 * Native PS Vita shell library mode. It runs in its own process: the game's
 * Emulator process is retired after a session and brings this resident Home
 * back to the front. Browsing never initialises the emulation core.
 */
class NativeShellHostActivity : NativeShellActivity(), NativeLibraryMode.ReturnTarget {
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    private val launching = AtomicBoolean(false)

    // API 29-32: the app language (AppCompatDelegate) reaches only AppCompat activities and this
    // process is the separate :native_shell one, so the shell applies the stored choice itself.
    override fun attachBaseContext(base: android.content.Context) {
        if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.TIRAMISU) {
            super.attachBaseContext(base)
            return
        }
        val language = runCatching { com.sbro.emucorev.data.AppPreferences(base).appLanguage }.getOrNull()
        val tag = language?.takeIf { it != com.sbro.emucorev.data.AppLanguage.SYSTEM }?.languageTag
        if (tag.isNullOrEmpty()) {
            super.attachBaseContext(base)
            return
        }
        val locale = java.util.Locale.forLanguageTag(tag)
        java.util.Locale.setDefault(locale)
        val configuration = android.content.res.Configuration(base.resources.configuration).apply { setLocale(locale) }
        super.attachBaseContext(base.createConfigurationContext(configuration))
    }

    override fun firmwareRoot(): File = EmulatorStorage.vitaRoot(this)

    // Quick menu Disable Microphone = the core's microphone setting (mic-enabled) games read.
    override fun quickMenuMicDisabled(): Boolean = !com.sbro.emucorev.core.VitaCoreConfigRepository(this).load().micEnabled

    override fun setQuickMenuMicDisabled(disabled: Boolean) {
        scope.launch(Dispatchers.IO) {
            val repository = com.sbro.emucorev.core.VitaCoreConfigRepository(this@NativeShellHostActivity)
            repository.save(repository.load().copy(micEnabled = !disabled))
        }
    }

    // Settings > Language / Date & Time: the emulator's sys-lang, sys-date-format, sys-time-format (config.yml),
    // the one value games and the shell use.
    override fun loadSystemSettings(): ShellSystemSettings =
        VitaCoreConfigRepository(this).systemSettings().let { ShellSystemSettings(it.language, it.dateFormat, it.timeFormat) }

    override fun saveSystemSettings(settings: ShellSystemSettings) = VitaCoreConfigRepository(this).saveSystemSettings(
        VitaCoreConfigRepository.SystemSettings(settings.language, settings.dateFormat, settings.timeFormat))

    // Settings > System > System Information: version.txt of the installed system software.
    override val systemSoftwareVersion: String?
        get() = FirmwareInstallState.readMarker(EmulatorStorage.vitaRoot(this))?.version?.takeIf { it.isNotBlank() }

    // Settings > System > Intellectual Property Notices: the licence texts this APK carries.
    override fun notices(): List<Pair<String, String>> = NOTICE_DIRS.flatMap { dir ->
        fun walk(path: String): List<String> {
            val children = runCatching { assets.list(path) }.getOrNull().orEmpty()
            return if (children.isEmpty()) listOf(path) else children.sorted().flatMap { walk("$path/$it") }
        }
        walk(dir).filter { it != dir }
    }.mapNotNull { path ->
        runCatching { assets.open(path).bufferedReader().use { it.readText() } }.getOrNull()
            ?.let { path.substringAfter('/').substringBeforeLast('.') to it }
    }

    // Settings > System Update: the application's firmware installer (Package Installer pages show its progress).
    private var installerApp: ShellInstallerApp? = null
    override val systemUpdateAvailable: Boolean get() = installerApp != null
    override fun systemUpdate(host: ShellAppHost) { installerApp?.installFirmware(host) }

    override fun loadCatalog(): List<BundledImages.HomeCatalogSource> =
        InstalledGameRepository().loadInstalledGames(this).mapNotNull { game ->
            val icon = game.iconPath?.let(::File)?.takeIf(File::isFile) ?: return@mapNotNull null
            BundledImages.HomeCatalogSource(
                id = game.titleId,
                title = localizedTitle(File(game.installPath)) ?: game.title,
                contentId = game.contentId.orEmpty(),
                icon = icon,
                liveAreaRoot = File(game.installPath, "sce_sys/livearea/contents").takeIf(File::isDirectory),
            )
        }

    /** param.sfo TITLE_xx of the system language (as the firmware picks), else null (TITLE). */
    private fun localizedTitle(appDirectory: File): String? =
        VitaSfoParser.fields(File(appDirectory, "sce_sys/param.sfo"))[VitaLanguage.sfoKey("TITLE", VitaLanguage.current())]

    private fun installedDirectory(titleId: String): File? =
        titleId.takeIf { it.isNotBlank() && it.none { c -> c == '/' || c == '\\' || c == '.' } }
            ?.let { File(EmulatorStorage.ux0AppRoot(this), it) }?.takeIf(File::isDirectory)

    private fun changeInfo(titleId: String): File =
        File(EmulatorStorage.vitaRoot(this), "ux0/patch/$titleId/sce_sys/changeinfo/changeinfo.xml")

    // Home options: only titles the user installed (ux0:app) can be deleted, as system applications
    // on the Vita; Update History needs the patch's changeinfo.xml (shell.elf FUN_810d4948).
    override fun titleMenuFlags(titleId: String): Int {
        val app = installedDirectory(titleId) ?: return 0
        var flags = TITLE_DELETABLE
        if (app.isDirectory && changeInfo(titleId).isFile) flags = flags or TITLE_UPDATE_HISTORY
        return flags
    }

    // Rows in the order of the firmware's Information row kinds (shell.elf FUN_810e0406: name, trophy
    // earning, parental controls, updated, size, version). Which rows a title shows and their
    // values here are PROVISIONAL: the firmware reads them from app.db.
    override fun titleInformation(titleId: String): ShellTitleInformation? {
        val app = installedDirectory(titleId) ?: return null
        val sfo = VitaSfoParser.fields(File(app, "sce_sys/param.sfo"))
        val title = localizedTitle(app) ?: sfo["TITLE"] ?: titleId
        val vita = EmulatorStorage.vitaRoot(this)
        val patch = File(vita, "ux0/patch/$titleId")
        val rows = buildList {
            add(getString(R.string.native_ui_info_name) to title)
            if (File(app, "sce_sys/trophy").isDirectory)
                add(getString(R.string.native_ui_info_trophy) to getString(R.string.native_ui_info_eligible))
            val level = sfo["PARENTAL_LEVEL"]?.toIntOrNull() ?: 0
            add(getString(R.string.native_ui_info_parental) to
                if (level > 0) getString(R.string.native_ui_info_level, level.toString()) else "-")
            val patchSfo = File(patch, "sce_sys/param.sfo")
            add(getString(R.string.native_ui_info_updated) to
                if (patchSfo.isFile) android.text.format.DateFormat.getDateFormat(this@NativeShellHostActivity)
                    .format(java.util.Date(patchSfo.lastModified())) else "-")
            val bytes = listOf(app, patch, File(vita, "ux0/addcont/$titleId"))
                .sumOf { dir -> dir.walkTopDown().filter(File::isFile).sumOf(File::length) }
            add(getString(R.string.native_ui_info_size) to
                android.text.format.Formatter.formatShortFileSize(this@NativeShellHostActivity, bytes))
            readInstalledGameMetadata(app).version?.let { add(getString(R.string.native_ui_info_version) to it) }
        }
        return ShellTitleInformation(title, File(app, "sce_sys/icon0.png").takeIf(File::isFile), rows)
    }

    // sce_sys/changeinfo/changeinfo.xml: <changes app_ver="01.01">text (HTML)</changes>, newest first.
    override fun titleUpdateHistory(titleId: String): List<ShellUpdateHistoryEntry> {
        val file = changeInfo(titleId).takeIf(File::isFile) ?: return emptyList()
        val document = runCatching {
            javax.xml.parsers.DocumentBuilderFactory.newInstance().newDocumentBuilder().parse(file)
        }.getOrNull() ?: return emptyList()
        val changes = document.getElementsByTagName("changes")
        return (0 until changes.length).map { changes.item(it) as org.w3c.dom.Element }
            .map { element ->
                val text = android.text.Html.fromHtml(element.textContent.trim(), android.text.Html.FROM_HTML_MODE_LEGACY)
                    .toString().trim()
                ShellUpdateHistoryEntry(element.getAttribute("app_ver").trim(), text)
            }
            .sortedByDescending { it.version }
    }

    // The one deletion path of the app (also the library's), see InstalledGameRepository.deleteByTitleId.
    override fun deleteTitle(titleId: String): Boolean =
        installedDirectory(titleId) != null && InstalledGameRepository().deleteByTitleId(this, titleId)

    // Same data the app's achievements screen shows; the shell only reads it.
    override fun trophySource() = ShellTrophySource {
        TrophyRepository().list(this).map { set ->
            ShellTrophyGame(
                id = set.communicationId,
                title = set.gameTitle.ifBlank { set.setName },
                icon = set.gameIconPath?.let(::File),
                trophies = set.trophies.map { trophy ->
                    ShellTrophy(
                        name = trophy.name,
                        detail = trophy.detail,
                        grade = when (trophy.grade) {
                            VitaTrophyGrade.Platinum -> 0
                            VitaTrophyGrade.Gold -> 1
                            VitaTrophyGrade.Silver -> 2
                            else -> 3
                        },
                        hidden = trophy.hidden,
                        unlocked = trophy.unlocked,
                        unlockedAtEpochSeconds = trophy.unlockedAtEpochSeconds,
                        icon = trophy.iconPath?.let(::File),
                    )
                },
            )
        }
    }

    // Reads save-state files directly: the shell process never loads the core.
    override fun saveSource() = object : ShellSaveSource {
        override fun load(): List<ShellSaveGame> {
            val repository = SaveStateRepository(this@NativeShellHostActivity)
            val games = InstalledGameRepository().loadInstalledGames(this@NativeShellHostActivity)
                .associateBy { it.titleId }
            return repository.gamesWithSlots().mapNotNull { titleId ->
                val game = games[titleId] ?: return@mapNotNull null
                val slots = SaveStateRepository.SLOT_ORDER.mapNotNull { slot ->
                    val state = repository.stateFile(titleId, slot)
                    if (!state.isFile || state.length() == 0L) return@mapNotNull null
                    ShellSaveSlot(slot, repository.thumbnailFile(titleId, slot).takeIf(File::isFile),
                        state.lastModified(), state.length(), SaveStateHeader.isUnsupportedVersion(state))
                }
                ShellSaveGame(titleId, game.title, game.iconPath?.let(::File), slots)
            }
        }

        override fun resume(titleId: String, slot: Int) {
            val path = SaveStateRepository(this@NativeShellHostActivity).stateFile(titleId, slot).absolutePath
            launch(titleId) { VitaLaunchBridge.launchInstalledTitleWithSaveState(this@NativeShellHostActivity, titleId, path) }
        }
    }

    // Package Installer: the application's own installer, files picked through SAF.
    override fun shellApps() = super.shellApps() + ShellInstallerApp(application, object : ShellInstallerActions {
        override fun pick(onPicked: (android.net.Uri?) -> Unit) = pickDocument(arrayOf("*/*"), onPicked)
        override fun askZrif(current: String, onResult: (String?) -> Unit) = runOnUiThread { showZrifDialog(current, onResult) }
        override fun installed() = refreshHomeCatalog()
    }).also { installerApp = it }

    private var zrifDialog: android.app.AlertDialog? = null

    private fun showZrifDialog(current: String, onResult: (String?) -> Unit) {
        if (isFinishing || isDestroyed || zrifDialog?.isShowing == true) return
        val input = android.widget.EditText(this).apply {
            setText(current)
            hint = getString(R.string.setup_pkg_zrif_placeholder)
            isSingleLine = true
        }
        zrifDialog = android.app.AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
            .setTitle(R.string.setup_pkg_zrif_label)
            .setView(input)
            .setPositiveButton(android.R.string.ok) { _, _ -> onResult(input.text.toString()) }
            .setNegativeButton(android.R.string.cancel) { _, _ -> onResult(null) }
            .setOnCancelListener { onResult(null) }
            .show()
    }

    override fun onLiveAreaTarget(titleId: String, target: String) {
        // The gate (Start) target carries the title id; other live items are
        // web/store links the shell does not open.
        if (target != titleId) return
        launch(titleId) { VitaLaunchBridge.launchInstalledTitle(this@NativeShellHostActivity, titleId) }
    }

    private fun launch(titleId: String, start: suspend () -> VitaLaunchBridge.LaunchResult) {
        if (!launching.compareAndSet(false, true)) return
        showLaunchTransition(true)
        scope.launch {
            try {
                val result = start()
                if (result != VitaLaunchBridge.LaunchResult.Success) showLaunchTransition(false)
                when (result) {
                    // Busy: an earlier launch has not reported ready (or timed out) yet; do not start another.
                    VitaLaunchBridge.LaunchResult.Success, VitaLaunchBridge.LaunchResult.Busy -> Unit
                    VitaLaunchBridge.LaunchResult.MissingFirmware ->
                        launchError(titleId, R.string.game_launch_requires_firmware)
                    VitaLaunchBridge.LaunchResult.MissingFirmwareUpdate ->
                        launchError(titleId, R.string.game_launch_requires_firmware_update)
                    VitaLaunchBridge.LaunchResult.StorageUnavailable -> launchError(titleId, R.string.storage_unavailable_message)
                    VitaLaunchBridge.LaunchResult.Failure -> launchError(titleId, R.string.game_launch_failed)
                }
            } catch (error: Throwable) {
                showLaunchTransition(false)
                throw error
            } finally {
                launching.set(false)
            }
        }
    }

    private var exitDialog: NativeLibraryExitDialog? = null

    override fun onExitRequested() {
        // Back pressed again (or Settings > exit) while the confirmation is up must not stack a second dialog.
        if (exitDialog?.isShowing == true || isFinishing || isDestroyed) return
        exitDialog = NativeLibraryExitDialog(this) {
            NativeLibraryMode.setSelected(this, false)
            startActivity(Intent(this, MainActivity::class.java).apply {
                action = Intent.ACTION_MAIN
                addCategory(Intent.CATEGORY_LAUNCHER)
                addFlags(Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_REORDER_TO_FRONT)
                putExtra(NativeLibraryMode.EXIT_NATIVE_LIBRARY, true)
            })
            finish()
        }.also { it.show() }
    }

    private fun toast(message: Int) = Toast.makeText(this, message, Toast.LENGTH_SHORT).show()

    /** A launch failed: shown now and kept in Settings > System > Error History. */
    private fun launchError(titleId: String, message: Int) {
        toast(message)
        val title = installedDirectory(titleId)?.let(::localizedTitle) ?: titleId
        recordError(titleId, title, getString(message))
    }

    // Guest (PKGj) downloads and promoter installs: the registry is shared across processes, so the
    // shell polls it while it is shown (GuestDownloads.snapshot is one file read + one
    // DownloadManager query) and shows the entries in the notification list and on Home.
    private var transferPoll: Job? = null

    override fun onResume() {
        super.onResume()
        transferPoll?.cancel()
        transferPoll = scope.launch {
            while (isActive) {
                val snapshot = withContext(Dispatchers.IO) { GuestDownloads.snapshot(this@NativeShellHostActivity) }
                setTransfers(snapshot.map(::shellTransfer))
                delay(TRANSFER_POLL_MS)
            }
        }
    }

    override fun onPause() {
        transferPoll?.cancel()
        transferPoll = null
        super.onPause()
    }

    override fun onTransferCancel(key: String) {
        scope.launch(Dispatchers.IO) { GuestDownloads.cancel(this@NativeShellHostActivity, key) }
    }

    override fun onTransferDismiss(key: String) {
        scope.launch(Dispatchers.IO) { GuestDownloads.dismiss(this@NativeShellHostActivity, key) }
    }

    override fun onTransferRetry(key: String) {
        scope.launch(Dispatchers.IO) { GuestDownloads.retryInstall(this@NativeShellHostActivity, key) }
    }

    private fun shellTransfer(transfer: GuestTransfer) = ShellTransfer(
        key = transfer.key,
        titleId = transfer.titleId,
        contentId = transfer.contentId,
        title = transfer.title,
        phase = ShellTransfer.Phase.valueOf(transfer.phase.name),
        bytesDone = transfer.bytesDone,
        bytesTotal = transfer.bytesTotal,
        installPercent = transfer.installPercent,
        retryable = transfer.retryable,
        iconPath = transfer.iconPath,
        etaSeconds = transfer.etaSeconds,
        unsupported = transfer.unsupported,
    )

    private companion object {
        const val TRANSFER_POLL_MS = 500L
        /** Asset folders of the licence texts (Intellectual Property Notices). */
        val NOTICE_DIRS = listOf("licenses", "font_licenses", "native_licenses")
    }

    override fun onDestroy() {
        // A dialog that outlives its Activity leaks its window.
        exitDialog?.dismiss()
        exitDialog = null
        zrifDialog?.dismiss()
        zrifDialog = null
        scope.cancel()
        super.onDestroy()
    }
}
