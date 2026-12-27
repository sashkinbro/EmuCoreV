// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common

import android.graphics.Bitmap
import android.graphics.Canvas
import android.os.Looper
import android.view.View
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.requiredSize
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.unit.dp
import org.junit.Assert.assertEquals
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Robolectric
import org.robolectric.RobolectricTestRunner
import org.robolectric.Shadows.shadowOf
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/** The art of a 3D cover has empty space around the case: the focus frame was a rectangle far larger than the game. */
@RunWith(RobolectricTestRunner::class)
@Config(manifest = Config.NONE, sdk = [35], qualifiers = "mdpi")
@GraphicsMode(GraphicsMode.Mode.NATIVE)
class ContentEdgeFrameTest {
    @Test fun theFrameLiesAtTheEdgeOfThePicture() {
        val pixel = draw(primary = Color.Yellow)
        assertEquals("the picture", Color.Green, pixel(100, 100))
        assertEquals("over it", Color.Yellow, pixel(100, 38))
        assertEquals("beside it", Color.Yellow, pixel(58, 100))
        for ((x, y) in listOf(100 to 2, 100 to 30, 2 to 100, 50 to 100, 198 to 198)) assertEquals("$x $y is empty", Color.Transparent, pixel(x, y))
    }

    @Test fun onABlueThemeTheFrameIsSeenOnTheBlueCase() =
        assertEquals(Color.White, draw(primary = Color(0xFF2F6FC4))(100, 38))

    private fun draw(primary: Color): (Int, Int) -> Color {
        val activity = Robolectric.buildActivity(ComponentActivity::class.java).setup().get()
        activity.setContent {
            MaterialTheme(colorScheme = darkColorScheme(primary = primary, onSurface = Color.White)) {
                Box(Modifier.requiredSize(200.dp).contentEdgeFrame(3.dp).drawBehind { drawRect(Color.Green, Offset(60f, 40f), Size(80f, 120f)) })
            }
        }
        shadowOf(Looper.getMainLooper()).idle()
        val view = activity.window.decorView.findViewById<View>(android.R.id.content)
        view.measure(View.MeasureSpec.makeMeasureSpec(200, View.MeasureSpec.EXACTLY), View.MeasureSpec.makeMeasureSpec(200, View.MeasureSpec.EXACTLY))
        view.layout(0, 0, 200, 200)
        val bitmap = Bitmap.createBitmap(200, 200, Bitmap.Config.ARGB_8888)
        view.draw(Canvas(bitmap))
        return { x, y -> Color(bitmap.getPixel(x, y)) }
    }
}
