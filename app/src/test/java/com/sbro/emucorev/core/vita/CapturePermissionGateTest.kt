package com.sbro.emucorev.core.vita

import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class CapturePermissionGateTest {
    @Test
    fun asksOnlyOncePerSession() {
        val gate = CapturePermissionGate(CapturePermissionGate.CAMERA)
        assertTrue(gate.shouldRequest(granted = false))
        assertFalse(gate.shouldRequest(granted = false))
    }

    @Test
    fun closedPromptStaysClosedWhenTheGameOpensTheDeviceAgain() {
        val gate = CapturePermissionGate(CapturePermissionGate.CAMERA)
        assertTrue(gate.shouldRequest(granted = false))
        assertFalse(gate.shouldReopenCapture(CapturePermissionGate.CAMERA, granted = false))
        repeat(5) { assertFalse(gate.shouldRequest(granted = false)) }
    }

    @Test
    fun neverAsksWhenAlreadyGranted() {
        val gate = CapturePermissionGate(CapturePermissionGate.CAMERA)
        assertFalse(gate.shouldRequest(granted = true))
        assertTrue(gate.shouldRequest(granted = false))
    }

    @Test
    fun reopensOnlyAfterGrantOfOurRequest() {
        val gate = CapturePermissionGate(CapturePermissionGate.CAMERA)
        assertTrue(gate.shouldReopenCapture(CapturePermissionGate.CAMERA, true))
        assertFalse(gate.shouldReopenCapture(CapturePermissionGate.CAMERA, false))
        assertFalse(gate.shouldReopenCapture(CapturePermissionGate.MICROPHONE, true))
    }
}
