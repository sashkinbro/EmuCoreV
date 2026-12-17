package com.sbro.emucorev.ui.common

import com.sbro.emucorev.R
import com.sbro.emucorev.core.GameFrameRateMode
import com.sbro.emucorev.core.GameFrameRateOutcome
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class GameFrameRateUiTest {
    @Test fun modesMapToTheFrameRateTheCoreExpects() {
        assertEquals(0, GameFrameRateUi.fps(GameFrameRateMode.DEFAULT))
        assertEquals(30, GameFrameRateUi.fps(GameFrameRateMode.FPS_30))
        assertEquals(60, GameFrameRateUi.fps(GameFrameRateMode.FPS_60))
    }

    @Test fun liveResultCodesMapToOutcomes() {
        assertEquals(GameFrameRateOutcome.PATCH, GameFrameRateUi.outcomeOfLiveResult(1))
        assertEquals(GameFrameRateOutcome.HACK, GameFrameRateUi.outcomeOfLiveResult(2))
        assertEquals(GameFrameRateOutcome.LIMIT, GameFrameRateUi.outcomeOfLiveResult(3))
        assertNull(GameFrameRateUi.outcomeOfLiveResult(0))
        assertNull(GameFrameRateUi.outcomeOfLiveResult(-1))
        assertNull(GameFrameRateUi.outcomeOfLiveResult(7))
    }

    @Test fun outcomesHaveTheirOwnText() {
        assertEquals(R.string.game_frame_rate_result_patch, GameFrameRateUi.outcomeText(GameFrameRateOutcome.PATCH))
        assertEquals(R.string.game_frame_rate_result_hack, GameFrameRateUi.outcomeText(GameFrameRateOutcome.HACK))
        assertEquals(R.string.game_frame_rate_result_limit, GameFrameRateUi.outcomeText(GameFrameRateOutcome.LIMIT))
    }

    @Test fun theGamesOwnRateShowsNoOutcome() {
        assertNull(GameFrameRateUi.visibleOutcome(GameFrameRateMode.DEFAULT, GameFrameRateOutcome.HACK))
        assertEquals(GameFrameRateOutcome.HACK, GameFrameRateUi.visibleOutcome(GameFrameRateMode.FPS_60, GameFrameRateOutcome.HACK))
    }

    @Test fun thePatchListIsFetchedOnlyForAFixedRateWhenMissing() {
        assertTrue(GameFrameRateUi.needsPatchlist(GameFrameRateMode.FPS_60, hasPatchlist = false))
        assertTrue(GameFrameRateUi.needsPatchlist(GameFrameRateMode.FPS_30, hasPatchlist = false))
        assertFalse(GameFrameRateUi.needsPatchlist(GameFrameRateMode.FPS_60, hasPatchlist = true))
        assertFalse(GameFrameRateUi.needsPatchlist(GameFrameRateMode.DEFAULT, hasPatchlist = false))
    }
}
