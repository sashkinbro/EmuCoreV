// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder

data class VitaSfoData(
    val titleId: String? = null,
    val title: String? = null,
    val version: String? = null,
    val category: String? = null,
    val contentId: String? = null,
    val saveDataId: String? = null
)

object VitaSfoParser {
    fun parse(file: File): VitaSfoData {
        if (!file.exists() || !file.isFile) return VitaSfoData()
        val bytes = runCatching { file.readBytes() }.getOrElse { return VitaSfoData() }
        return parse(bytes)
    }

    fun parse(bytes: ByteArray): VitaSfoData {
        val values = fields(bytes)
        if (values.isEmpty()) return VitaSfoData()

        return VitaSfoData(
            titleId = values["TITLE_ID"],
            title = values["TITLE"],
            version = values["APP_VER"],
            category = values["CATEGORY"],
            contentId = values["CONTENT_ID"],
            saveDataId = values["INSTALL_DIR_SAVEDATA"] ?: values["TITLE_ID"]
        )
    }

    /** Every non-empty param.sfo entry; int32 entries (format 0x0404) as decimal text. */
    fun fields(file: File): Map<String, String> {
        if (!file.isFile) return emptyMap()
        return fields(runCatching { file.readBytes() }.getOrElse { return emptyMap() })
    }

    fun fields(bytes: ByteArray): Map<String, String> {
        if (bytes.size < 20) return emptyMap()

        val buffer = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN)
        if (buffer.int != 0x46535000) return emptyMap()

        buffer.short
        buffer.short
        val keyTableStart = buffer.int
        val dataTableStart = buffer.int
        val entryCount = buffer.int
        val values = mutableMapOf<String, String>()

        repeat(entryCount) {
            if (buffer.remaining() < 16) return@repeat
            val keyOffset = buffer.short.toInt() and 0xFFFF
            val format = buffer.short.toInt() and 0xFFFF
            val valueLength = buffer.int
            buffer.int
            val dataOffset = buffer.int
            val key = readCString(bytes, keyTableStart + keyOffset)
            val valueStart = dataTableStart + dataOffset
            if (valueStart !in bytes.indices) return@repeat
            val valueEnd = (valueStart + valueLength).coerceAtMost(bytes.size)
            val value = if (format == 0x0404 && valueEnd - valueStart >= 4) {
                ByteBuffer.wrap(bytes, valueStart, 4).order(ByteOrder.LITTLE_ENDIAN).int.toString()
            } else {
                bytes.copyOfRange(valueStart, valueEnd).decodeToString()
                    .replace("\u0000", "")
                    .trim()
            }
            if (key.isNotBlank() && value.isNotBlank()) {
                values[key] = value
            }
        }
        return values
    }

    private fun readCString(bytes: ByteArray, start: Int): String {
        if (start !in bytes.indices) return ""
        var end = start
        while (end < bytes.size && bytes[end].toInt() != 0) {
            end++
        }
        return bytes.copyOfRange(start, end).decodeToString()
    }
}
