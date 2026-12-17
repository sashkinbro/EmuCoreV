package com.sbro.emucorev.data

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class GameMenuMotionsTest {
    @Test
    fun defaultIsTheOriginalSlide() {
        val spec = GameMenuMotions.resolve(null, null)
        assertEquals(GameMenuMotionPart.FROM_SIDE, spec.enter.from)
        assertEquals(170, spec.enter.durationMs)
        assertEquals(130, spec.exit.durationMs)
        assertEquals(1f, spec.enter.distance)
    }

    @Test
    fun everyBuiltInResolvesToItself() {
        GameMenuMotions.builtIns.forEach { (key, spec) ->
            assertEquals(key, spec, GameMenuMotions.resolve(key, null))
            assertEquals(key, spec, spec.sanitized())
        }
    }

    @Test
    fun storeChoiceUsesTheSavedCopy() {
        val json = """{"enter":{"from":"bottom","distance":0.3,"durationMs":260,"easing":"spring","bounce":0.4},"exit":{"from":"none","durationMs":90}}"""
        val spec = GameMenuMotions.resolve("store:neon-pop", json)
        assertEquals(GameMenuMotionPart.FROM_BOTTOM, spec.enter.from)
        assertEquals(0.3f, spec.enter.distance)
        assertEquals(GameMenuMotionPart.EASING_SPRING, spec.enter.easing)
        assertEquals(90, spec.exit.durationMs)
    }

    @Test
    fun brokenStoreCopyFallsBackToDefault() {
        assertEquals(GameMenuMotions.resolve(null, null), GameMenuMotions.resolve("store:gone", "{oops"))
        assertEquals(GameMenuMotions.resolve(null, null), GameMenuMotions.resolve("store:gone", null))
        assertEquals(GameMenuMotions.resolve(null, null), GameMenuMotions.resolve("unknown", null))
    }

    @Test
    fun outOfRangeValuesAreClamped() {
        val spec = GameMenuMotions.parse(
            """{"enter":{"from":"sideways","distance":7,"scale":0.01,"durationMs":99999,"easing":"bogus","bounce":5},"exit":{"durationMs":-4,"scale":9}}"""
        )!!
        assertEquals(GameMenuMotionPart.FROM_SIDE, spec.enter.from)
        assertEquals(1f, spec.enter.distance)
        assertEquals(GameMenuMotionPart.MIN_SCALE, spec.enter.scale)
        assertEquals(GameMenuMotionPart.MAX_DURATION_MS, spec.enter.durationMs)
        assertEquals(GameMenuMotionPart.EASING_STANDARD, spec.enter.easing)
        assertEquals(GameMenuMotionPart.MAX_BOUNCE, spec.enter.bounce)
        assertEquals(0, spec.exit.durationMs)
        assertEquals(GameMenuMotionPart.MAX_SCALE, spec.exit.scale)
    }

    @Test
    fun hugeOrEmptyJsonIsRejected() {
        assertNull(GameMenuMotions.parse(""))
        assertNull(GameMenuMotions.parse("{" + " ".repeat(GameMenuMotions.MAX_JSON_CHARS) + "}"))
    }

    @Test
    fun encodeRoundTrips() {
        GameMenuMotions.builtIns.forEach { (_, spec) ->
            assertEquals(spec, GameMenuMotions.parse(GameMenuMotions.encode(spec)))
        }
        assertTrue(GameMenuMotions.storeId("store:abc") == "abc")
        assertNull(GameMenuMotions.storeId("store:"))
        assertNull(GameMenuMotions.storeId("slide"))
    }
}
