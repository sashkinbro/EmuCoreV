package com.sbro.emucorev.data.theme

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class LiveBackgroundSpecTest {
    @Test
    fun knownTypesMapWithTheirValues() {
        val live = ThemePackageSpec.MotionSpec(type = "synth-grid", speed = 1.5f, density = 0.4f, intensity = 0.9f).toLiveBackground()
        assertEquals(LiveBackground(LiveBackgroundType.SYNTHGRID, 1.5f, 0.4f, 0.9f), live)
        assertEquals(LiveBackgroundType.CODERAIN, ThemePackageSpec.MotionSpec(type = "code_rain").toLiveBackground()?.type)
    }

    @Test
    fun noneAndUnknownTypesGiveNoBackground() {
        assertNull(ThemePackageSpec.MotionSpec().toLiveBackground())
        assertNull(ThemePackageSpec.MotionSpec(type = "volcano").toLiveBackground())
    }

    @Test
    fun valuesAreClamped() {
        val live = ThemePackageSpec.MotionSpec(type = "rain", speed = 99f, density = -1f, intensity = Float.NaN).toLiveBackground()!!
        assertEquals(3f, live.speed)
        assertEquals(0f, live.density)
        assertEquals(0.6f, live.intensity)
    }

    @Test
    fun packagesWithoutMotionKeepNoLiveBackground() {
        assertNull(ThemePackageSpec.BackgroundSpec().motion)
        assertNull(ThemeStyleSpec().liveBackground)
    }
}
