// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.translations

import android.app.Application
import android.net.Uri
import android.provider.DocumentsContract
import android.provider.OpenableColumns
import androidx.annotation.StringRes
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.sbro.emucorev.R
import com.sbro.emucorev.core.DocumentPathResolver
import com.sbro.emucorev.core.EmulatorStorage
import com.sbro.emucorev.core.NativeLibraryLoader
import com.sbro.emucorev.core.SaveStateBridge
import com.sbro.emucorev.core.translations.CatalogTranslation
import com.sbro.emucorev.core.translations.ChosenFile
import com.sbro.emucorev.core.translations.InstalledTranslation
import com.sbro.emucorev.core.translations.PreparedTranslation
import com.sbro.emucorev.core.translations.TranslationCatalog
import com.sbro.emucorev.core.translations.TranslationCatalogRepository
import com.sbro.emucorev.core.translations.TranslationException
import com.sbro.emucorev.core.translations.TranslationFailure
import com.sbro.emucorev.core.translations.TranslationInstaller
import com.sbro.emucorev.core.translations.TranslationNote
import com.sbro.emucorev.core.translations.TranslationStore
import com.sbro.emucorev.core.translations.UnpackedTranslation
import com.sbro.emucorev.data.InstalledGameRepository
import com.sbro.emucorev.data.InstalledVitaGame
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import java.io.File

/** The folder of the game, by which its translation is found; the title id in all but odd homebrew. */
internal val InstalledVitaGame.folder: String get() = File(installPath).name

data class TranslationMessage(@param:StringRes val text: Int, val argument: String? = null)

data class TranslationManagerState(
    val games: List<InstalledVitaGame> = emptyList(),
    val installed: Map<String, List<InstalledTranslation>> = emptyMap(),
    val catalog: List<CatalogTranslation> = emptyList(),
    val loading: Boolean = true,
    val catalogLoading: Boolean = false,
    val catalogFailed: Boolean = false,
    /** What is being installed: the id of a translation, or "" for a file. */
    val busy: String? = null,
    /** 0…1 while a package is downloaded, null when it is not known how long it takes. */
    val progress: Float? = null,
    /** An archive that does not say which of the games it is for. */
    val askGame: Boolean = false,
    val messages: List<TranslationMessage> = emptyList()
)

/** Only one translation of a game is on. */
internal fun TranslationManagerState.switched(translation: InstalledTranslation, on: Boolean): TranslationManagerState =
    copy(installed = installed.mapValues { (titleId, list) ->
        if (titleId != translation.titleId) list else list.map { it.copy(active = on && it.id == translation.id) }
    })

internal fun TranslationManagerState.without(translation: InstalledTranslation): TranslationManagerState =
    copy(installed = installed.mapValues { (titleId, list) ->
        if (titleId != translation.titleId) list else list.filter { it.id != translation.id }
    }.filterValues { it.isNotEmpty() })

class TranslationManagerViewModel(application: Application) : AndroidViewModel(application) {
    private val _state = MutableStateFlow(TranslationManagerState())
    val state: StateFlow<TranslationManagerState> = _state.asStateFlow()

    private val store get() = TranslationStore(File(EmulatorStorage.vitaRoot(getApplication()), "ux0"))
    private val catalog = TranslationCatalogRepository(File(application.filesDir, "translations/catalog.json"))
    private var waiting: Pair<UnpackedTranslation, TranslationNote>? = null
    /** The files are changed by one at a time. */
    private val files = Mutex()
    private var changes = 0

    init {
        viewModelScope.launch {
            withContext(Dispatchers.IO) { runCatching { store.sweep(STALE_MS, System.currentTimeMillis()) } }
            read()
            _state.update { it.copy(loading = false) }
            loadCatalog()
        }
    }

    fun refresh() {
        viewModelScope.launch { read() }
        loadCatalog()
    }

    private suspend fun read() {
        val (games, installed) = withContext(Dispatchers.IO) {
            val games = InstalledGameRepository().loadInstalledGames(getApplication())
            games to runCatching { store.listAll() }.getOrDefault(emptyMap())
        }
        _state.update { it.copy(games = games, installed = installed) }
    }

    fun loadCatalog() {
        if (_state.value.catalogLoading) return
        _state.update { it.copy(catalogLoading = true, catalogFailed = false) }
        viewModelScope.launch {
            // the list of the last time at once, the new one when it comes
            if (_state.value.catalog.isEmpty()) {
                val known = withContext(Dispatchers.IO) { catalog.cached() }
                _state.update { it.copy(catalog = known) }
            }
            val fresh = withContext(Dispatchers.IO) { runCatching { catalog.load() }.getOrNull() }
            _state.update { it.copy(catalog = fresh ?: it.catalog, catalogFailed = fresh == null, catalogLoading = false) }
        }
    }

    /** [entry] is what the catalogue says about a file that was downloaded from the page of its authors. */
    fun installArchive(uri: Uri, titleId: String?, entry: CatalogTranslation? = null) = work("") {
        val name = DocumentPathResolver.getDisplayName(getApplication(), uri.toString())
        val path = DocumentPathResolver.resolveFilePath(getApplication(), uri.toString(), copyToCache = true)
        if (path == null) {
            // the copy did not come about: for want of room, or because the file does not open
            installer().requireRoom(sizeOf(uri))
            throw TranslationException(TranslationFailure.NOT_READABLE, name)
        }
        val unpacked = try {
            installer().unpackArchive(File(path))
        } finally {
            DocumentPathResolver.cleanupStagedFile(getApplication(), path)
        }
        place(unpacked, titleId, entry?.let(::noteOf) ?: noteOf(name))
    }

    fun installFolder(uri: Uri, titleId: String?) = work("") {
        val name = folderName(uri)
        val unpacked = installer().unpackFolder(filesOf(uri, name))
        place(unpacked, titleId, noteOf("$name."))
    }

    fun installFromCatalog(entry: CatalogTranslation, titleId: String) = work(entry.id) {
        val file = entry.file ?: return@work
        val download = File(EmulatorStorage.installStagingRoot(getApplication()), "translation-${entry.id}.part")
        download.parentFile?.mkdirs()
        val unpacked = try {
            installer().download(file, download) { progress -> _state.update { it.copy(progress = progress) } }
            _state.update { it.copy(progress = null) }
            installer().unpackArchive(download)
        } finally {
            download.delete()
        }
        place(unpacked, titleId, noteOf(entry))
    }

    /** The answer to [TranslationManagerState.askGame]; null: never mind. */
    fun chooseGame(titleId: String?) {
        val (unpacked, note) = waiting ?: return
        waiting = null
        _state.update { it.copy(askGame = false) }
        if (titleId == null) {
            viewModelScope.launch(Dispatchers.IO) { unpacked.close() }
        } else if (!work("") { place(unpacked, titleId, note) }) unpacked.close()
    }

    fun use(translation: InstalledTranslation, on: Boolean) = change({ it.switched(translation, on) }) {
        requireNotRunning(translation.titleId)
        store.use(translation.titleId, translation.id.takeIf { on })
    }

    fun delete(translation: InstalledTranslation) = change({ it.without(translation) }) {
        requireNotRunning(translation.titleId)
        store.delete(translation.titleId, translation.id)
    }

    /**
     * A change that takes a moment: it is seen at once and nothing is said to be going on, for that would only blink.
     * What the storage really has is read when the last of the changes is done, so that none of them is seen to go back.
     */
    private fun change(seen: (TranslationManagerState) -> TranslationManagerState, block: suspend () -> Unit) {
        if (_state.value.busy != null) return
        changes++
        _state.update(seen)
        viewModelScope.launch {
            try {
                withContext(Dispatchers.IO) { files.withLock { block() } }
            } catch (cancelled: CancellationException) {
                throw cancelled
            } catch (error: Exception) {
                tell(listOf(messageOf(error)))
            } finally {
                changes--
            }
            if (changes > 0) return@launch
            val installed = withContext(Dispatchers.IO) { runCatching { store.listAll() }.getOrDefault(emptyMap()) }
            if (changes == 0) _state.update { it.copy(installed = installed) }
        }
    }

    fun messageShown() = _state.update { it.copy(messages = it.messages.drop(1)) }

    private fun place(unpacked: UnpackedTranslation, titleId: String?, note: TranslationNote) {
        val games = _state.value.games
        val game = if (titleId != null) games.firstOrNull { it.folder.equals(titleId, ignoreCase = true) }
        else games.filter { it.folder.uppercase() in unpacked.titleIds }.singleOrNull()
        if (game == null && titleId == null && games.isNotEmpty()) {
            waiting = unpacked to note
            _state.update { it.copy(askGame = true) }
            return
        }
        unpacked.use {
            if (game == null) throw TranslationException(
                if (unpacked.titleIds.isEmpty()) TranslationFailure.NOTHING_FOUND else TranslationFailure.OTHER_GAME, unpacked.titleIds.joinToString()
            )
            requireNotRunning(game.folder)
            say(installer().install(unpacked, game.folder, File(game.installPath), note))
        }
    }

    private fun say(result: PreparedTranslation) = tell(
        listOfNotNull(
            TranslationMessage(R.string.translations_done, result.files.toString()),
            result.madeFor?.let { TranslationMessage(R.string.translations_made_for, it) },
            TranslationMessage(R.string.translations_needs_plugin).takeIf { result.needsPlugin }
        )
    )

    private fun tell(messages: List<TranslationMessage>) = _state.update { it.copy(messages = it.messages + messages) }

    /** One thing at a time; false when something is going on already. */
    private fun work(id: String, block: suspend () -> Unit): Boolean {
        if (_state.value.busy != null) return false
        _state.update { it.copy(busy = id, progress = null) }
        viewModelScope.launch {
            try {
                withContext(Dispatchers.IO) { files.withLock { block() } }
            } catch (cancelled: CancellationException) {
                throw cancelled
            } catch (error: Exception) {
                tell(listOf(messageOf(error)))
            } finally {
                _state.update { it.copy(busy = null, progress = null) }
            }
            read()
        }
        return true
    }

    private fun messageOf(error: Exception): TranslationMessage = when ((error as? TranslationException)?.failure) {
        TranslationFailure.NOTHING_FOUND -> TranslationMessage(R.string.translations_error_nothing)
        TranslationFailure.OTHER_GAME -> TranslationMessage(R.string.translations_error_other_game, error.message)
        TranslationFailure.UNSUPPORTED_ARCHIVE -> TranslationMessage(R.string.translations_add_hint)
        TranslationFailure.ENCRYPTED_ARCHIVE -> TranslationMessage(R.string.installer_archive_encrypted_unsupported)
        TranslationFailure.UNSAFE_ARCHIVE -> TranslationMessage(R.string.installer_archive_unsafe)
        TranslationFailure.TOO_BIG -> TranslationMessage(R.string.translations_error_too_big)
        TranslationFailure.NO_SPACE -> TranslationMessage(R.string.installer_archive_space)
        TranslationFailure.DELTA_PATCH -> TranslationMessage(R.string.translations_error_delta)
        TranslationFailure.NOT_READABLE -> TranslationMessage(R.string.translations_error_not_readable)
        TranslationFailure.CHECKSUM, TranslationFailure.NETWORK -> TranslationMessage(R.string.translations_error_network)
        TranslationFailure.RUNNING -> TranslationMessage(R.string.translations_error_running)
        TranslationFailure.FAILED, null -> TranslationMessage(R.string.translations_error_failed)
    }

    /** A running game has the files of its translation open and knows the list of them. */
    private fun requireNotRunning(titleId: String) {
        val running = runCatching { SaveStateBridge.runningTitleId() }.getOrDefault("")
        if (running.equals(titleId, ignoreCase = true)) throw TranslationException(TranslationFailure.RUNNING, titleId)
    }

    private fun installer(): TranslationInstaller {
        NativeLibraryLoader.ensureLoaded(getApplication())
        return TranslationInstaller(store)
    }

    private fun noteOf(fileName: String) =
        TranslationNote(id = TranslationInstaller.idOfFile(fileName), name = fileName.substringBeforeLast('.'))

    private fun noteOf(entry: CatalogTranslation) = TranslationNote(
        id = entry.id, name = entry.game, language = entry.language, version = entry.version,
        authors = entry.authors, page = entry.page, catalogId = entry.id
    )

    private fun folderName(tree: Uri): String =
        DocumentsContract.getTreeDocumentId(tree).substringAfterLast(':').substringAfterLast('/').trimStart('.').ifBlank { "folder" }

    private fun sizeOf(uri: Uri): Long = runCatching {
        getApplication<Application>().contentResolver.query(uri, arrayOf(OpenableColumns.SIZE), null, null, null)
            ?.use { cursor -> if (cursor.moveToFirst()) cursor.getLong(0) else 0L }
    }.getOrNull() ?: 0L

    /** The files of the chosen folder [tree], found one after another, so that a wrong folder is noticed early. */
    private fun filesOf(tree: Uri, name: String): Sequence<ChosenFile> {
        val resolver = getApplication<Application>().contentResolver
        val columns = arrayOf(
            DocumentsContract.Document.COLUMN_DOCUMENT_ID, DocumentsContract.Document.COLUMN_DISPLAY_NAME,
            DocumentsContract.Document.COLUMN_MIME_TYPE, DocumentsContract.Document.COLUMN_SIZE
        )

        fun files(document: String, path: String, depth: Int): Sequence<ChosenFile> = sequence {
            if (depth > MAX_DEPTH) return@sequence
            val folders = mutableListOf<Pair<String, String>>()
            val here = mutableListOf<ChosenFile>()
            resolver.query(DocumentsContract.buildChildDocumentsUriUsingTree(tree, document), columns, null, null, null)?.use { cursor ->
                while (cursor.moveToNext()) {
                    val id = cursor.getString(0)
                    val child = cursor.getString(1)
                    if (child.isNullOrBlank() || '/' in child || child.startsWith(".")) continue
                    if (cursor.getString(2) == DocumentsContract.Document.MIME_TYPE_DIR) folders += id to "$path/$child"
                    else here += ChosenFile("$path/$child", cursor.getLong(3)) { resolver.openInputStream(DocumentsContract.buildDocumentUriUsingTree(tree, id)) }
                }
            } ?: throw TranslationException(TranslationFailure.NOT_READABLE, path)
            yieldAll(here)
            folders.forEach { (id, folder) -> yieldAll(files(id, folder, depth + 1)) }
        }
        return files(DocumentsContract.getTreeDocumentId(tree), name, 0)
    }

    override fun onCleared() {
        waiting?.first?.close()
    }

    companion object {
        private const val STALE_MS = 60 * 60 * 1000L
        private const val MAX_DEPTH = 24

        /** The catalogue has another version of it than the device. */
        internal fun hasUpdate(installed: InstalledTranslation, catalog: List<CatalogTranslation>): CatalogTranslation? =
            catalog.firstOrNull { it.id == installed.catalogId }
                ?.takeIf { it.version.isNotBlank() && !TranslationCatalog.sameVersion(it.version, installed.version) }

        /** What the list shows, what fits the games of the device first. */
        internal fun visible(
            catalog: List<CatalogTranslation>, games: List<InstalledVitaGame>, query: String, language: String?, onlyMine: Boolean
        ): List<CatalogTranslation> {
            val mine = games.mapTo(HashSet()) { it.folder.uppercase() }
            fun fits(entry: CatalogTranslation) = entry.titles.any { it.id.uppercase() in mine }
            val words = query.trim().split(' ').filter(String::isNotEmpty)
            return catalog.filter { entry ->
                (language == null || entry.language.equals(language, ignoreCase = true)) && (!onlyMine || fits(entry)) &&
                    words.all { word -> entry.game.contains(word, true) || entry.authors.contains(word, true) || entry.titles.any { it.id.contains(word, true) } }
            }.sortedWith(compareBy({ !fits(it) }, { it.game.lowercase() }, { it.language }))
        }
    }
}
