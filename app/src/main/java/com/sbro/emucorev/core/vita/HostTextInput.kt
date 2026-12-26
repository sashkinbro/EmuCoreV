// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core.vita

import android.content.Context
import android.os.Build
import android.text.Editable
import android.text.InputType
import android.view.KeyEvent
import android.view.View
import android.view.inputmethod.BaseInputConnection
import android.view.inputmethod.EditorInfo
import android.view.inputmethod.InputConnection
import android.view.inputmethod.InputMethodManager
import android.widget.EditText

/** An invisible text editor: the soft keyboard types into it and the text goes to the guest's text field. */
class HostTextEdit(context: Context) : View(context), View.OnKeyListener {
    private var inputConnection: InputConnection? = null
    private var inputTypeValue: Int = 0

    init {
        isFocusableInTouchMode = true
        isFocusable = true
        setOnKeyListener(this)
    }

    fun setInputType(inputType: Int) {
        if (inputTypeValue == inputType) return
        inputTypeValue = inputType
        (context.getSystemService(Context.INPUT_METHOD_SERVICE) as? InputMethodManager)?.restartInput(this)
    }

    override fun onCheckIsTextEditor(): Boolean = true

    override fun onKey(v: View, keyCode: Int, event: KeyEvent): Boolean {
        return HostActivity.handleKeyEvent(keyCode, event, inputConnection)
    }

    override fun onKeyPreIme(keyCode: Int, event: KeyEvent): Boolean {
        if (event.action == KeyEvent.ACTION_UP && keyCode == KeyEvent.KEYCODE_BACK) {
            if (HostActivity.mSingleton?.onScreenKeyboardFocusLost() == true) {
                return true
            }
            val textEdit = HostActivity.mTextEdit
            if (textEdit != null && textEdit.visibility == VISIBLE) {
                HostActivity.hideTextInput()
            }
        }
        return super.onKeyPreIme(keyCode, event)
    }

    override fun onCreateInputConnection(outAttrs: EditorInfo): InputConnection {
        val connection = HostInputConnection(this, true)
        inputConnection = connection
        outAttrs.inputType = inputTypeValue
        outAttrs.imeOptions = EditorInfo.IME_FLAG_NO_EXTRACT_UI or EditorInfo.IME_FLAG_NO_FULLSCREEN or
            if (inputTypeValue and InputType.TYPE_TEXT_FLAG_MULTI_LINE != 0) EditorInfo.IME_ACTION_NONE else EditorInfo.IME_ACTION_DONE
        return connection
    }
}

/** Keeps what the keyboard typed and sends every change to the guest as backspaces and committed text. */
class HostInputConnection(targetView: View, fullEditor: Boolean) : BaseInputConnection(targetView, fullEditor) {
    private val editText = EditText(targetView.context)
    private var committedText = ""
    private var handledReturnDown = false

    override fun getEditable(): Editable {
        return editText.editableText
    }

    override fun sendKeyEvent(event: KeyEvent): Boolean {
        if (event.keyCode == KeyEvent.KEYCODE_ENTER) {
            if (event.action == KeyEvent.ACTION_DOWN && HostActivity.mSingleton?.onScreenKeyboardReturn() == true) {
                handledReturnDown = true
                return true
            }
            if (event.action == KeyEvent.ACTION_UP && handledReturnDown) {
                handledReturnDown = false
                return true
            }
        }
        return super.sendKeyEvent(event)
    }

    override fun performEditorAction(editorAction: Int): Boolean {
        if (editorAction in listOf(EditorInfo.IME_ACTION_DONE, EditorInfo.IME_ACTION_GO,
                EditorInfo.IME_ACTION_SEND, EditorInfo.IME_ACTION_SEARCH) &&
            HostActivity.mSingleton?.onScreenKeyboardSubmit() == true) return true
        return super.performEditorAction(editorAction)
    }

    override fun commitText(text: CharSequence, newCursorPosition: Int): Boolean {
        if (!super.commitText(text, newCursorPosition)) {
            return false
        }
        updateText()
        return true
    }

    override fun setComposingText(text: CharSequence, newCursorPosition: Int): Boolean {
        if (!super.setComposingText(text, newCursorPosition)) {
            return false
        }
        updateText()
        return true
    }

    override fun deleteSurroundingText(beforeLength: Int, afterLength: Int): Boolean {
        if (Build.VERSION.SDK_INT <= Build.VERSION_CODES.Q && beforeLength > 0 && afterLength == 0) {
            repeat(beforeLength) { HostBridge.imeKey(KeyEvent.KEYCODE_DEL) }
            return true
        }

        if (!super.deleteSurroundingText(beforeLength, afterLength)) {
            return false
        }
        updateText()
        return true
    }

    private fun updateText() {
        val content = editable
        val text = content.toString()
        val compareLength = minOf(text.length, committedText.length)
        var matchLength = 0

        while (matchLength < compareLength) {
            val codePoint = committedText.codePointAt(matchLength)
            if (codePoint != text.codePointAt(matchLength)) {
                break
            }
            matchLength += Character.charCount(codePoint)
        }

        var offset = matchLength
        while (offset < committedText.length) {
            val codePoint = committedText.codePointAt(offset)
            HostBridge.imeKey(KeyEvent.KEYCODE_DEL)
            offset += Character.charCount(codePoint)
        }

        if (matchLength < text.length) {
            val pendingText = text.substring(matchLength)
            if (pendingText == "\n" && HostActivity.mSingleton?.onScreenKeyboardReturn() == true) {
                committedText = text
                return
            }
            HostBridge.imeText(pendingText)
        }
        committedText = text
    }
}
