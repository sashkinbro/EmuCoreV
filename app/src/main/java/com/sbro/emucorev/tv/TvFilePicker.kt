// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.tv


import androidx.compose.runtime.mutableIntStateOf
import android.net.Uri
import androidx.activity.compose.LocalActivityResultRegistryOwner
import androidx.activity.result.ActivityResultRegistry
import androidx.activity.result.ActivityResultRegistryOwner
import androidx.activity.result.contract.ActivityResultContract
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.Stable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.platform.LocalContext
import androidx.core.app.ActivityOptionsCompat
import com.sbro.emucorev.core.LocalTvUiEnvironment
import java.io.File

enum class TvFileMode { FILE, FILES, FOLDER, SAVE, MANAGE }

/** One choice for the TV file browser. [onResult] gets nothing when the user leaves without choosing. */
class TvFileRequest(
    val mode: TvFileMode,
    val purpose: TvFilePurpose = TvFilePurpose.OTHER,
    val mimeTypes: List<String> = emptyList(),
    /** The kinds of files that will do; empty when the [mimeTypes] tell. */
    val extensions: Set<String> = emptySet(),
    /** The name of the file to save. */
    val name: String? = null,
    /** Asks the system's picker instead, where the TV has one. */
    val onOtherApp: ((onChosen: (List<Uri>) -> Unit) -> Unit)? = null,
    val onResult: (List<Uri>) -> Unit
) {
    internal fun copy(purpose: TvFilePurpose, extensions: Set<String>) =
        TvFileRequest(mode, purpose, mimeTypes, extensions, name, onOtherApp, onResult)
}

/** Opens the TV file browser; null outside the TV interface. */
val LocalTvFilePicker = staticCompositionLocalOf<TvFilePicker?> { null }

@Stable
class TvFilePicker internal constructor(private val system: ActivityResultRegistry) {
    internal var request by mutableStateOf<TvFileRequest?>(null)
        private set

    fun open(request: TvFileRequest) {
        this.request = request
    }

    /** How many times the files on this TV may have been changed from the menu. */
    internal var managed by mutableIntStateOf(0)
        private set

    internal fun finish(chosen: List<Uri>) {
        val finished = request ?: return
        request = null
        if (finished.mode == TvFileMode.MANAGE) managed++
        finished.onResult(chosen)
    }

    private var expected: Pair<TvFilePurpose, Set<String>>? = null

    /** Says what the next file is for: the screens ask for it with a contract that takes any file. */
    fun expect(purpose: TvFilePurpose, vararg extensions: String) {
        expected = purpose to extensions.toSet()
    }

    private var forwarded = 0

    /** Runs [contract] the ordinary way, in the system. */
    internal fun <I, O> launchInSystem(
        contract: ActivityResultContract<I, O>,
        input: I,
        options: ActivityOptionsCompat? = null,
        onResult: (O) -> Unit
    ) {
        val key = "tv-forward-${forwarded++}"
        val launcher = system.register(key, contract) { onResult(it) }
        launcher.launch(input, options)
    }

    /**
     * Every screen asks for a file with the usual contracts. In the TV interface those requests come here
     * and open the app's own browser; anything else (permissions, sign-in) goes on to the system.
     */
    internal val registry = object : ActivityResultRegistry() {
        override fun <I, O> onLaunch(
            requestCode: Int,
            contract: ActivityResultContract<I, O>,
            input: I,
            options: ActivityOptionsCompat?
        ) {
            val asked = request(requestCode, contract, input, options)
            val known = expected
            expected = null
            if (asked != null) open(known?.let { (purpose, extensions) -> asked.copy(purpose, extensions) } ?: asked)
            else launchInSystem(contract, input, options) { dispatchResult(requestCode, it) }
        }

        private fun <I, O> request(
            requestCode: Int,
            contract: ActivityResultContract<I, O>,
            input: I,
            options: ActivityOptionsCompat?
        ): TvFileRequest? {
            fun one(uris: List<Uri>) {
                dispatchResult(requestCode, uris.firstOrNull())
            }
            fun many(uris: List<Uri>) {
                dispatchResult(requestCode, uris)
            }
            val otherApp: ((List<Uri>) -> Unit) -> Unit = { onChosen ->
                launchInSystem(contract, input, options) { result ->
                    onChosen(if (result is List<*>) result.filterIsInstance<Uri>() else listOfNotNull(result as? Uri))
                }
            }
            return when (contract) {
                is ActivityResultContracts.OpenDocument ->
                    TvFileRequest(TvFileMode.FILE, mimeTypes = mimes(input), onOtherApp = otherApp, onResult = ::one)
                is ActivityResultContracts.GetContent ->
                    TvFileRequest(TvFileMode.FILE, mimeTypes = mimes(input), onOtherApp = otherApp, onResult = ::one)
                is ActivityResultContracts.PickVisualMedia ->
                    TvFileRequest(TvFileMode.FILE, mimeTypes = MEDIA, onOtherApp = otherApp, onResult = ::one)
                is ActivityResultContracts.OpenMultipleDocuments ->
                    TvFileRequest(TvFileMode.FILES, mimeTypes = mimes(input), onOtherApp = otherApp, onResult = ::many)
                is ActivityResultContracts.PickMultipleVisualMedia ->
                    TvFileRequest(TvFileMode.FILES, mimeTypes = MEDIA, onOtherApp = otherApp, onResult = ::many)
                is ActivityResultContracts.OpenDocumentTree ->
                    TvFileRequest(TvFileMode.FOLDER, onOtherApp = otherApp, onResult = ::one)
                is ActivityResultContracts.CreateDocument ->
                    TvFileRequest(TvFileMode.SAVE, name = input as? String, onOtherApp = otherApp, onResult = ::one)
                else -> null
            }
        }

        private fun mimes(input: Any?): List<String> = when (input) {
            is Array<*> -> input.filterIsInstance<String>()
            is String -> listOf(input)
            else -> emptyList()
        }.filterNot { it == "*/*" }
    }

    private companion object {
        val MEDIA = listOf("image/*", "video/*")
    }
}

/** Whether a file fits what was asked for; unknown types always do. */
internal fun fitsRequest(file: File, request: TvFileRequest): Boolean =
    if (request.extensions.isNotEmpty()) file.extension.lowercase() in request.extensions else request.mimeTypes.isEmpty() || TvFilesProvider.mimeType(file).let { type ->
        type == "application/octet-stream" ||
            request.mimeTypes.any { it == type || it.endsWith("/*") && type.startsWith(it.removeSuffix("*")) }
    }

/**
 * What the TV interface does for all of [content]: every file and folder request is answered by the app's own
 * browser, text fields open the keyboard only on OK, and links show a code for the phone. On phones and tablets it changes nothing: the
 * screens keep talking to the system directly.
 */
@Composable
fun TvSupport(content: @Composable () -> Unit) {
    val system = LocalActivityResultRegistryOwner.current
    val enabled = LocalTvUiEnvironment.current.enabled
    val picker = remember(system, enabled) { if (enabled && system != null) TvFilePicker(system.activityResultRegistry) else null }
    val owner = remember(system, picker) {
        if (picker == null) system else object : ActivityResultRegistryOwner {
            override val activityResultRegistry = picker.registry
        }
    }
    if (owner == null) return TvLinks { TvTyping(content) }
    CompositionLocalProvider(LocalActivityResultRegistryOwner provides owner, LocalTvFilePicker provides picker) {
        TvLinks { TvTyping(content) }
        picker?.request?.let { request ->
            TvFileBrowser(LocalContext.current, request, picker)
        }
    }
}
