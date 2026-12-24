/*
 * EmuCoreV project
 * Copyright (C) 2026 EmuCoreV team
 */

package com.sbro.emucorev.core

import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [29], manifest = Config.NONE)
class DriverStartGuardTest {
    private val guard = DriverStartGuard(RuntimeEnvironment.getApplication())

    @Test fun twoStartsThatNeverLivedRefuseTheDriverOnce() {
        guard.begin("turnip")
        assertFalse(guard.failed("turnip"))
        guard.begin("turnip")
        assertTrue(guard.failed("turnip"))
        assertFalse(guard.failed("other"))
        guard.refused("turnip")
        assertFalse("the next launch tries it again", guard.failed("turnip"))
        guard.begin("turnip")
        assertTrue(guard.failed("turnip"))
    }

    @Test fun aStartThatLivedForgetsTheEarlierOnes() {
        guard.begin("turnip")
        guard.survived("turnip")
        guard.begin("turnip")
        assertFalse(guard.failed("turnip"))
    }

    @Test fun theSystemDriverIsNeverCounted() {
        repeat(5) { guard.begin("") }
        assertFalse(guard.failed(""))
    }
}
