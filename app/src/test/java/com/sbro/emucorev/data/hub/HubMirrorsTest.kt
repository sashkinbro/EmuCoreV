package com.sbro.emucorev.data.hub

import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class HubMirrorsTest {
    @After fun reset() = HubMirrors.resetForTest()

    private val commit = "0123456789abcdef0123456789abcdef01234567"
    private val pinned = "https://raw.githubusercontent.com/sashkinbro/EmuCoreX-News-Media-Hub/$commit/catalog/v1/manifest.json"
    private val channel = "https://raw.githubusercontent.com/sashkinbro/EmuCoreX-News-Media-Hub/refs/heads/main/channels/stable-v1.json"

    @Test fun canonicalIsUnchanged() {
        assertEquals(pinned, HubMirrors.rewrite(pinned, 0))
    }

    @Test fun pinnedCommitMapsToEveryMirror() {
        assertEquals(
            "https://cdn.jsdelivr.net/gh/sashkinbro/EmuCoreX-News-Media-Hub@$commit/catalog/v1/manifest.json",
            HubMirrors.rewrite(pinned, 1)
        )
        assertEquals(
            "https://cdn.statically.io/gh/sashkinbro/EmuCoreX-News-Media-Hub/$commit/catalog/v1/manifest.json",
            HubMirrors.rewrite(pinned, 2)
        )
    }

    @Test fun branchRefUsesBranchName() {
        assertEquals(
            "https://cdn.jsdelivr.net/gh/sashkinbro/EmuCoreX-News-Media-Hub@main/channels/stable-v1.json",
            HubMirrors.rewrite(channel, 1)
        )
        assertEquals(
            "https://cdn.statically.io/gh/sashkinbro/EmuCoreX-News-Media-Hub/main/channels/stable-v1.json",
            HubMirrors.rewrite(channel, 2)
        )
    }

    @Test fun foreignOrMalformedUrlsAreNotMirrored() {
        assertNull(HubMirrors.rewrite("https://example.com/a/b/c/d.json", 1))
        assertNull(HubMirrors.rewrite("http://raw.githubusercontent.com/a/b/c/d.json", 1))
        assertNull(HubMirrors.rewrite("https://raw.githubusercontent.com/a/b/c", 1))
        assertNull(HubMirrors.rewrite("https://raw.githubusercontent.com/a/b/c/d.json?x=1", 2))
        assertNull(HubMirrors.rewrite(pinned, 3))
    }

    @Test fun workingMirrorIsTriedFirstThenExpires() {
        assertEquals(listOf(0, 1, 2), HubMirrors.order(now = 1_000L))
        HubMirrors.markWorking(1, now = 1_000L)
        assertEquals(listOf(1, 0, 2), HubMirrors.order(now = 2_000L))
        val afterTtl = 1_000L + 6L * 60L * 60L * 1000L + 1L
        assertEquals("GitHub is retried after the preference expires", listOf(0, 1, 2), HubMirrors.order(now = afterTtl))
    }
}
