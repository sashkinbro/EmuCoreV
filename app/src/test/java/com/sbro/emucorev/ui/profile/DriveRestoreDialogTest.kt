// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.profile

import android.app.Application
import android.os.Looper
import android.view.View
import android.view.ViewGroup
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.node.RootForTest
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.semantics.SemanticsNode
import androidx.compose.ui.semantics.SemanticsProperties
import androidx.compose.ui.semantics.getOrNull
import com.sbro.emucorev.R
import com.sbro.emucorev.data.drive.DriveBackupArchive
import com.sbro.emucorev.data.drive.DriveBackupEntry
import com.sbro.emucorev.ui.common.fadingVerticalScroll
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Robolectric
import org.robolectric.RobolectricTestRunner
import org.robolectric.Shadows.shadowOf
import org.robolectric.annotation.Config
import org.robolectric.shadows.ShadowDialog

/** The window that asks what to restore closed the app: it scrolled inside a dialog that scrolls by itself. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], application = Application::class)
class DriveRestoreDialogTest {
    private fun show(content: @Composable () -> Unit): ComponentActivity {
        val activity = Robolectric.buildActivity(ComponentActivity::class.java).setup().get()
        activity.setContent { MaterialTheme { content() } }
        shadowOf(Looper.getMainLooper()).idle()
        return activity
    }

    private fun nodes(view: View): List<SemanticsNode> = when (view) {
        is RootForTest -> view.semanticsOwner.unmergedRootSemanticsNode.let(::withChildren)
        is ViewGroup -> (0 until view.childCount).flatMap { nodes(view.getChildAt(it)) }
        else -> emptyList()
    }

    private fun withChildren(node: SemanticsNode): List<SemanticsNode> = listOf(node) + node.children.flatMap(::withChildren)

    private fun SemanticsNode.says(text: String) = config.getOrNull(SemanticsProperties.Text).orEmpty().any { it.text == text }

    @Test fun theWindowOpensAndGivesWhatIsChosen() {
        var chosen: Set<String>? = null
        val copy = DriveBackupEntry("id", "copy.zip", "Phone", "device", 1_700_000_000_000, 1024, "another core", "")
        val activity = show { DriveRestoreDialog(copy, onRestore = { chosen = it }, onDismiss = {}) }
        val restore = activity.getString(R.string.drive_restore)
        val button = nodes(ShadowDialog.getLatestDialog().window!!.decorView).last { node ->
            node.config.getOrNull(SemanticsActions.OnClick) != null && withChildren(node).any { it.says(restore) }
        }
        assertTrue(button.size.height > 0)
        button.config[SemanticsActions.OnClick].action!!.invoke()
        assertEquals(DriveBackupArchive.ALL_CATEGORIES, chosen)
    }

    @Test fun aListThatScrollsInsideOneThatScrollsIsShownWhole() {
        val activity = show {
            Column(Modifier.verticalScroll(rememberScrollState())) {
                Column(Modifier.fadingVerticalScroll(rememberScrollState())) { repeat(200) { Text("line $it") } }
            }
        }
        assertTrue(nodes(activity.window.decorView).single { it.says("line 199") }.size.height > 0)
    }
}
