// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.data.drive

import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class DriveBackupAllowedTest {
    /** The names the backup itself gives (category/user/folder/...): saves and trophies were left out without a word. */
    @Test
    fun savesAndTrophiesOfEveryUserAreTaken() {
        assertTrue(DriveBackupArchive.allowed("save-data/00/savedata/PCSE00120/SDSLOT.dat"))
        assertTrue(DriveBackupArchive.allowed("save-data/01/savedata/PCSE00120/data/deep/file.bin"))
        assertTrue(DriveBackupArchive.allowed("trophies/00/trophy/data/NPWR00001_00/TROPUSR.DAT"))
    }

    @Test
    fun nothingLeavesItsPlace() {
        listOf(
            "save-data/00/savedata", "save-data/00/other/x", "save-data/0-0/savedata/x", "save-data/00/trophy/x",
            "save-data/00/savedata/../../../app/x", "save-data/00/savedata//x", "save-data/00/savedata/a:b",
            "trophies/00/savedata/x", "trophies/00/trophy", "app/PCSE00120/eboot.bin", "save-data", ""
        ).forEach { assertFalse(it, DriveBackupArchive.allowed(it)) }
    }
}
