// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.setup

import android.app.Application
import android.os.StatFs
import android.util.Log
import androidx.annotation.StringRes
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.sbro.emucorev.R
import com.sbro.emucorev.core.DocumentPathResolver
import com.sbro.emucorev.core.EmulatorStorage
import com.sbro.emucorev.core.FirmwareInstallPreflight
import com.sbro.emucorev.core.FirmwareInstallResult
import com.sbro.emucorev.core.FirmwareInstallStatus
import com.sbro.emucorev.core.FirmwareProgressDetail
import com.sbro.emucorev.core.InstallStateBus
import com.sbro.emucorev.core.NativeInstallProgress
import com.sbro.emucorev.core.VitaArchiveInspection
import com.sbro.emucorev.core.VitaArchiveInspector
import com.sbro.emucorev.core.VitaArchiveRepacker
import com.sbro.emucorev.core.VitaCoreConfigRepository
import com.sbro.emucorev.core.VitaInstallBridge
import com.sbro.emucorev.core.InstallerArchiveSafety
import com.sbro.emucorev.core.InstallerArchiveFormat
import com.sbro.emucorev.core.InstallerExpansionException
import com.sbro.emucorev.core.InstallerExpansionFailure
import com.sbro.emucorev.core.InstallerPackageCandidate
import com.sbro.emucorev.core.InstallerPackageKind
import com.sbro.emucorev.core.NativeArchiveExpander
import com.sbro.emucorev.core.InstallerArchiveNativeFailure
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.Job
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch
import kotlin.math.roundToInt
import java.io.File

enum class InstallOperation {
    Firmware,
    License,
    Content,
    Pkg,
    Dlc
}

enum class InstallStatus {
    Idle,
    Running,
    Success,
    Error
}

data class SetupInstallUiState(
    val status: InstallStatus = InstallStatus.Idle,
    val operation: InstallOperation? = null,
    val progress: Float = 0f,
    val current: Int? = null,
    val total: Int? = null,
    val detail: String? = null,
    val message: String? = null,
    val cancellable: Boolean = false
) {
    val visible: Boolean
        get() = status != InstallStatus.Idle
}

data class InstallPackageChoice(val id: Int, val label: String, val type: String)

data class ArchivePackageSelectionUiState(
    val message: String,
    val choices: List<InstallPackageChoice>
)

class SetupInstallViewModel(application: Application) : AndroidViewModel(application) {
    private val appContext = getApplication<Application>()
    private val configRepository = VitaCoreConfigRepository(appContext)
    private val _uiState = MutableStateFlow(SetupInstallUiState())
    val uiState: StateFlow<SetupInstallUiState> = _uiState.asStateFlow()
    private var nativeProgressOffset = 0f
    private var nativeProgressScale = 1f
    private val stagedFilesToCleanup = mutableListOf<String>()
    private val _archivePackageSelection = MutableStateFlow<ArchivePackageSelectionUiState?>(null)
    val archivePackageSelection: StateFlow<ArchivePackageSelectionUiState?> = _archivePackageSelection.asStateFlow()
    private var pendingPackageChoice: CompletableDeferred<InstallerPackageCandidate?>? = null
    private var pendingPackageChoices: Map<Int, InstallerPackageCandidate> = emptyMap()
    private var runningInstallJob: Job? = null
    @Volatile
    private var firmwareCancelRequested = false

    init {
        viewModelScope.launch(Dispatchers.IO) {
            val config = configRepository.ensureDefaultsPersisted()
            if (config.showLiveAreaScreen) {
                configRepository.save(config.copy(showLiveAreaScreen = false))
            }
        }
    }

    fun dismissDialog() {
        if (_uiState.value.status == InstallStatus.Running) return
        _uiState.value = SetupInstallUiState()
    }

    fun chooseArchivePackage(id: Int) {
        pendingPackageChoices[id]?.let { pendingPackageChoice?.complete(it) }
    }

    fun cancelArchivePackageChoice() {
        pendingPackageChoice?.complete(null)
    }

    fun cancelArchivePreparation() {
        if (!_uiState.value.cancellable) return
        if (_uiState.value.operation == InstallOperation.Firmware) {
            // The native installer polls this between I/O chunks and unwinds (staging removed, old firmware kept).
            firmwareCancelRequested = true
            VitaInstallBridge.cancelFirmwareInstall()
        } else {
            runningInstallJob?.cancel()
        }
    }

    fun installFirmware(uriString: String) {
        firmwareCancelRequested = false
        runInstall(InstallOperation.Firmware) {
            _uiState.value = _uiState.value.copy(cancellable = true)
            val path = resolveInstallSource(uriString)
            if (path == null) {
                finishError(appContext.getString(R.string.install_dialog_firmware_failed))
                return@runInstall
            }
            if (firmwareCancelRequested) {
                finishCancelled()
                return@runInstall
            }
            val packageBytes = File(path).length()
            val vitaRoot = EmulatorStorage.vitaRoot(appContext)
            val available = runCatching { StatFs(vitaRoot.absolutePath).availableBytes }.getOrDefault(Long.MAX_VALUE)
            if (!FirmwareInstallPreflight.hasEnoughSpace(available, packageBytes)) {
                finishNoSpace(FirmwareInstallPreflight.requiredBytes(packageBytes))
                return@runInstall
            }
            val result = installFirmwarePackage(path)
            Log.i(TAG, "Firmware install finished: ${result.status} version='${result.version}' ${result.detail.orEmpty()}")
            when (result.status) {
                FirmwareInstallStatus.OK -> {
                    EmulatorStorage.deleteDownloadedFirmware(appContext, path)
                    finishSuccess(appContext.getString(R.string.install_dialog_firmware_done))
                }
                FirmwareInstallStatus.CANCELLED -> finishCancelled()
                FirmwareInstallStatus.NO_SPACE -> finishNoSpace(result.requiredBytes)
                else -> {
                    _uiState.value = _uiState.value.copy(detail = null) // drop the last progress line, show the reason
                    finishError(
                        appContext.getString(R.string.install_dialog_firmware_failed),
                        appContext.getString(firmwareFailureDetail(result.status))
                    )
                }
            }
        }
    }

    /**
     * The package itself is checked before anything is replaced, so a failure to write or to start the core says nothing
     * about it: it is installed once more before the user hears of an error.
     */
    private fun installFirmwarePackage(path: String): FirmwareInstallResult {
        fun attempt() = try {
            VitaInstallBridge.installFirmware(appContext, path, systemLanguage())
        } catch (error: Exception) {
            FirmwareInstallResult(FirmwareInstallStatus.INTERNAL, detail = error.toString())
        } catch (error: LinkageError) {
            FirmwareInstallResult(FirmwareInstallStatus.INTERNAL, detail = error.toString())
        }

        val first = attempt()
        val temporary = first.status == FirmwareInstallStatus.IO_ERROR || first.status == FirmwareInstallStatus.INTERNAL
        if (!temporary || firmwareCancelRequested) return first
        Log.w(TAG, "Firmware install failed (${first.status} ${first.detail.orEmpty()}); trying once more")
        return attempt()
    }

    fun installContent(uriString: String, repairArchive: Boolean = false) {
        runInstall(InstallOperation.Content) {
            val path = resolveInstallSource(uriString)
            if (path == null) {
                finishError(appContext.getString(R.string.install_dialog_content_failed))
                return@runInstall
            }
            val detectedFormat = InstallerArchiveSafety.detectContainerFormat(File(path))
            val directInstallableZip = detectedFormat == InstallerArchiveFormat.ZIP && VitaArchiveInspector.isInstallableVpk(path)
            // A ZIP that already carries Vita install metadata (VPK or app/patch/addcont dump)
            // goes straight to the native installer; only other containers and ZIPs without
            // metadata (nested VPK/PKG/7z/RAR) are expanded and scanned first.
            if (shouldExpandBeforeInstall(detectedFormat, directInstallableZip)) {
                val installJob = currentCoroutineContext()[Job]
                _uiState.value = _uiState.value.copy(
                    cancellable = true,
                    detail = appContext.getString(R.string.install_dialog_repack_preparing)
                )
                try {
                    val plan = VitaInstallBridge.scanArchivePackages(
                        appContext,
                        path,
                        isCancelled = { installJob?.isActive != true }
                    ) { progress ->
                        // Expansion reports bytes, not items: drive the percentage from them.
                        _uiState.value = _uiState.value.copy(
                            progress = if (progress.totalBytes > 0)
                                (progress.copiedBytes * 10f / progress.totalBytes).coerceIn(0f, 10f) else 0f,
                            current = null,
                            total = null,
                            detail = appContext.getString(
                                R.string.install_dialog_repack_entry,
                                progress.archiveEntryPath
                            )
                        )
                    }
                    if (plan != null) {
                        plan.use { preparedPlan ->
                            val selected = if (preparedPlan.candidates.size == 1) {
                                preparedPlan.candidates.single()
                            } else {
                                awaitArchivePackageChoice(preparedPlan.candidates)
                            }
                            if (selected == null) {
                                finishCancelled()
                                return@runInstall
                            }
                            preparedPlan.prepare(selected).use { prepared ->
                                _uiState.value = _uiState.value.copy(
                                    progress = 10f,
                                    current = null,
                                    total = null,
                                    detail = appContext.getString(R.string.install_dialog_repack_installing),
                                    cancellable = false
                                )
                                val result = VitaInstallBridge.installPreparedEmbeddedPackage(
                                    appContext,
                                    prepared,
                                    systemLanguage()
                                )
                                if (result.success) {
                                    if (result.kind == InstallerPackageKind.PKG) {
                                        finishSuccess(
                                            appContext.getString(
                                                if (result.pkgInfo?.isDlc == true) {
                                                    R.string.install_dialog_dlc_done
                                                } else {
                                                    R.string.install_dialog_pkg_done
                                                }
                                            )
                                        )
                                    } else {
                                        finishSuccess(
                                            appContext.resources.getQuantityString(
                                                R.plurals.install_dialog_content_done,
                                                result.installedContentCount,
                                                result.installedContentCount
                                            )
                                        )
                                    }
                                } else {
                                    finishError(
                                        if (result.kind == InstallerPackageKind.PKG) {
                                            appContext.getString(R.string.install_dialog_pkg_failed)
                                        } else {
                                            appContext.getString(R.string.install_dialog_content_failed)
                                        },
                                        result.pkgInfo?.contentId?.takeIf(String::isNotBlank)
                                    )
                                }
                            }
                        }
                        return@runInstall
                    }
                    if (detectedFormat != InstallerArchiveFormat.ZIP) {
                        finishError(
                            appContext.getString(R.string.install_dialog_content_failed),
                            appContext.getString(R.string.installer_archive_unsupported)
                        )
                        return@runInstall
                    }
                } catch (error: Throwable) {
                    if (error is InstallerExpansionException && error.failure == InstallerExpansionFailure.CANCELLED ||
                        error is InstallerArchiveNativeFailure && error.status == NativeArchiveExpander.CANCELLED ||
                        error is kotlinx.coroutines.CancellationException) {
                        finishCancelled()
                    } else {
                        finishError(
                            appContext.getString(R.string.install_dialog_content_failed),
                            archiveExpansionFailureDetail(error)
                        )
                    }
                    return@runInstall
                }
            }
            val inspection = VitaArchiveInspector.inspect(path)
            Log.i(
                TAG,
                "Content install selected repair=$repairArchive path=$path readable=${inspection.readable} " +
                    "metadata=${inspection.hasInstallMetadata} vitamin=${inspection.vitaminDump} " +
                    "unsupported=${inspection.unsupportedCompressionEntries}"
            )
            val installPath = if (repairArchive) {
                val repairedPath = repairArchiveForInstall(path) ?: run {
                    _uiState.value = _uiState.value.copy(detail = null)
                    finishError(
                        message = appContext.getString(R.string.install_dialog_content_failed),
                        fallbackDetail = archiveFailureDetail(inspection, repairRequested = true)
                    )
                    return@runInstall
                }
                val repairedInspection = VitaArchiveInspector.inspect(repairedPath)
                Log.i(
                    TAG,
                    "Content repair result path=$repairedPath readable=${repairedInspection.readable} " +
                        "metadata=${repairedInspection.hasInstallMetadata} vitamin=${repairedInspection.vitaminDump} " +
                        "unsupported=${repairedInspection.unsupportedCompressionEntries}"
                )
                if (
                    !repairedInspection.readable ||
                    !repairedInspection.hasInstallMetadata ||
                    !repairedInspection.supportedCompression
                ) {
                    _uiState.value = _uiState.value.copy(detail = null)
                    finishError(
                        message = appContext.getString(R.string.install_dialog_content_failed),
                        fallbackDetail = archiveFailureDetail(repairedInspection, repairRequested = true)
                    )
                    return@runInstall
                }
                repairedPath
            } else {
                path
            }
            _uiState.value = _uiState.value.copy(detail = null)
            var installedCount = VitaInstallBridge.installContent(appContext, installPath, systemLanguage())
            Log.i(TAG, "Content install finished repair=$repairArchive installedCount=$installedCount installPath=$installPath")
            // A repaired copy is a temporary, full-size archive in the app cache.
            if (installPath != path) File(installPath).delete()
            if (installedCount <= 0 && !repairArchive && detectedFormat == InstallerArchiveFormat.ZIP) {
                // The direct path failed: fall back once to repacking the archive (the repair
                // path) before reporting an error, instead of always repacking up front.
                Log.i(TAG, "Direct install failed; retrying through archive repair")
                repairArchiveForInstall(path)?.let { repairedPath ->
                    installedCount = VitaInstallBridge.installContent(appContext, repairedPath, systemLanguage())
                    Log.i(TAG, "Repair fallback finished installedCount=$installedCount path=$repairedPath")
                    File(repairedPath).delete()
                }
            }
            if (installedCount > 0) {
                finishSuccess(
                    appContext.resources.getQuantityString(
                        R.plurals.install_dialog_content_done,
                        installedCount,
                        installedCount
                    )
                )
            } else {
                finishError(
                    message = appContext.getString(R.string.install_dialog_content_failed),
                    fallbackDetail = archiveFailureDetail(inspection, repairRequested = repairArchive)
                )
            }
        }
    }

    fun installLicense(uriString: String) {
        runInstall(InstallOperation.License) {
            val path = resolveInstallSource(uriString)
            if (path == null) {
                finishError(appContext.getString(R.string.install_dialog_license_failed))
                return@runInstall
            }
            val success = VitaInstallBridge.installLicense(appContext, path, systemLanguage())
            if (success) {
                finishSuccess(appContext.getString(R.string.install_dialog_license_done))
            } else {
                finishError(appContext.getString(R.string.install_dialog_license_failed))
            }
        }
    }

    fun installPkg(uriString: String, zrif: String) {
        runInstall(InstallOperation.Pkg) {
            val path = resolveInstallSource(uriString)
            if (path == null) {
                finishError(appContext.getString(R.string.install_dialog_pkg_failed))
                return@runInstall
            }
            val success = VitaInstallBridge.installPkg(appContext, path, zrif, systemLanguage())
            if (success) {
                finishSuccess(appContext.getString(R.string.install_dialog_pkg_done))
            } else {
                finishError(appContext.getString(R.string.install_dialog_pkg_failed))
            }
        }
    }

    /**
     * Installs add-on content. DLC packages are placed in the game's addcont
     * folder by the core; the header is inspected first so a game or update
     * package picked by mistake gets a clear error instead of a surprise.
     */
    fun installDlc(uriString: String, zrif: String, expectedTitleId: String? = null) {
        runInstall(InstallOperation.Dlc) {
            val path = resolveInstallSource(uriString)
            if (path == null) {
                finishError(appContext.getString(R.string.install_dialog_dlc_failed))
                return@runInstall
            }
            val info = VitaInstallBridge.inspectPkg(appContext, path)
            if (!info.isDlc) {
                finishError(appContext.getString(R.string.install_dialog_dlc_not_dlc))
                return@runInstall
            }
            val expected = expectedTitleId?.trim()?.takeIf(String::isNotBlank)
            val actual = info.titleId
            if (expected != null && actual != null && !actual.equals(expected, ignoreCase = true)) {
                finishError(
                    appContext.getString(R.string.install_dialog_dlc_wrong_game, actual, expected)
                )
                return@runInstall
            }
            val success = VitaInstallBridge.installPkg(appContext, path, zrif.trim(), systemLanguage())
            if (success) {
                finishSuccess(appContext.getString(R.string.install_dialog_dlc_done))
            } else {
                finishError(appContext.getString(R.string.install_dialog_dlc_failed))
            }
        }
    }

    private fun runInstall(
        operation: InstallOperation,
        block: suspend () -> Unit
    ) {
        if (_uiState.value.status == InstallStatus.Running) return
        nativeProgressOffset = 0f
        nativeProgressScale = 1f
        stagedFilesToCleanup.clear()
        _uiState.value = SetupInstallUiState(
            status = InstallStatus.Running,
            operation = operation
        )

        runningInstallJob = viewModelScope.launch(Dispatchers.IO) {
            EmulatorStorage.touchInstallInProgress(appContext)
            VitaInstallBridge.setListener { progress -> handleProgress(progress) }
            try {
                block()
            } catch (error: Throwable) {
                finishError(
                    message = appContext.getString(R.string.install_dialog_unexpected_error),
                    fallbackDetail = error.message
                )
            } finally {
                // Staged payloads are game-sized. Always remove them, including
                // on failure, otherwise every install permanently leaks a full
                // copy of the source package.
                stagedFilesToCleanup.forEach { staged ->
                    DocumentPathResolver.cleanupStagedFile(appContext, staged)
                }
                stagedFilesToCleanup.clear()
                EmulatorStorage.clearInstallInProgress(appContext)
                _archivePackageSelection.value = null
                pendingPackageChoice = null
                pendingPackageChoices = emptyMap()
                if (runningInstallJob === coroutineContext[Job]) runningInstallJob = null
                VitaInstallBridge.setListener(null)
                nativeProgressOffset = 0f
                nativeProgressScale = 1f
            }
        }
    }

    private suspend fun awaitArchivePackageChoice(
        candidates: List<InstallerPackageCandidate>
    ): InstallerPackageCandidate? {
        val deferred = CompletableDeferred<InstallerPackageCandidate?>()
        val byId = candidates.mapIndexed { index, candidate -> index to candidate }.toMap()
        pendingPackageChoices = byId
        pendingPackageChoice = deferred
        _archivePackageSelection.value = ArchivePackageSelectionUiState(
            message = appContext.getString(R.string.installer_archive_multiple_packages),
            choices = candidates.mapIndexed { index, candidate ->
                val type = when (candidate.kind) {
                    InstallerPackageKind.PKG -> "PKG"
                    InstallerPackageKind.VPK -> "VPK"
                    InstallerPackageKind.CONTENT_DIRECTORY -> appContext.getString(R.string.install_choice_archive_title)
                }
                InstallPackageChoice(index, candidate.displayName, type)
            }
        )
        return try {
            deferred.await()
        } finally {
            if (pendingPackageChoice === deferred) {
                pendingPackageChoice = null
                pendingPackageChoices = emptyMap()
                _archivePackageSelection.value = null
            }
        }
    }

    private fun archiveExpansionFailureDetail(error: Throwable): String {
        val nativeStatus = (error as? InstallerArchiveNativeFailure)?.status
        if (nativeStatus != null) return when (nativeStatus) {
            NativeArchiveExpander.UNSUPPORTED_FORMAT -> appContext.getString(R.string.installer_archive_unsupported)
            NativeArchiveExpander.ENCRYPTED_ARCHIVE -> appContext.getString(R.string.installer_archive_encrypted_unsupported)
            NativeArchiveExpander.UNSAFE_PATH,
            NativeArchiveExpander.DUPLICATE_ENTRY,
            NativeArchiveExpander.LINK_OR_SPECIAL_ENTRY -> appContext.getString(R.string.installer_archive_unsafe)
            NativeArchiveExpander.ENTRY_LIMIT,
            NativeArchiveExpander.EXPANDED_BYTES_LIMIT,
            NativeArchiveExpander.DECODER_MEMORY_LIMIT -> appContext.getString(R.string.installer_archive_limits)
            NativeArchiveExpander.INSUFFICIENT_SPACE -> appContext.getString(R.string.installer_archive_space)
            else -> appContext.getString(R.string.installer_archive_corrupt)
        }
        return when ((error as? InstallerExpansionException)?.failure) {
            InstallerExpansionFailure.UNSUPPORTED_PATH,
            InstallerExpansionFailure.LINK_ENTRY,
            InstallerExpansionFailure.DUPLICATE_ENTRY,
            InstallerExpansionFailure.DUPLICATE_ARCHIVE -> appContext.getString(R.string.installer_archive_unsafe)
            InstallerExpansionFailure.DEPTH_LIMIT,
            InstallerExpansionFailure.ARCHIVE_COUNT_LIMIT,
            InstallerExpansionFailure.ENTRY_COUNT_LIMIT,
            InstallerExpansionFailure.EXPANDED_BYTES_LIMIT,
            InstallerExpansionFailure.DECODER_MEMORY_LIMIT -> appContext.getString(R.string.installer_archive_limits)
            InstallerExpansionFailure.INSUFFICIENT_SPACE -> appContext.getString(R.string.installer_archive_space)
            else -> appContext.getString(R.string.installer_archive_corrupt)
        }
    }

    private fun finishCancelled() {
        _uiState.value = SetupInstallUiState()
    }

    /**
     * Resolves an install source and marks any staged copy for cleanup once the
     * operation finishes.
     */
    private fun resolveInstallSource(uriString: String): String? {
        val path = DocumentPathResolver.resolveFilePath(appContext, uriString, copyToCache = true)
        if (path != null) {
            stagedFilesToCleanup.add(path)
        }
        return path
    }

    private fun handleProgress(progress: NativeInstallProgress) {
        EmulatorStorage.touchInstallInProgress(appContext)
        val isFirmware = progress.stage == FIRMWARE_STAGE
        // Firmware reports the 1-based partition being worked on; the dialog counts finished items.
        val current = (if (isFirmware) progress.current - 1f else progress.current).takeIf { it > 0f }?.roundToInt()
        val total = progress.total.takeIf { it > 0f }?.roundToInt()
        val scaledProgress = nativeProgressOffset + progress.progress.coerceIn(0f, 100f) * nativeProgressScale
        _uiState.value = _uiState.value.copy(
            progress = scaledProgress.coerceIn(0f, 100f),
            current = current,
            total = total,
            detail = if (isFirmware) firmwareProgressText(progress.detail) else progress.detail?.takeIf { it.isNotBlank() }
        )
    }

    private fun firmwareProgressText(detail: String?): String? {
        val parsed = FirmwareProgressDetail.parse(detail) ?: return null
        return when (parsed.phase) {
            FirmwareProgressDetail.Phase.VALIDATE -> appContext.getString(R.string.install_dialog_firmware_validating)
            FirmwareProgressDetail.Phase.DECRYPT -> appContext.getString(R.string.install_dialog_firmware_decrypting, parsed.partition)
            FirmwareProgressDetail.Phase.EXTRACT -> appContext.getString(
                R.string.install_dialog_firmware_extracting,
                parsed.partition,
                parsed.files.toInt()
            )
            FirmwareProgressDetail.Phase.COMMIT -> appContext.getString(R.string.install_dialog_firmware_finalizing)
        }
    }

    @StringRes
    private fun firmwareFailureDetail(status: FirmwareInstallStatus): Int = when (status) {
        FirmwareInstallStatus.NOT_PUP -> R.string.install_dialog_firmware_not_pup
        FirmwareInstallStatus.TRUNCATED -> R.string.install_dialog_firmware_truncated
        FirmwareInstallStatus.CORRUPT -> R.string.install_dialog_firmware_corrupt
        FirmwareInstallStatus.IO_ERROR -> R.string.install_dialog_firmware_io_error
        else -> R.string.install_dialog_firmware_internal
    }

    private fun finishNoSpace(requiredBytes: Long) {
        val megabytes = ((requiredBytes + 1024L * 1024L - 1L) / (1024L * 1024L)).coerceAtLeast(1L).toInt()
        _uiState.value = _uiState.value.copy(detail = null)
        finishError(
            appContext.getString(R.string.install_dialog_firmware_failed),
            appContext.getString(R.string.install_dialog_firmware_no_space, megabytes)
        )
    }

    private fun repairArchiveForInstall(path: String): String? {
        if (!VitaArchiveRepacker.canRepack(path)) return null
        _uiState.value = _uiState.value.copy(
            progress = 0f,
            current = null,
            total = null,
            detail = appContext.getString(R.string.install_dialog_repack_preparing)
        )
        return VitaArchiveRepacker.repackToInstallZip(
            sourcePath = path,
            cacheRoot = EmulatorStorage.installStagingRoot(appContext)
        ) { progress ->
            _uiState.value = _uiState.value.copy(
                progress = (progress.progress * REPAIR_REPACK_PROGRESS_SCALE).coerceIn(0f, REPAIR_NATIVE_PROGRESS_OFFSET),
                current = progress.current,
                total = progress.total,
                detail = progress.detail?.let {
                    appContext.getString(R.string.install_dialog_repack_entry, it)
                } ?: appContext.getString(R.string.install_dialog_repack_preparing)
            )
        }?.absolutePath?.also {
            stagedFilesToCleanup.add(it)
            nativeProgressOffset = REPAIR_NATIVE_PROGRESS_OFFSET
            nativeProgressScale = REPAIR_NATIVE_PROGRESS_SCALE
            _uiState.value = _uiState.value.copy(
                progress = REPAIR_NATIVE_PROGRESS_OFFSET,
                current = null,
                total = null,
                detail = appContext.getString(R.string.install_dialog_repack_installing)
            )
        }
    }

    private fun archiveFailureDetail(
        inspection: VitaArchiveInspection,
        repairRequested: Boolean
    ): String {
        val missingBase = inspection.patchTitleIds.firstOrNull { titleId ->
            val base = File(EmulatorStorage.ux0AppRoot(appContext), titleId)
            !base.isDirectory || base.listFiles().isNullOrEmpty()
        }
        return when {
            !inspection.readable -> inspection.errorMessage
                ?: appContext.getString(R.string.install_dialog_archive_unreadable)
            !inspection.hasInstallMetadata -> appContext.getString(R.string.install_dialog_archive_missing_metadata)
            missingBase != null -> appContext.getString(R.string.install_dialog_archive_requires_base, missingBase)
            !inspection.supportedCompression -> appContext.resources.getQuantityString(
                R.plurals.install_dialog_archive_unsupported_compression,
                inspection.unsupportedCompressionEntries,
                inspection.unsupportedCompressionEntries
            )
            repairRequested -> appContext.getString(R.string.install_dialog_repack_failed)
            else -> appContext.getString(R.string.install_dialog_content_try_repair)
        }
    }

    private fun finishSuccess(message: String) {
        InstallStateBus.notifyCompleted()
        _uiState.value = _uiState.value.copy(
            status = InstallStatus.Success,
            progress = 100f,
            current = null,
            total = null,
            detail = null,
            message = message
        )
    }

    private fun finishError(
        message: String,
        fallbackDetail: String? = null
    ) {
        val detailText = _uiState.value.detail?.takeIf { it.isNotBlank() }
            ?: fallbackDetail?.takeIf { it.isNotBlank() }
        _uiState.value = _uiState.value.copy(
            status = InstallStatus.Error,
            current = null,
            total = null,
            message = message,
            detail = detailText
        )
    }

    private fun systemLanguage(): Int = configRepository.load().sysLang

    internal companion object {
        /**
         * Expansion (copy to staging, scan, maybe repack) is only for containers the native
         * installer can't take directly: 7z/RAR and ZIPs without Vita install metadata.
         * Installable ZIPs always go straight to the native installer; broken ones are
         * handled by the explicit repair action, not by default.
         */
        internal fun shouldExpandBeforeInstall(format: InstallerArchiveFormat?, directInstallableZip: Boolean): Boolean =
            format != null && !directInstallableZip

        const val TAG = "SetupInstallViewModel"
        const val FIRMWARE_STAGE = "firmware"
        const val REPAIR_NATIVE_PROGRESS_OFFSET = 45f
        const val REPAIR_NATIVE_PROGRESS_SCALE = 0.55f
        const val REPAIR_REPACK_PROGRESS_SCALE = 0.45f
    }
}
