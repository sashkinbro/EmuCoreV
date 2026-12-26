// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import java.io.File
import java.io.RandomAccessFile
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.zip.Inflater

/**
 * Reads only the engine version out of a save state's container (footer, section index, Meta section),
 * without the native core: the native shell process never loads it. Mirrors savestate/archive.h
 * (Footer, SectionIndexEntry) and savestate.cpp read_meta; no state is ever loaded, converted or changed.
 */
internal object SaveStateHeader {
    /** Must equal kEngineVersion in savestate.h (checked by SaveStateHeaderTest). */
    const val SUPPORTED_ENGINE_VERSION = 20

    private const val FOOTER_MAGIC = 0x53564345
    private const val FORMAT_VERSION = 1
    private const val FOOTER_SIZE = 40
    private const val INDEX_ENTRY_SIZE = 40
    private const val META_SECTION_ID = 1
    private const val COMPRESSED = 1
    private const val MAX_SECTIONS = 64

    /** Engine version recorded in [file], or null when the container is not a readable save state. */
    fun engineVersion(file: File): Int? = runCatching {
        RandomAccessFile(file, "r").use { raf ->
            val size = raf.length()
            if (size < FOOTER_SIZE) return@use null
            val footer = read(raf, size - FOOTER_SIZE, FOOTER_SIZE)
            if (footer.getInt(0) != FOOTER_MAGIC || footer.getInt(4) != FORMAT_VERSION ||
                footer.getLong(24) != size) return@use null
            val count = footer.getInt(16)
            val indexOffset = footer.getLong(8)
            if (count !in 1..MAX_SECTIONS || indexOffset < 0 ||
                indexOffset + count.toLong() * INDEX_ENTRY_SIZE != size - FOOTER_SIZE) return@use null
            val index = read(raf, indexOffset, count * INDEX_ENTRY_SIZE)
            for (i in 0 until count) {
                val base = i * INDEX_ENTRY_SIZE
                if (index.getInt(base) != META_SECTION_ID) continue
                val flags = index.getInt(base + 4)
                val offset = index.getLong(base + 8)
                val stored = index.getLong(base + 16)
                if (offset < 0 || stored < 0 || offset + stored > indexOffset) return@use null
                if (flags and COMPRESSED == 0) {
                    if (stored < 4) return@use null
                    return@use read(raf, offset, 4).getInt(0)
                }
                // 16-byte prefix (raw size, stored size), then one zlib stream.
                if (stored <= 16) return@use null
                val packed = read(raf, offset + 16, minOf(stored - 16, 64L).toInt()).array()
                val inflater = Inflater()
                try {
                    inflater.setInput(packed)
                    val out = ByteArray(4)
                    var got = 0
                    while (got < 4 && !inflater.finished() && !inflater.needsInput()) {
                        got += inflater.inflate(out, got, 4 - got)
                    }
                    if (got < 4) return@use null
                    return@use ByteBuffer.wrap(out).order(ByteOrder.LITTLE_ENDIAN).getInt(0)
                } finally {
                    inflater.end()
                }
            }
            null
        }
    }.getOrNull()

    /** True when the file is a save state written by an engine version this build refuses to load. */
    fun isUnsupportedVersion(file: File): Boolean =
        engineVersion(file)?.let { it != SUPPORTED_ENGINE_VERSION } ?: false

    private fun read(raf: RandomAccessFile, offset: Long, length: Int): ByteBuffer {
        val bytes = ByteArray(length)
        raf.seek(offset)
        raf.readFully(bytes)
        return ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN)
    }
}
