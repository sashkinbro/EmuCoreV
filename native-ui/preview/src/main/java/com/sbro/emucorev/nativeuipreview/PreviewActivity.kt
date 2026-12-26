// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.nativeuipreview

import android.content.res.AssetManager
import android.os.Handler
import android.os.Looper
import com.sbro.emucorev.nativeui.BundledImages
import com.sbro.emucorev.nativeui.shell.NativeShellActivity
import com.sbro.emucorev.nativeui.shell.ShellTransfer
import com.sbro.emucorev.nativeui.shell.ShellTransfer.Phase
import java.io.File

/** Development host: the native shell over the local fixture catalog. */
class PreviewActivity : NativeShellActivity() {
    /**
     * The preview has no installed emulator: push a firmware tree (vs0, sa0, ...) to
     * Android/data/com.sbro.emucorev.nativeuipreview/files/vita and the pack is built from it.
     */
    override fun firmwareRoot(): File = File(getExternalFilesDir(null), "vita")

    override fun loadCatalog(): List<BundledImages.HomeCatalogSource> {
        val root = File(noBackupFilesDir, "home-fixture")
        if (!File(root, "catalog.json").isFile) {
            root.deleteRecursively()
            copyAssets(assets, "home-fixture", root)
        }
        return BundledImages.Fixture.fixtureCatalog(root)
    }

    // Transfer fixture: every notification-list state without the emulator. One download runs
    // through downloading -> waiting to install -> installing -> installed; the rest stay put.
    // Fixture titles only (this module is a debug-only development surface).
    private val fixtureHandler = Handler(Looper.getMainLooper())
    private var fixtureTransfers = listOf(
        ShellTransfer("fixture-run", "PCSE90001", "", "Fixture Download", Phase.DOWNLOADING, 0L, FIXTURE_SIZE, 0),
        ShellTransfer("fixture-queued", "PCSE90002", "", "Fixture Queued", Phase.QUEUED, 0L, -1L, 0),
        ShellTransfer("fixture-unknown", "", "", "Fixture Unknown Size", Phase.DOWNLOADING, 7_340_032L, -1L, 0),
        ShellTransfer("fixture-paused", "PCSE90003", "", "Fixture Paused", Phase.PAUSED, 400_000_000L, FIXTURE_SIZE, 0),
        ShellTransfer("fixture-installing", "PCSE90004", "", "Fixture Installing", Phase.INSTALLING, FIXTURE_SIZE, FIXTURE_SIZE, 40),
        ShellTransfer("fixture-failed", "PCSE90005", "", "Fixture Failed", Phase.DOWNLOAD_FAILED, 0L, FIXTURE_SIZE, 0),
        ShellTransfer("fixture-install-failed", "PCSE90006", "", "Fixture Install Failed", Phase.INSTALL_FAILED, 0L, 0L, 0),
        ShellTransfer("fixture-retry", "PCSE90007", "", "Fixture Retry Install", Phase.INSTALL_FAILED, 0L, 0L, 0,
            retryable = true),
    )
    private val fixtureTick = object : Runnable {
        override fun run() {
            fixtureTransfers = fixtureTransfers.map { if (it.key == "fixture-run" || it.key == "fixture-retry") advance(it) else it }
            setTransfers(fixtureTransfers)
            fixtureHandler.postDelayed(this, 500L)
        }
    }

    private fun advance(t: ShellTransfer): ShellTransfer = when (t.phase) {
        Phase.DOWNLOADING -> if (t.bytesDone >= FIXTURE_SIZE) t.copy(phase = Phase.DOWNLOADED)
            else t.copy(bytesDone = minOf(FIXTURE_SIZE, t.bytesDone + FIXTURE_SIZE / 40),
                etaSeconds = (FIXTURE_SIZE - t.bytesDone) / (FIXTURE_SIZE / 40) / 2)
        Phase.DOWNLOADED -> t.copy(phase = Phase.INSTALLING, installPercent = 0)
        Phase.INSTALLING -> if (t.installPercent >= 100) t.copy(phase = Phase.INSTALLED) else t.copy(installPercent = t.installPercent + 5)
        else -> t
    }

    override fun onResume() {
        super.onResume()
        fixtureHandler.removeCallbacks(fixtureTick)
        fixtureHandler.post(fixtureTick)
    }

    override fun onPause() {
        fixtureHandler.removeCallbacks(fixtureTick)
        super.onPause()
    }

    override fun onTransferCancel(key: String) {
        fixtureTransfers = fixtureTransfers.filterNot { it.key == key }
        setTransfers(fixtureTransfers)
    }

    override fun onTransferDismiss(key: String) = onTransferCancel(key)

    override fun onTransferRetry(key: String) {
        fixtureTransfers = fixtureTransfers.map {
            if (it.key == key) it.copy(phase = Phase.INSTALLING, installPercent = 0, retryable = false) else it
        }
        setTransfers(fixtureTransfers)
    }

    private fun copyAssets(assets: AssetManager, path: String, target: File) {
        val children = assets.list(path).orEmpty()
        if (children.isEmpty()) {
            target.parentFile?.mkdirs()
            assets.open(path).use { input -> target.outputStream().use { input.copyTo(it) } }
            return
        }
        target.mkdirs()
        children.forEach { copyAssets(assets, "$path/$it", File(target, it)) }
    }

    private companion object {
        const val FIXTURE_SIZE = 1_200_000_000L
    }
}
