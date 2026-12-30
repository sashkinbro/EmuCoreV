// SPDX-FileCopyrightText: 2026 EmuCoreV team
// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, write to the Free Software Foundation, Inc.,
// 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

package com.sbro.emucorev.core.downloads

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/** A game installed through the guest's downloader (PKGj) is followed by its update, as on the console. */
class GuestGamePatchesTest {
    private val host = "http://gs.ww.np.dl.playstation.net/ppkg/np"

    // the lists as the server gives them (30 Dec 2026), shortened: one plain update; a chain that ends in a whole one
    private val single = """<?xml version='1.0' encoding='UTF-8'?>
<titlepatch status="alive" titleid="PCSA00060"><tag name="PCSA00060_T1" signoff="true"><package version="01.02" size="2659456" sha1sum="7C4B92CE" url="$host/PCSA00060/T1/a/UP9000-PCSA00060_00-TREASUREPARKUS01-A0102-V0100-fb93-PE.pkg" psp2_system_ver="25231360" content_id="UP9000-PCSA00060_00-TREASUREPARKUS01"><paramsfo><title>Treasure Park</title><title_02>Espace aux trésors</title_02></paramsfo><changeinfo url="$host/changeinfo.xml"/></package></tag></titlepatch>"""

    private val chain = """<?xml version='1.0' encoding='UTF-8'?>
<titlepatch status="alive" titleid="PCSF00570"><tag name="PCSF00570_T6" signoff="true"><package version="01.01" size="321807584" url="$host/A0101-PE.pkg" type="cumulative"/><package version="01.06" size="77285616" url="$host/A0106-SP-PE.pkg" type="incremental"/><package version="01.07" size="41261952" url="$host/A0107-SP-PE.pkg" type="incremental"><hybrid_package size="329550880" url="$host/A0107-V0100-f26b-PE.pkg"/><paramsfo><title>Borderlands™ 2</title></paramsfo></package></tag></titlepatch>"""

    private fun game(phase: GuestTransferPhase = GuestTransferPhase.INSTALLING, type: Int = GuestTransferLogic.BGDL_TYPE_GAME) = GuestTransferRecord(
        key = "7", url = "http://ares.dl.playstation.net/cdn/a.pkg", filePath = "/d/a.pkg", dmId = 7, titleId = "PCSA00060",
        contentId = "UP9000-PCSA00060_00-TREASUREPARKUS01", title = "Treasure Park", phase = phase.name, bgdlId = 1, bgdlType = type,
    )

    @Test
    fun theAddressOfTheListIsTheConsolesOwn() {
        assertEquals(
            "http://gs-sec.ww.np.dl.playstation.net/pl/np/PCSA00107/548836487ad4adfd77e4cfebcdf495fd1fa7f1e5a58f176abc453a74e3df3146/PCSA00107-ver.xml",
            GamePatchIndex.url("PCSA00107"),
        )
        assertNull(GamePatchIndex.url("../PCSA0010"))
        assertNull(GamePatchIndex.url(""))
    }

    @Test
    fun theNewestUpdateIsTakenWhole() {
        val patch = GamePatchIndex.newest(single, "PCSA00060")!!
        assertEquals("01.02", patch.version)
        assertEquals(2659456L, patch.size)
        assertEquals("Treasure Park", patch.title)
        assertTrue(patch.url.endsWith("fb93-PE.pkg"))

        // the last step alone holds empty files in the place of the unchanged ones: never that one
        val whole = GamePatchIndex.newest(chain, "PCSF00570")!!
        assertEquals("01.07", whole.version)
        assertEquals("$host/A0107-V0100-f26b-PE.pkg", whole.url)
        assertEquals(329550880L, whole.size)
        assertNull(GamePatchIndex.newest(chain.replace(Regex("<hybrid_package[^>]*/>"), ""), "PCSF00570"))
    }

    @Test
    fun aListThatIsNotThisGamesIsNotUsed() {
        assertNull(GamePatchIndex.newest("", "PCSA00060"))
        assertNull(GamePatchIndex.newest("<html>login</html>", "PCSA00060"))
        assertNull(GamePatchIndex.newest(single.dropLast(20), "PCSA00060"))
        assertNull(GamePatchIndex.newest(single, "PCSA00107"))
        assertNull(GamePatchIndex.newest(single.replace("gs.ww.np.dl.playstation.net", "playstation.net.example.com"), "PCSA00060"))
        assertNull(GamePatchIndex.newest(single.replace("url=\"http:", "url=\"file:"), "PCSA00060"))
    }

    @Test
    fun versionsAreComparedAsNumbers() {
        assertTrue(GamePatchIndex.compareVersions("01.10", "01.02") > 0)
        assertTrue(GamePatchIndex.compareVersions("01.02", "01.10") < 0)
        assertEquals(0, GamePatchIndex.compareVersions("1.2", "01.02"))
        assertTrue(GamePatchIndex.compareVersions("01.00", "") > 0)
    }

    @Test
    fun onlyAnInstalledGameIsFollowedByTheQuestion() {
        val installed = GuestTransferLogic.installedRecord(game(), 1_000)
        assertEquals(GuestTransferPhase.INSTALLED, installed.phaseValue)
        assertTrue(GuestTransferLogic.isPatchCheckDue(installed, 1_000))
        assertFalse(GuestTransferLogic.isPatchCheckDue(game(), 1_000))
        for (type in listOf(GuestTransferLogic.BGDL_TYPE_ADDON, GuestTransferLogic.BGDL_TYPE_THEME, GuestTransferLogic.TYPE_GAME_PATCH)) {
            assertFalse(GuestTransferLogic.isPatchCheckDue(GuestTransferLogic.installedRecord(game(type = type), 1_000), 1_000))
        }
        // no answer: asked again later, not at once
        val failed = GuestTransferLogic.failedPatchCheck(installed, answered = false, 2_000)
        assertFalse(GuestTransferLogic.isPatchCheckDue(failed, 3_000))
        assertTrue(GuestTransferLogic.isPatchCheckDue(failed, 200_000))
        // a server that refuses is given up; a network that is away for hours does not lose the update, it is asked more rarely
        var refused = installed
        var offline = installed
        repeat(20) {
            refused = GuestTransferLogic.failedPatchCheck(refused, answered = true, 2_000)
            offline = GuestTransferLogic.failedPatchCheck(offline, answered = false, 2_000)
        }
        assertEquals(0, refused.patchChecksLeft)
        assertFalse(GuestTransferLogic.isPatchCheckDue(refused, 100_000_000))
        assertFalse(GuestTransferLogic.isPatchCheckDue(offline, 200_000))
        assertTrue(GuestTransferLogic.isPatchCheckDue(offline, 700_000))
        // and the question survives a restart of the application
        assertEquals(listOf(failed), GuestTransferLogic.decode(GuestTransferLogic.encode(listOf(failed))))
    }

    @Test
    fun theUpdateIsATaskOfItsOwnAndWaitsForTheGameToClose() {
        val patch = GamePatchIndex.newest(single, "PCSA00060")!!
        val task = GuestTransferLogic.patchRecord(game(GuestTransferPhase.INSTALLED), patch, 8, "/d/p.pkg", 5_000)
        assertEquals("Treasure Park (01.02)", task.title)
        assertTrue(task.isSystemTask)
        assertTrue(GuestTransferLogic.isInstallableType(task.bgdlType))

        val rows = mapOf(8L to DownloadRow(GuestTransferLogic.STATUS_SUCCESSFUL, 10, 10, 0))
        fun pending(running: String) = GuestTransferLogic.pendingInstalls(listOf(task), rows, running) { true }.map { it.key }
        assertEquals(listOf("8"), pending(""))
        assertEquals(listOf("8"), pending("PKGJ00000"))
        assertEquals(emptyList<String>(), pending("PCSA00060"))
    }
}
