// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <dialog/state.h>
#include <dialog/stub_dialog.h>

#include <cstring>
#include <mutex>

// Shared by the dialogs that have no UI (see stub_dialog.h). There is nothing to display, so the dialog is
// finished right after Init; the shared DialogState is kept in sync for the renderer/touch checks.
inline void sync_stub_dialog(DialogState &dialog) {
    dialog.status = static_cast<SceCommonDialogStatus>(dialog.stub.status);
    dialog.result = static_cast<SceCommonDialogResult>(dialog.stub.result);
}

inline int stub_dialog_init(DialogState &dialog, stub_dialog::Kind kind, const void *param) {
    if (!param)
        return static_cast<int>(SCE_COMMON_DIALOG_ERROR_NULL);
    std::lock_guard<std::recursive_mutex> lock(dialog.mutex);
    const int32_t err = stub_dialog::init(dialog.stub, kind, dialog.type != NO_DIALOG);
    if (err != 0)
        return err;
    stub_dialog::update(dialog.stub);
    dialog.type = STUB_DIALOG;
    dialog.opened++;
    sync_stub_dialog(dialog);
    return 0;
}

inline int stub_dialog_get_status(DialogState &dialog, stub_dialog::Kind kind) {
    std::lock_guard<std::recursive_mutex> lock(dialog.mutex);
    stub_dialog::update(dialog.stub);
    if (dialog.type == STUB_DIALOG)
        sync_stub_dialog(dialog);
    return stub_dialog::get_status(dialog.stub, kind);
}

inline int stub_dialog_abort(DialogState &dialog, stub_dialog::Kind kind) {
    std::lock_guard<std::recursive_mutex> lock(dialog.mutex);
    const int32_t err = stub_dialog::abort(dialog.stub, kind);
    if (err == 0)
        sync_stub_dialog(dialog);
    return err;
}

// The result structs of these dialogs begin with SceInt32 result. result_size is the full struct size when
// vita-headers documents it (zero-filled), otherwise 0 and only the leading result code is written.
inline int stub_dialog_get_result(DialogState &dialog, stub_dialog::Kind kind, void *out, size_t result_size) {
    if (!out)
        return static_cast<int>(SCE_COMMON_DIALOG_ERROR_NULL);
    std::lock_guard<std::recursive_mutex> lock(dialog.mutex);
    stub_dialog::update(dialog.stub);
    int32_t result = 0;
    const int32_t err = stub_dialog::get_result(dialog.stub, kind, result);
    if (err != 0)
        return err;
    if (result_size)
        memset(out, 0, result_size);
    memcpy(out, &result, sizeof(result));
    return 0;
}

inline int stub_dialog_term(DialogState &dialog, stub_dialog::Kind kind) {
    std::lock_guard<std::recursive_mutex> lock(dialog.mutex);
    const int32_t err = stub_dialog::term(dialog.stub, kind);
    if (err != 0)
        return err;
    dialog.type = NO_DIALOG;
    dialog.status = SCE_COMMON_DIALOG_STATUS_NONE;
    dialog.result = SCE_COMMON_DIALOG_RESULT_OK;
    return 0;
}
