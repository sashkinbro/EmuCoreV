// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.nativeui

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File
import java.security.MessageDigest

/** EmuCoreV's own applications of the PS Vita mode: their pictures are copied into a pack that is built once. */
class OwnSystemAppsTest {
    private val root = File("../native-ui/shell/src/main/assets/system-apps")

    /** Without a new revision the pack of an updated app stays the old one, and the new application has no bubble. */
    @Test fun aChangedPictureHasANewRevision() {
        val digest = MessageDigest.getInstance("SHA-256")
        root.walkTopDown().filter(File::isFile).map { it.relativeTo(root).invariantSeparatorsPath to it }.sortedBy { it.first }.forEach { (path, file) ->
            digest.update(path.toByteArray())
            val bytes = file.readBytes()
            digest.update(if (path.endsWith(".xml")) bytes.filter { it != '\r'.code.toByte() }.toByteArray() else bytes)
        }
        assertEquals(digest.digest().joinToString("") { "%02x".format(it) }.take(8), FirmwarePack.OWN_SYSTEM_APPS_REVISION)
    }

    @Test fun everyApplicationHasAllItsPictures() {
        val apps = root.listFiles().orEmpty().filter(File::isDirectory)
        assertEquals(listOf("ECVS00001", "ECVS00002", "ECVS00003"), apps.map { it.name }.sorted())
        apps.forEach { app ->
            listOf("icon0.png", "app-bg.png", "livearea/contents/bg0.png", "livearea/contents/default_gate.png", "livearea/contents/template.xml")
                .forEach { assertTrue("${app.name}/$it", File(app, it).length() > 0) }
        }
    }
}
