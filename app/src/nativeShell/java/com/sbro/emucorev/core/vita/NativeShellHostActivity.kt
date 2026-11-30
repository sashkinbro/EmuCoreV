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
import com.sbro.emucorev.nativeui.shell.ShellTransfer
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

    override fun firmwareRoot(): File = EmulatorStorage.vitaRoot(this)

    override fun loadCatalog(): List<BundledImages.HomeCatalogSource> =
        InstalledGameRepository().loadInstalledGames(this).mapNotNull { game ->
            val icon = game.iconPath?.let(::File)?.takeIf(File::isFile) ?: return@mapNotNull null
            BundledImages.HomeCatalogSource(
                id = game.titleId,
                title = game.title,
                contentId = game.contentId.orEmpty(),
                icon = icon,
                liveAreaRoot = File(game.installPath, "sce_sys/livearea/contents").takeIf(File::isDirectory),
            )
        }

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
            launch { VitaLaunchBridge.launchInstalledTitleWithSaveState(this@NativeShellHostActivity, titleId, path) }
        }
    }

    // Package Installer: the application's own installer, files picked through SAF.
    override fun shellApps() = super.shellApps() + ShellInstallerApp(application, object : ShellInstallerActions {
        override fun pick(onPicked: (android.net.Uri?) -> Unit) = pickDocument(arrayOf("*/*"), onPicked)
        override fun askZrif(current: String, onResult: (String?) -> Unit) = runOnUiThread { showZrifDialog(current, onResult) }
        override fun installed() = refreshHomeCatalog()
    })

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
        launch { VitaLaunchBridge.launchInstalledTitle(this@NativeShellHostActivity, titleId) }
    }

    private fun launch(start: suspend () -> VitaLaunchBridge.LaunchResult) {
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
                        toast(R.string.game_launch_requires_firmware)
                    VitaLaunchBridge.LaunchResult.MissingFirmwareUpdate ->
                        toast(R.string.game_launch_requires_firmware_update)
                    VitaLaunchBridge.LaunchResult.StorageUnavailable -> toast(R.string.storage_unavailable_message)
                    VitaLaunchBridge.LaunchResult.Failure -> toast(R.string.game_launch_failed)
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
