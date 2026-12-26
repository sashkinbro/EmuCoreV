// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import android.content.Context
import android.util.Log
import com.sbro.emucorev.nativeui.FirmwarePack

data class NativeInstallProgress(
    val stage: String,
    val progress: Float,
    val current: Float,
    val total: Float,
    val detail: String?
)

data class VitaPkgInfo(
    val kind: Int,
    val contentId: String
) {
    val isDlc: Boolean get() = kind == KIND_DLC

    /** Title id encoded in the package content id, when it follows the standard layout. */
    val titleId: String?
        get() = contentId.takeIf { it.length >= 16 }?.substring(7, 16)?.takeIf { it.isNotBlank() }

    companion object {
        const val KIND_UNKNOWN = 0
        const val KIND_APP = 1
        const val KIND_DLC = 2
        const val KIND_THEME = 3
    }
}

internal data class VitaEmbeddedInstallResult(
    val kind: InstallerPackageKind,
    val success: Boolean,
    val pkgInfo: VitaPkgInfo? = null,
    val installedContentCount: Int = 0
)

object VitaInstallBridge {
    fun interface Listener {
        fun onProgress(progress: NativeInstallProgress)
    }

    @Volatile
    private var listener: Listener? = null

    fun currentListener(): Listener? = listener

    fun setListener(listener: Listener?) {
        this.listener = listener
    }

    /** Inspects ZIP wrappers using signatures and valid nested Vita SFO metadata. */
    internal fun scanEmbeddedPackages(
        context: Context,
        archivePath: String,
        isCancelled: () -> Boolean = { false }
    ): InstallerPackageSelection = VitaEmbeddedPackageSupport.scanZip(
        archivePath = archivePath,
        stagingRoot = EmulatorStorage.cacheRoot(context),
        isCancelled = isCancelled
    )

    /** Stages only the selected member into a private, atomically promoted cache session. */
    internal fun prepareEmbeddedPackage(
        context: Context,
        archivePath: String,
        candidate: InstallerPackageCandidate,
        isCancelled: () -> Boolean = { false },
        onProgress: (EmbeddedPackageProgress) -> Unit = {}
    ): PreparedEmbeddedPackage = VitaEmbeddedPackageSupport.extractSelected(
        archivePath = archivePath,
        candidate = candidate,
        stagingRoot = EmulatorStorage.cacheRoot(context),
        isCancelled = isCancelled,
        onProgress = onProgress
    )

    /** Opens a signature-identified ZIP/RAR/7z container and recursively finds staged Vita packages. */
    internal fun scanArchivePackages(
        context: Context,
        archivePath: String,
        isCancelled: () -> Boolean = { false },
        onProgress: (EmbeddedPackageProgress) -> Unit = {}
    ): VitaArchivePackagePlan? {
        CoreMaintenanceRepository(context).ensureCoreUpdated()
        NativeLibraryLoader.ensureLoaded(context)
        return VitaArchiveContainerSupport.scan(
            archivePath = archivePath,
            stagingRoot = EmulatorStorage.cacheRoot(context),
            isCancelled = isCancelled,
            onProgress = onProgress
        )
    }

    /** Routes selected content through the existing native VPK or licensed PKG installer. */
    internal fun installPreparedEmbeddedPackage(
        context: Context,
        prepared: PreparedEmbeddedPackage,
        systemLanguage: Int,
        zrif: String = ""
    ): VitaEmbeddedInstallResult = when (prepared.candidate.kind) {
        InstallerPackageKind.VPK, InstallerPackageKind.CONTENT_DIRECTORY -> {
            val count = installContent(context, prepared.file.absolutePath, systemLanguage)
            VitaEmbeddedInstallResult(prepared.candidate.kind, count > 0, installedContentCount = count)
        }
        InstallerPackageKind.PKG -> {
            val pkgInfo = inspectPkg(context, prepared.file.absolutePath)
            if (pkgInfo.kind == VitaPkgInfo.KIND_UNKNOWN || pkgInfo.contentId.isBlank()) {
                VitaEmbeddedInstallResult(InstallerPackageKind.PKG, false, pkgInfo)
            } else {
                VitaEmbeddedInstallResult(
                    InstallerPackageKind.PKG,
                    installPkg(context, prepared.file.absolutePath, zrif, systemLanguage),
                    pkgInfo
                )
            }
        }
    }

    /**
     * Installs a firmware package (PUP). Atomic: on any failure or cancel the previous firmware is left untouched.
     * On success [FirmwareInstallEvents.installed] fires. Blocking; call from a background thread.
     */
    fun installFirmware(
        context: Context,
        firmwarePath: String,
        systemLanguage: Int
    ): FirmwareInstallResult {
        // The firmware does not depend on the core's caches: a reset that did not work out is not its problem.
        runCatching { CoreMaintenanceRepository(context).ensureCoreUpdated() }
            .onFailure { Log.w("VitaInstallBridge", "Core reset before the firmware install failed", it) }
        NativeLibraryLoader.ensureLoaded(context)
        val vitaRoot = EmulatorStorage.vitaRoot(context)
        val result = FirmwareInstallResult.parse(
            nativeInstallFirmware(vitaRoot.absolutePath, firmwarePath, systemLanguage)
        )
        if (result.success) {
            // The shell's resources derive from the installed firmware: drop the old
            // pack and build the new one once both firmware packages are present
            // (otherwise the shell builds it lazily at its first launch).
            FirmwarePack.invalidate(context)
            FirmwarePack.prepareIfPossible(context, vitaRoot)
            FirmwareInstallEvents.notifyInstalled(
                FirmwareInstalledEvent(result.version, result.partitionFiles.keys, vitaRoot)
            )
        }
        return result
    }

    /** Asks a running [installFirmware] to stop; it unwinds, removes its staging data and reports CANCELLED. */
    fun cancelFirmwareInstall() {
        val _ = runCatching { nativeCancelFirmwareInstall() }
    }

    fun installContent(
        context: Context,
        contentPath: String,
        systemLanguage: Int
    ): Int {
        CoreMaintenanceRepository(context).ensureCoreUpdated()
        NativeLibraryLoader.ensureLoaded(context)
        val installedCount = nativeInstallContent(
            EmulatorStorage.vitaRoot(context).absolutePath,
            EmulatorStorage.cacheRoot(context).absolutePath,
            contentPath,
            systemLanguage
        )
        if (installedCount > 0) {
            NativeLib.refreshAppsList()
        }
        return installedCount
    }

    fun installLicense(
        context: Context,
        licensePath: String,
        systemLanguage: Int
    ): Boolean {
        CoreMaintenanceRepository(context).ensureCoreUpdated()
        NativeLibraryLoader.ensureLoaded(context)
        return nativeInstallLicense(
            EmulatorStorage.vitaRoot(context).absolutePath,
            EmulatorStorage.cacheRoot(context).absolutePath,
            licensePath,
            systemLanguage
        )
    }

    fun installPkg(
        context: Context,
        pkgPath: String,
        zrif: String,
        systemLanguage: Int
    ): Boolean {
        CoreMaintenanceRepository(context).ensureCoreUpdated()
        NativeLibraryLoader.ensureLoaded(context)
        val success = nativeInstallPkg(
            EmulatorStorage.vitaRoot(context).absolutePath,
            EmulatorStorage.cacheRoot(context).absolutePath,
            pkgPath,
            zrif,
            systemLanguage
        )
        if (success) {
            NativeLib.refreshAppsList()
        }
        return success
    }

    /**
     * Reads the unencrypted PKG header. Used to keep DLC installs separate from
     * game/update installs so the UI can show a precise result and error.
     */
    fun inspectPkg(context: Context, pkgPath: String): VitaPkgInfo {
        CoreMaintenanceRepository(context).ensureCoreUpdated()
        NativeLibraryLoader.ensureLoaded(context)
        val raw = runCatching { nativeInspectPkg(pkgPath) }.getOrNull().orEmpty()
        val separator = raw.indexOf('|')
        if (separator <= 0) return VitaPkgInfo(VitaPkgInfo.KIND_UNKNOWN, "")
        val kind = raw.substring(0, separator).toIntOrNull() ?: VitaPkgInfo.KIND_UNKNOWN
        return VitaPkgInfo(kind, raw.substring(separator + 1))
    }

    @JvmStatic
    fun onNativeProgress(
        stage: String,
        progress: Float,
        current: Float,
        total: Float,
        detail: String?
    ) {
        listener?.onProgress(
            NativeInstallProgress(
                stage = stage,
                progress = progress,
                current = current,
                total = total,
                detail = detail
            )
        )
    }

    /** `<STATUS>|<payload>`, see [FirmwareInstallResult.parse]. */
    private external fun nativeInstallFirmware(
        vitaRootPath: String,
        firmwarePath: String,
        systemLanguage: Int
    ): String?

    private external fun nativeCancelFirmwareInstall()

    private external fun nativeInstallContent(
        vitaRootPath: String,
        cacheRootPath: String,
        contentPath: String,
        systemLanguage: Int
    ): Int

    private external fun nativeInstallLicense(
        vitaRootPath: String,
        cacheRootPath: String,
        licensePath: String,
        systemLanguage: Int
    ): Boolean

    private external fun nativeInstallPkg(
        vitaRootPath: String,
        cacheRootPath: String,
        pkgPath: String,
        zrif: String,
        systemLanguage: Int
    ): Boolean

    private external fun nativeInspectPkg(pkgPath: String): String
}
