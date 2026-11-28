package com.sbro.emucorev.core

import java.io.ByteArrayOutputStream
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.zip.Deflater
import org.junit.Assert.*
import org.junit.Test

class SaveStateHeaderTest {
    private fun le(size: Int) = ByteBuffer.allocate(size).order(ByteOrder.LITTLE_ENDIAN)

    private fun stateFile(engineVersion: Int, compressed: Boolean): File {
        val meta = le(8).putInt(engineVersion).putInt(0).array()
        val body = ByteArrayOutputStream()
        val flags: Int
        if (compressed) {
            val deflater = Deflater()
            deflater.setInput(meta)
            deflater.finish()
            val buf = ByteArray(64)
            val n = deflater.deflate(buf)
            deflater.end()
            body.write(le(16).putLong(meta.size.toLong()).putLong(n.toLong()).array())
            body.write(buf, 0, n)
            flags = 1
        } else {
            body.write(meta)
            flags = 0
        }
        val section = body.toByteArray()
        val index = le(40).putInt(1).putInt(flags).putLong(0).putLong(section.size.toLong())
            .putLong(meta.size.toLong()).putInt(0).putInt(0).array()
        val total = section.size + index.size + 40L
        val footer = le(40).putInt(0x53564345).putInt(1).putLong(section.size.toLong()).putInt(1).putInt(0)
            .putLong(total).putInt(0).putInt(0).array()
        return File.createTempFile("state", ".ecvs").apply {
            deleteOnExit()
            writeBytes(section + index + footer)
        }
    }

    @Test fun readsEngineVersionFromRawAndCompressedMeta() {
        assertEquals(7, SaveStateHeader.engineVersion(stateFile(7, false)))
        assertEquals(7, SaveStateHeader.engineVersion(stateFile(7, true)))
    }

    @Test fun onlyOtherEngineVersionsAreUnsupported() {
        assertTrue(SaveStateHeader.isUnsupportedVersion(stateFile(SaveStateHeader.SUPPORTED_ENGINE_VERSION - 1, true)))
        assertFalse(SaveStateHeader.isUnsupportedVersion(stateFile(SaveStateHeader.SUPPORTED_ENGINE_VERSION, true)))
    }

    @Test fun unreadableFilesAreNotFlagged() {
        val junk = File.createTempFile("junk", ".ecvs").apply { deleteOnExit(); writeBytes(ByteArray(100)) }
        assertNull(SaveStateHeader.engineVersion(junk))
        assertFalse(SaveStateHeader.isUnsupportedVersion(junk))
    }

    @Test fun supportedVersionMatchesNativeConstant() {
        val header = generateSequence(File("").absoluteFile) { it.parentFile }
            .map { File(it, "app/src/main/cpp/emucorev/include/emucorev/savestate/savestate.h") }
            .plus(File("src/main/cpp/emucorev/include/emucorev/savestate/savestate.h"))
            .firstOrNull { it.isFile }
        assertNotNull(header)
        val native = Regex("""kEngineVersion\s*=\s*(\d+)""").find(header!!.readText())!!.groupValues[1].toInt()
        assertEquals(native, SaveStateHeader.SUPPORTED_ENGINE_VERSION)
    }
}
