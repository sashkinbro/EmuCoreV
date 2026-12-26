// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.tv

import android.content.Context
import android.database.Cursor
import android.database.MatrixCursor
import android.net.Uri
import android.os.Binder
import android.os.CancellationSignal
import android.os.ParcelFileDescriptor
import android.os.Process
import android.provider.DocumentsContract
import android.provider.DocumentsContract.Document
import android.provider.DocumentsContract.Root
import android.provider.DocumentsProvider
import android.webkit.MimeTypeMap
import java.io.File
import java.io.FileNotFoundException

/**
 * Hands the files chosen in the TV file browser to the rest of the app as ordinary document URIs, so every
 * screen that works with the system picker works with the browser unchanged. A document's id is its path,
 * which is also what the game core resolves a chosen game to.
 *
 * Only the app itself may use it: the manifest asks for the system's own permission and every call checks the
 * caller. It has no DOCUMENTS_PROVIDER filter, so no system picker, on a phone or elsewhere, ever lists it.
 */
class TvFilesProvider : DocumentsProvider() {

    override fun onCreate(): Boolean = true

    override fun queryRoots(projection: Array<out String>?): Cursor =
        MatrixCursor(projection ?: arrayOf(Root.COLUMN_ROOT_ID))

    override fun queryDocument(documentId: String, projection: Array<out String>?): Cursor {
        checkCaller()
        return MatrixCursor(projection ?: COLUMNS).also { addRow(it, existing(documentId)) }
    }

    override fun queryChildDocuments(parentDocumentId: String, projection: Array<out String>?, sortOrder: String?): Cursor {
        checkCaller()
        val cursor = MatrixCursor(projection ?: COLUMNS)
        existing(parentDocumentId).listFiles().orEmpty()
            .filterNot { it.name.endsWith(TvTransferStore.PART_SUFFIX) }
            .forEach { addRow(cursor, it) }
        return cursor
    }

    override fun openDocument(documentId: String, mode: String, signal: CancellationSignal?): ParcelFileDescriptor {
        checkCaller()
        return ParcelFileDescriptor.open(existing(documentId), ParcelFileDescriptor.parseMode(mode))
    }

    override fun createDocument(parentDocumentId: String, mimeType: String, displayName: String): String {
        checkCaller()
        val name = TvTransferStore.cleanName(displayName) ?: throw FileNotFoundException("Unusable name")
        val file = TvTransferStore.freeName(existing(parentDocumentId), name)
        val created = if (mimeType == Document.MIME_TYPE_DIR) file.mkdir() else file.createNewFile()
        if (!created) throw FileNotFoundException("Unable to create ${file.name}")
        return file.absolutePath
    }

    override fun deleteDocument(documentId: String) {
        checkCaller()
        if (!existing(documentId).deleteRecursively()) throw FileNotFoundException("Unable to delete the document")
    }

    override fun getDocumentType(documentId: String): String {
        checkCaller()
        return mimeType(existing(documentId))
    }

    override fun isChildDocument(parentDocumentId: String, documentId: String): Boolean {
        val parent = File(parentDocumentId).canonicalFile
        return File(documentId).canonicalFile.startsWith(parent)
    }

    private fun checkCaller() {
        if (Binder.getCallingUid() != Process.myUid()) throw SecurityException("Only for the app itself")
    }

    private fun existing(documentId: String): File =
        File(documentId).takeIf { it.exists() } ?: throw FileNotFoundException("No such document")

    private fun addRow(cursor: MatrixCursor, file: File) {
        val directory = file.isDirectory
        val row = cursor.newRow()
        cursor.columnNames.forEach { column ->
            when (column) {
                Document.COLUMN_DOCUMENT_ID -> row.add(column, file.absolutePath)
                Document.COLUMN_DISPLAY_NAME -> row.add(column, file.name)
                Document.COLUMN_MIME_TYPE -> row.add(column, mimeType(file))
                Document.COLUMN_SIZE -> row.add(column, if (directory) null else file.length())
                Document.COLUMN_LAST_MODIFIED -> row.add(column, file.lastModified())
                Document.COLUMN_FLAGS -> row.add(
                    column,
                    when {
                        !file.canWrite() -> 0
                        directory -> Document.FLAG_DIR_SUPPORTS_CREATE or Document.FLAG_SUPPORTS_DELETE
                        else -> Document.FLAG_SUPPORTS_WRITE or Document.FLAG_SUPPORTS_DELETE
                    }
                )
            }
        }
    }

    companion object {
        private val COLUMNS = arrayOf(
            Document.COLUMN_DOCUMENT_ID, Document.COLUMN_DISPLAY_NAME, Document.COLUMN_MIME_TYPE,
            Document.COLUMN_SIZE, Document.COLUMN_LAST_MODIFIED, Document.COLUMN_FLAGS
        )

        fun authority(context: Context) = "${context.packageName}.tvfiles"

        fun fileUri(context: Context, file: File): Uri =
            DocumentsContract.buildDocumentUri(authority(context), file.absolutePath)

        fun folderUri(context: Context, folder: File): Uri =
            DocumentsContract.buildTreeDocumentUri(authority(context), folder.absolutePath)

        fun mimeType(file: File): String = when {
            file.isDirectory -> Document.MIME_TYPE_DIR
            else -> MimeTypeMap.getSingleton().getMimeTypeFromExtension(file.extension.lowercase())
                ?: "application/octet-stream"
        }
    }
}
