// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.data.files

import android.content.ContentResolver
import android.net.Uri
import android.provider.DocumentsContract
import android.provider.DocumentsContract.Document
import android.provider.OpenableColumns
import java.io.File
import java.io.IOException

/** Files between the app's folders and the rest of the device, through what the user chose in the system picker. */
class AppFileTransfer(private val resolver: ContentResolver, private val store: AppFileStore) {

    private class Source(val uri: Uri, val name: String, val size: Long, val children: List<Source>? = null) {
        fun total(): Long = children?.sumOf { it.total() } ?: size.coerceAtLeast(0)
    }

    fun fileNames(uris: List<Uri>): List<String> = uris.map { describe(it).name }

    fun folderName(tree: Uri): String = describe(rootOf(tree)).name

    fun addFiles(uris: List<Uri>, folder: File, conflict: FileConflict, work: FileWork) =
        receive(uris.map(::describe), folder, conflict, work)

    fun addFolder(tree: Uri, folder: File, conflict: FileConflict, work: FileWork) {
        val root = describe(rootOf(tree))
        val id = DocumentsContract.getTreeDocumentId(tree)
        receive(listOf(Source(root.uri, root.name, 0, children(tree, id, work))), folder, conflict, work)
    }

    /** Writes [file] into the document the user has just made for it. */
    fun saveFile(file: File, target: Uri, work: FileWork) {
        if (!store.contains(file)) throw FileProblemException(FileProblem.PROTECTED)
        work.total = file.length()
        send(file, target, work)
    }

    /** Copies [files] into the folder the user chose. Files that are already there keep their names and content. */
    fun saveInto(files: List<File>, tree: Uri, work: FileWork) {
        if (!files.all(store::contains)) throw FileProblemException(FileProblem.PROTECTED)
        work.total = files.sumOf(store::sizeOf)
        files.forEach { saveTree(it, rootOf(tree), work) }
    }

    private fun saveTree(file: File, parent: Uri, work: FileWork) {
        work.step(file.name)
        val type = if (file.isDirectory) Document.MIME_TYPE_DIR else BINARY
        val target = DocumentsContract.createDocument(resolver, parent, type, file.name)
            ?: throw IOException("Unable to create a document")
        if (file.isDirectory) {
            store.list(file).forEach { saveTree(it.file, target, work) }
        } else {
            send(file, target, work)
        }
    }

    private fun send(file: File, target: Uri, work: FileWork) {
        try {
            val output = resolver.openOutputStream(target, "wt") ?: throw IOException("Unable to write the document")
            output.use { out -> file.inputStream().use { AppFileStore.pump(it, out, file.name, work) } }
        } catch (error: Exception) {
            // Half a file is worse than none.
            runCatching { DocumentsContract.deleteDocument(resolver, target) }
            throw error
        }
    }

    private fun receive(sources: List<Source>, folder: File, conflict: FileConflict, work: FileWork) {
        work.total = sources.sumOf { it.total() }
        store.receive(folder, conflict, work.total) { staging -> sources.forEach { fetch(it, staging, work) } }
    }

    private fun fetch(source: Source, folder: File, work: FileWork) {
        val target = AppFileStore.freeName(File(folder, source.name))
        val children = source.children
        if (children != null) {
            if (!target.mkdirs()) throw IOException("Unable to create a folder")
            children.forEach { fetch(it, target, work) }
        } else {
            val input = resolver.openInputStream(source.uri) ?: throw IOException("Unable to read the document")
            input.use { store.write(it, target, work) }
        }
    }

    private fun rootOf(tree: Uri): Uri =
        DocumentsContract.buildDocumentUriUsingTree(tree, DocumentsContract.getTreeDocumentId(tree))

    private fun describe(uri: Uri): Source {
        var name: String? = null
        var size = 0L
        resolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE), null, null, null)?.use { cursor ->
            if (cursor.moveToFirst()) {
                name = cursor.getString(0)
                size = if (cursor.isNull(1)) 0 else cursor.getLong(1)
            }
        }
        return Source(uri, AppFileStore.usableName(name ?: uri.lastPathSegment.orEmpty().substringAfterLast('/')), size)
    }

    private fun children(tree: Uri, parentId: String, work: FileWork): List<Source> {
        val found = mutableListOf<Source>()
        val folders = mutableListOf<Pair<String, String>>()
        val query = DocumentsContract.buildChildDocumentsUriUsingTree(tree, parentId)
        val cursor = resolver.query(query, COLUMNS, null, null, null) ?: throw IOException("Unable to read the folder")
        cursor.use {
            while (it.moveToNext()) {
                val id = it.getString(0)
                val name = AppFileStore.usableName(it.getString(1) ?: id)
                work.step(name)
                if (it.getString(2) == Document.MIME_TYPE_DIR) {
                    folders += id to name
                } else {
                    found += Source(DocumentsContract.buildDocumentUriUsingTree(tree, id), name, if (it.isNull(3)) 0 else it.getLong(3))
                }
            }
        }
        folders.mapTo(found) { (id, name) ->
            Source(DocumentsContract.buildDocumentUriUsingTree(tree, id), name, 0, children(tree, id, work))
        }
        return found
    }

    private companion object {
        /** With any other type Android may add an ending of its own to the name. */
        const val BINARY = "application/octet-stream"
        val COLUMNS = arrayOf(
            Document.COLUMN_DOCUMENT_ID, Document.COLUMN_DISPLAY_NAME, Document.COLUMN_MIME_TYPE, Document.COLUMN_SIZE
        )
    }
}
