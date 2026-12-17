package com.sbro.emucorev.data.theme

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class ThemeShaderSpecTest {
    private val code = "uniform float iTime; half4 main(float2 p) { return half4(1); }"

    @Test
    fun shaderAndFitAreReadFromThemeJson() {
        val spec = ThemePackageSpec.decode(
            """
            {"formatVersion":1,"id":"live","version":2,"name":{"en":"Live"},
             "colors":{"primary":"#E53935","onPrimary":"#FFFFFF","secondary":"#1E88E5","onSecondary":"#FFFFFF",
               "tertiary":"#FDD835","onTertiary":"#000000","background":"#F4F8FF","onBackground":"#1A1C1E",
               "surface":"#FFFFFF","onSurface":"#1A1C1E","surfaceVariant":"#E3E7EE","onSurfaceVariant":"#44474E",
               "outline":"#74777F","error":"#BA1A1A","onError":"#FFFFFF"},
             "background":{"dim":0.4,"fit":"stretch","shader":{"code":"$code","speed":0.5,"fps":24}}}
            """.trimIndent()
        )
        val style = spec.toStyleSpec()
        assertTrue(style.backgroundStretch)
        val shader = style.liveShader
        assertNotNull(shader)
        shader!!
        assertEquals(code, shader.code)
        assertEquals(0.5f, shader.speed)
        assertEquals(24, shader.fps)
        assertEquals(0.5f, shader.resolution)
    }

    @Test
    fun valuesAreClampedAndEmptyCodeIsIgnored() {
        val live = ThemePackageSpec.ShaderSpec(code = code, speed = 9f, intensity = -1f, fps = 240, resolution = 0f).toLiveShader()!!
        assertEquals(3f, live.speed)
        assertEquals(0f, live.intensity)
        assertEquals(60, live.fps)
        assertEquals(0.25f, live.resolution)
        assertNull(ThemePackageSpec.ShaderSpec(code = "   ").toLiveShader())
        assertNull(ThemePackageSpec.ShaderSpec(code = "x".repeat(LiveShader.MAX_CODE_LENGTH + 1)).toLiveShader())
    }

    @Test
    fun themesWithoutShaderKeepCropAndNoShader() {
        val style = ThemeStyleSpec()
        assertFalse(style.backgroundStretch)
        assertNull(style.liveShader)
        assertNull(ThemePackageSpec.BackgroundSpec().shader)
        assertEquals("crop", ThemePackageSpec.BackgroundSpec().fit)
    }
}
