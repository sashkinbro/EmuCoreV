// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.files

import android.app.Application
import android.net.Uri
import android.os.SystemClock
import android.util.Log
import androidx.annotation.StringRes
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.SavedStateHandle
import androidx.lifecycle.viewModelScope
import com.sbro.emucorev.R
import com.sbro.emucorev.core.BackupSessionGate
import com.sbro.emucorev.data.drive.DriveBackupException
import com.sbro.emucorev.data.files.AppFileEntry
import com.sbro.emucorev.data.files.AppFileTransfer
import com.sbro.emucorev.data.files.FileConflict
import com.sbro.emucorev.data.files.FileProblem
import com.sbro.emucorev.data.files.FileProblemException
import com.sbro.emucorev.data.files.FileProgress
import com.sbro.emucorev.data.files.FileWork
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.receiveAsFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.isActive
import kotlinx.coroutines.job
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import java.io.File

internal data class FileRow(
    val entry: AppFileEntry,
    /** Set for a folder that is called by what it is for. */
    val place: AppFilePlace?,
    /** Whether it can be renamed, moved and deleted. */
    val changeable: Boolean
)

internal class FileClipboard(val files: List<File>, val move: Boolean)

internal data class RunningWork(@param:StringRes val title: Int, val progress: FileProgress? = null)

/** Names that are taken where something is about to go, and what to do once the user has decided. */
internal class FileQuestion(val taken: List<String>, val go: (FileConflict) -> Unit)

internal data class FileManagerState(
    /** The open folder, or null for the first page. */
    val folder: File? = null,
    val path: List<String> = emptyList(),
    val rows: List<FileRow> = emptyList(),
    val loading: Boolean = true,
    /** Whether files can be put here. */
    val writable: Boolean = false,
    /** Files marked by the user; null while nothing is being marked. */
    val marked: Set<File>? = null,
    val clipboard: FileClipboard? = null,
    val work: RunningWork? = null,
    val question: FileQuestion? = null,
    /** The row the gamepad focus goes to once the list is there. */
    val focusOn: File? = null,
    /** Grows with each page that opens. */
    val page: Int = 0
)

internal class FileManagerViewModel(app: Application, private val saved: SavedStateHandle) : AndroidViewModel(app) {
    private val places by lazy { AppFilePlaces.of(app) }
    private val store get() = places.store
    private val transfer by lazy { AppFileTransfer(app.contentResolver, store) }

    private val _state = MutableStateFlow(FileManagerState())
    val state: StateFlow<FileManagerState> = _state.asStateFlow()

    private val _messages = Channel<Int>(Channel.BUFFERED)
    val messages = _messages.receiveAsFlow()

    private var loadJob: Job? = null
    private var workJob: Job? = null

    init {
        viewModelScope.launch {
            withContext(Dispatchers.IO) { workLock.withLock { runCatching { store.clearLeftovers() } } }
            show(saved.get<String>(FOLDER)?.let(::File))
        }
    }

    /** The folder that was opened from the first page. A place can also be reached through the folder it lies in. */
    private var first: File?
        get() = saved.get<String>(FIRST)?.let(::File)
        set(value) { saved[FIRST] = value?.path }

    fun open(folder: File) {
        if (_state.value.folder == null) first = folder
        show(folder)
    }

    /** To the folder above; false on the first page. */
    fun up(): Boolean {
        val folder = _state.value.folder ?: return false
        val parent = folder.parentFile
        show(if (folder == first || parent == null || parent == places.root || !store.contains(parent)) null else parent, focusOn = folder)
        return true
    }

    private fun show(folder: File?, focusOn: File? = null) = load(folder, focusOn, opened = true)

    private fun refresh(focusOn: File? = null) = load(_state.value.folder, focusOn, opened = false)

    private fun load(wanted: File?, focusOn: File?, opened: Boolean) {
        loadJob?.cancel()
        loadJob = viewModelScope.launch {
            val loaded = withContext(Dispatchers.IO) {
                // A folder that is gone by now gives the first page.
                val folder = wanted?.takeIf { it.isDirectory && store.contains(it) }
                val rows = if (folder != null) {
                    store.list(folder).map(::row)
                } else {
                    val known = places.places.map { it.folder }.toSet()
                    places.places.filter { it.folder.isDirectory }.map { row(store.entry(it.folder)) } +
                        store.list(places.root).filterNot { it.file in known }.map(::row)
                }
                Triple(folder, rows, store.canAddTo(folder ?: places.root))
            }
            val (folder, rows, writable) = loaded
            saved[FOLDER] = folder?.path
            _state.update { old ->
                val files = rows.mapTo(HashSet()) { it.entry.file }
                old.copy(
                    folder = folder,
                    path = pathOf(folder),
                    rows = rows,
                    loading = false,
                    writable = writable,
                    marked = if (opened) null else old.marked?.intersect(files),
                    focusOn = focusOn,
                    page = if (opened) old.page + 1 else old.page
                )
            }
        }
    }

    private fun row(entry: AppFileEntry) = FileRow(entry, places.placeOf(entry.file), store.canChange(entry.file))

    private fun pathOf(folder: File?): List<String> {
        val names = ArrayDeque<String>()
        var at = folder
        while (at != null && at != places.root) {
            names.addFirst(at.name)
            at = if (at == first) null else at.parentFile?.takeIf(store::contains)
        }
        return names
    }

    // Marking and the clipboard

    fun startMarking(first: File? = null) = _state.update { it.copy(marked = setOfNotNull(first)) }

    fun stopMarking() = _state.update { it.copy(marked = null) }

    fun toggle(file: File) = _state.update { state ->
        val marked = state.marked ?: return@update state
        state.copy(marked = if (file in marked) marked - file else marked + file)
    }

    fun markAll() = _state.update { state ->
        val all = state.rows.mapTo(LinkedHashSet()) { it.entry.file }
        state.copy(marked = if (state.marked == all) emptySet() else all)
    }

    fun take(files: List<File>, move: Boolean) =
        _state.update { it.copy(clipboard = FileClipboard(files, move), marked = null) }

    fun dropClipboard() = _state.update { it.copy(clipboard = null) }

    // Work

    private val target get() = _state.value.folder ?: places.root

    fun paste() {
        val clipboard = _state.value.clipboard ?: return
        val folder = target
        // Next to itself a copy always gets a name of its own.
        val coming = clipboard.files.filter { it.parentFile != folder }
        val run = { conflict: FileConflict ->
            val title = if (clipboard.move) R.string.files_working_move else R.string.files_working_copy
            work(title, onDone = ::dropClipboard) { work ->
                if (clipboard.move) {
                    store.move(clipboard.files, folder, conflict, work)
                } else {
                    val (here, others) = clipboard.files.partition { it.parentFile == folder }
                    if (here.isNotEmpty()) store.copy(here, folder, FileConflict.KEEP_BOTH, work)
                    if (others.isNotEmpty()) store.copy(others, folder, conflict, work)
                }
            }
        }
        askIfTaken(folder, names = { coming.map(File::getName) }, run)
    }

    fun createFolder(name: String) = quick { store.createFolder(target, name) }

    fun rename(file: File, name: String) = quick { store.rename(file, name) }

    fun delete(files: List<File>) =
        work(R.string.files_working_delete, onDone = ::stopMarking) { store.delete(files, it) }

    fun unzip(archive: File) {
        val folder = target
        askIfTaken(folder, names = { listOf(store.unzippedName(archive)) }) { conflict ->
            work(R.string.files_working_unzip) { store.unzip(archive, folder, conflict, it) }
        }
    }

    fun addFiles(uris: List<Uri>) {
        if (uris.isEmpty()) return
        val folder = target
        askIfTaken(folder, names = { transfer.fileNames(uris) }) { conflict ->
            work(R.string.files_working_copy) { transfer.addFiles(uris, folder, conflict, it) }
        }
    }

    fun addFolder(tree: Uri) {
        val folder = target
        askIfTaken(folder, names = { listOf(transfer.folderName(tree)) }) { conflict ->
            work(R.string.files_working_copy) { transfer.addFolder(tree, folder, conflict, it) }
        }
    }

    fun saveFile(file: File, uri: Uri) =
        work(R.string.files_working_copy, onDone = ::stopMarking) { transfer.saveFile(file, uri, it) }

    fun saveInto(files: List<File>, tree: Uri) =
        work(R.string.files_working_copy, onDone = ::stopMarking) { transfer.saveInto(files, tree, it) }

    suspend fun sizeOf(file: File): Long = withContext(Dispatchers.IO) { store.sizeOf(file) }

    fun answer(conflict: FileConflict?) {
        val question = _state.value.question ?: return
        _state.update { it.copy(question = null) }
        conflict?.let(question.go)
    }

    fun cancelWork() {
        workJob?.cancel()
    }

    fun failed() = say(R.string.files_failed)

    private fun askIfTaken(folder: File, names: () -> List<String>, go: (FileConflict) -> Unit) {
        viewModelScope.launch {
            val taken = attempt { store.taken(names(), folder) } ?: return@launch
            if (taken.isEmpty()) go(FileConflict.KEEP_BOTH) else _state.update { it.copy(question = FileQuestion(taken, go)) }
        }
    }

    /** Work so short that it shows no progress. The focus then goes to the file it gives. */
    private fun quick(block: () -> File) {
        viewModelScope.launch {
            val file = attempt { workLock.withLock { BackupSessionGate.whileStopped { block() } } }
            if (file != null) stopMarking()
            refresh(focusOn = file)
        }
    }

    private fun work(@StringRes title: Int, onDone: () -> Unit = {}, block: (FileWork) -> Unit) {
        if (workJob?.isActive == true) return
        _state.update { it.copy(work = RunningWork(title)) }
        workJob = viewModelScope.launch {
            try {
                val done = attempt {
                    val job = coroutineContext.job
                    var shown = 0L
                    val work = FileWork(active = { job.isActive }) { progress ->
                        val now = SystemClock.elapsedRealtime()
                        if (now - shown >= PROGRESS_EVERY) {
                            shown = now
                            _state.update { state -> state.copy(work = state.work?.copy(progress = progress)) }
                        }
                    }
                    workLock.withLock { BackupSessionGate.whileStopped { block(work) } }
                }
                if (done != null) {
                    onDone()
                    say(R.string.files_done)
                }
            } finally {
                _state.update { it.copy(work = null) }
                refresh()
            }
        }
    }

    /** Runs [block] away from the screen and tells the user what went wrong, if anything did. */
    private suspend fun <T : Any> attempt(block: suspend kotlinx.coroutines.CoroutineScope.() -> T): T? = try {
        withContext(Dispatchers.IO, block)
    } catch (error: CancellationException) {
        throw error
    } catch (_: DriveBackupException) {
        say(R.string.files_game_running)
        null
    } catch (error: FileProblemException) {
        Log.w(TAG, "File work failed: ${error.problem}", error)
        say(messageOf(error.problem))
        null
    } catch (error: Exception) {
        Log.w(TAG, "File work failed", error)
        say(R.string.files_failed)
        null
    }

    private fun say(@StringRes message: Int) {
        _messages.trySend(message)
    }

    private fun messageOf(problem: FileProblem): Int = when (problem) {
        FileProblem.NO_SPACE -> R.string.files_no_space
        FileProblem.INTO_ITSELF -> R.string.files_into_itself
        FileProblem.BAD_NAME -> R.string.files_bad_name
        FileProblem.NAME_TAKEN -> R.string.files_name_taken
        FileProblem.PROTECTED -> R.string.files_protected
        FileProblem.BAD_ARCHIVE -> R.string.files_bad_archive
        FileProblem.FAILED -> R.string.files_failed
    }

    private companion object {
        const val TAG = "FileManager"
        const val FOLDER = "folder"
        const val FIRST = "first"
        const val PROGRESS_EVERY = 100L

        /** One piece of work at a time, also when the screen is opened again while the last one still stops. */
        val workLock = Mutex()
    }
}
