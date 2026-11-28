package com.sbro.emucorev.ui.emulation

import com.sbro.emucorev.core.SaveStateResult
import org.junit.Assert.assertEquals
import org.junit.Test

class SaveStateFailureTest {
    @Test
    fun nativeStatusMapsToItsCategory() {
        assertEquals(SaveStateFailure.NoSpace, saveStateFailureReason(SaveStateResult.STATUS_NO_SPACE))
        assertEquals(SaveStateFailure.Storage, saveStateFailureReason(SaveStateResult.STATUS_IO_ERROR))
        assertEquals(SaveStateFailure.Internal, saveStateFailureReason(SaveStateResult.STATUS_INTERNAL_ERROR))
        assertEquals(SaveStateFailure.NotRunning, saveStateFailureReason(SaveStateResult.STATUS_NOT_RUNNING))
        assertEquals(SaveStateFailure.Other, saveStateFailureReason("something-new"))
    }
}
