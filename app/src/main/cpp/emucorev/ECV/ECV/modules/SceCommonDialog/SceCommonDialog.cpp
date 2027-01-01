// Vita3K emulator project
// Copyright (C) 2026 Vita3K team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, write to the Free Software Foundation, Inc.,
// 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

#include <module/module.h>

#include "stub_dialog_calls.h"

#include <dialog/save_error.h>
#include <dialog/save_list.h>
#include <dialog/state.h>
#include <dialog/stub_dialog.h>
#include <dialog/types.h>
#include <emuenv/app_util.h>
#include <ime/state.h>
#include <io/device.h>
#include <io/functions.h>
#include <io/vfs.h>
#include <lang/state.h>
#include <mem/functions.h>
#include <net/state.h>
#include <packages/functions.h>
#include <util/log.h>
#include <util/string_utils.h>
#include <util/system.h>

#include <util/host_clock.h>

#include <cstring>
#include <mutex>
#include <span>

#ifdef __ANDROID__
#include <ime/keyboard.h>
#endif

#include <util/tracy.h>
TRACY_MODULE_NAME(SceCommonDialog);

namespace {
void complete_trophy_setup_dialog(DialogState &dialog) {
    std::lock_guard<std::recursive_mutex> lock(dialog.mutex);
    if (dialog.type != TROPHY_SETUP_DIALOG || dialog.status != SCE_COMMON_DIALOG_STATUS_RUNNING)
        return;

    if (host_clock::ticks_ms() < dialog.trophy.tick)
        return;

    dialog.status = SCE_COMMON_DIALOG_STATUS_FINISHED;
    dialog.result = SCE_COMMON_DIALOG_RESULT_OK;
}

static_assert(stub_dialog::STATUS_NONE == SCE_COMMON_DIALOG_STATUS_NONE);
static_assert(stub_dialog::STATUS_RUNNING == SCE_COMMON_DIALOG_STATUS_RUNNING);
static_assert(stub_dialog::STATUS_FINISHED == SCE_COMMON_DIALOG_STATUS_FINISHED);
static_assert(stub_dialog::RESULT_OK == SCE_COMMON_DIALOG_RESULT_OK);
static_assert(stub_dialog::RESULT_USER_CANCELED == SCE_COMMON_DIALOG_RESULT_USER_CANCELED);
static_assert(stub_dialog::RESULT_ABORTED == SCE_COMMON_DIALOG_RESULT_ABORTED);
static_assert(stub_dialog::ERR_BUSY == static_cast<int32_t>(SCE_COMMON_DIALOG_ERROR_BUSY));
static_assert(stub_dialog::ERR_NULL == static_cast<int32_t>(SCE_COMMON_DIALOG_ERROR_NULL));
static_assert(stub_dialog::ERR_NOT_RUNNING == static_cast<int32_t>(SCE_COMMON_DIALOG_ERROR_NOT_RUNNING));
static_assert(stub_dialog::ERR_NOT_FINISHED == static_cast<int32_t>(SCE_COMMON_DIALOG_ERROR_NOT_FINISHED));
static_assert(stub_dialog::ERR_NOT_IN_USE == static_cast<int32_t>(SCE_COMMON_DIALOG_ERROR_NOT_IN_USE));
} // namespace

template <>
std::string to_debug_str<SceMsgDialogProgressBarTarget>(const MemState &mem, SceMsgDialogProgressBarTarget type) {
    switch (type) {
    case SCE_MSG_DIALOG_PROGRESSBAR_TARGET_BAR_DEFAULT:
        return "SCE_MSG_DIALOG_PROGRESSBAR_TARGET_BAR_DEFAULT";
    }
    return std::to_string(type);
}

template <>
std::string to_debug_str<SceSaveDataDialogProgressBarTarget>(const MemState &mem, SceSaveDataDialogProgressBarTarget type) {
    switch (type) {
    case SCE_SAVEDATA_DIALOG_PROGRESSBAR_TARGET_BAR_DEFAULT:
        return "SCE_SAVEDATA_DIALOG_PROGRESSBAR_TARGET_BAR_DEFAULT";
    }
    return std::to_string(type);
}

EXPORT(int, sceCameraImportDialogAbort) {
    TRACY_FUNC(sceCameraImportDialogAbort);
    return stub_dialog_abort(emuenv.common_dialog, stub_dialog::Kind::CameraImport);
}

EXPORT(int, sceCameraImportDialogGetResult, void *result) {
    TRACY_FUNC(sceCameraImportDialogGetResult, result);
    return stub_dialog_get_result(emuenv.common_dialog, stub_dialog::Kind::CameraImport, result, 0);
}

EXPORT(int, sceCameraImportDialogGetStatus) {
    TRACY_FUNC(sceCameraImportDialogGetStatus);
    return stub_dialog_get_status(emuenv.common_dialog, stub_dialog::Kind::CameraImport);
}

EXPORT(int, sceCameraImportDialogInit, const void *param) {
    TRACY_FUNC(sceCameraImportDialogInit, param);
    return stub_dialog_init(emuenv.common_dialog, stub_dialog::Kind::CameraImport, param);
}

EXPORT(int, sceCameraImportDialogTerm) {
    TRACY_FUNC(sceCameraImportDialogTerm);
    return stub_dialog_term(emuenv.common_dialog, stub_dialog::Kind::CameraImport);
}

EXPORT(int, sceCommonDialog_B7D4C911) {
    STUBBED("Return 2");
    return 2;
}

EXPORT(int, sceCommonDialogGetWorkerThreadId) {
    TRACY_FUNC(sceCommonDialogGetWorkerThreadId);
    return UNIMPLEMENTED();
}

EXPORT(int, sceCommonDialogIsRunning) {
    TRACY_FUNC(sceCommonDialogIsRunning);
    return emuenv.common_dialog.type != NO_DIALOG && emuenv.common_dialog.status == SCE_COMMON_DIALOG_STATUS_RUNNING;
}

// Out-of-range language/enter-button values (0xFFFFFFFF = "use the system setting") are kept as "not set".
// Layout as in the SDK (psp2/common_dialog.h): sceCommonDialogConfigParamInit sets sdkVersion and
// language/enterButtonAssign = 0xFFFFFFFF ("use the system setting").
struct SceCommonDialogConfigParam {
    SceUInt32 sdkVersion;
    SceInt32 language;
    SceInt32 enterButtonAssign;
    uint8_t reserved[32];
};
static_assert(sizeof(SceCommonDialogConfigParam) == 44);

EXPORT(int, sceCommonDialogSetConfigParam, Ptr<const SceCommonDialogConfigParam> param) {
    TRACY_FUNC(sceCommonDialogSetConfigParam, param);
    if (!param || !param.valid(emuenv.mem))
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NULL);

    const SceCommonDialogConfigParam *const config = param.get(emuenv.mem);
    CommonDialogConfig value;
    value.set = true;
    if (config->language >= SCE_SYSTEM_PARAM_LANG_JAPANESE && config->language <= SCE_SYSTEM_PARAM_LANG_TURKISH)
        value.language = config->language;
    if (config->enterButtonAssign == SCE_SYSTEM_PARAM_ENTER_BUTTON_CIRCLE || config->enterButtonAssign == SCE_SYSTEM_PARAM_ENTER_BUTTON_CROSS)
        value.enter_button_assign = config->enterButtonAssign;

    const std::lock_guard<std::recursive_mutex> lock(emuenv.common_dialog.mutex);
    emuenv.common_dialog.config = value;
    return 0;
}

EXPORT(int, sceCommonDialogUpdate) {
    TRACY_FUNC(sceCommonDialogUpdate);
    // Display-update hook (SceCommonDialogUpdateParam: render target + sync object). Dialogs are drawn by the
    // overlay, so only the UI-less dialogs need to advance here.
    {
        std::lock_guard<std::recursive_mutex> lock(emuenv.common_dialog.mutex);
        stub_dialog::update(emuenv.common_dialog.stub);
        if (emuenv.common_dialog.type == STUB_DIALOG)
            sync_stub_dialog(emuenv.common_dialog);
    }
    return 0;
}

EXPORT(int, sceCompanionUtilDialogAbort) {
    TRACY_FUNC(sceCompanionUtilDialogAbort);
    return stub_dialog_abort(emuenv.common_dialog, stub_dialog::Kind::CompanionUtil);
}

EXPORT(int, sceCompanionUtilDialogGetResult, void *result) {
    TRACY_FUNC(sceCompanionUtilDialogGetResult, result);
    return stub_dialog_get_result(emuenv.common_dialog, stub_dialog::Kind::CompanionUtil, result, 0);
}

EXPORT(int, sceCompanionUtilDialogGetStatus) {
    TRACY_FUNC(sceCompanionUtilDialogGetStatus);
    return stub_dialog_get_status(emuenv.common_dialog, stub_dialog::Kind::CompanionUtil);
}

EXPORT(int, sceCompanionUtilDialogInit, const void *param) {
    TRACY_FUNC(sceCompanionUtilDialogInit, param);
    return stub_dialog_init(emuenv.common_dialog, stub_dialog::Kind::CompanionUtil, param);
}

EXPORT(int, sceCompanionUtilDialogTerm) {
    TRACY_FUNC(sceCompanionUtilDialogTerm);
    return stub_dialog_term(emuenv.common_dialog, stub_dialog::Kind::CompanionUtil);
}

EXPORT(int, sceCrossControllerDialogAbort) {
    TRACY_FUNC(sceCrossControllerDialogAbort);
    return stub_dialog_abort(emuenv.common_dialog, stub_dialog::Kind::CrossController);
}

EXPORT(int, sceCrossControllerDialogGetResult, void *result) {
    TRACY_FUNC(sceCrossControllerDialogGetResult, result);
    return stub_dialog_get_result(emuenv.common_dialog, stub_dialog::Kind::CrossController, result, 0);
}

EXPORT(int, sceCrossControllerDialogGetStatus) {
    TRACY_FUNC(sceCrossControllerDialogGetStatus);
    return stub_dialog_get_status(emuenv.common_dialog, stub_dialog::Kind::CrossController);
}

EXPORT(int, sceCrossControllerDialogInit, const void *param) {
    TRACY_FUNC(sceCrossControllerDialogInit, param);
    return stub_dialog_init(emuenv.common_dialog, stub_dialog::Kind::CrossController, param);
}

EXPORT(int, sceCrossControllerDialogTerm) {
    TRACY_FUNC(sceCrossControllerDialogTerm);
    return stub_dialog_term(emuenv.common_dialog, stub_dialog::Kind::CrossController);
}

EXPORT(int, sceImeDialogAbort) {
    TRACY_FUNC(sceImeDialogAbort);
    if (emuenv.common_dialog.type != IME_DIALOG) {
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_IN_USE);
    }
    std::lock_guard<std::recursive_mutex> lock(emuenv.common_dialog.mutex);
    emuenv.common_dialog.active_ime = nullptr;
    emuenv.common_dialog.status = SCE_COMMON_DIALOG_STATUS_FINISHED;
    emuenv.common_dialog.result = SCE_COMMON_DIALOG_RESULT_ABORTED;
#ifdef __ANDROID__
    ime::set_keyboard_active(false);
#endif
    return 0;
}

EXPORT(int, sceImeDialogGetResult, SceImeDialogResult *result) {
    TRACY_FUNC(sceImeDialogGetResult, result);
    if (emuenv.common_dialog.type != IME_DIALOG || emuenv.common_dialog.status != SCE_COMMON_DIALOG_STATUS_FINISHED)
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_FINISHED);

    result->result = emuenv.common_dialog.result;
    result->button = emuenv.common_dialog.ime.status;
    return 0;
}

EXPORT(int, sceImeDialogGetStatus) {
    TRACY_FUNC(sceImeDialogGetStatus);
    if (emuenv.common_dialog.type != IME_DIALOG)
        return SCE_COMMON_DIALOG_STATUS_NONE;

    return emuenv.common_dialog.status;
}

EXPORT(int, sceImeDialogInit, const Ptr<SceImeDialogParam> param) {
    TRACY_FUNC(sceImeDialogInit, param);
    if (emuenv.common_dialog.type != NO_DIALOG)
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_BUSY);

    std::lock_guard<std::recursive_mutex> lock(emuenv.common_dialog.mutex);

    SceImeDialogParam *p = param.get(emuenv.mem);

    const auto title_data = p->title.cast<char16_t>().get(emuenv.mem);
    std::u16string title = title_data ? title_data : u"";
    const auto text_data = p->initialText.cast<char16_t>().get(emuenv.mem);
    std::u16string text = text_data ? text_data : u"";

    emuenv.common_dialog.status = SCE_COMMON_DIALOG_STATUS_RUNNING;
    emuenv.common_dialog.type = IME_DIALOG;
    emuenv.common_dialog.opened++;

    emuenv.common_dialog.ime.status = SCE_IME_DIALOG_BUTTON_NONE;
    snprintf(emuenv.common_dialog.ime.title, sizeof(emuenv.common_dialog.ime.title), "%s", string_utils::utf16_to_utf8(title).c_str());
    snprintf(emuenv.common_dialog.ime.text, sizeof(emuenv.common_dialog.ime.text), "%s", string_utils::utf16_to_utf8(text).c_str());
    emuenv.common_dialog.ime.max_length = p->maxTextLength;
    emuenv.common_dialog.ime.multiline = (p->option & SCE_IME_OPTION_MULTILINE);
    emuenv.common_dialog.ime.cancelable = (p->dialogMode == SCE_IME_DIALOG_DIALOG_MODE_WITH_CANCEL);
    emuenv.common_dialog.ime.result = p->inputTextBuffer.get(emuenv.mem);

    // shared ime struct so ime funcs can work for ime_dialog
    {
        std::lock_guard lock2(emuenv.ime.mutex);
        emuenv.ime.str = text;
        emuenv.ime.caretIndex = static_cast<uint32_t>(text.size());
        emuenv.ime.edit_text = {};
        emuenv.ime.edit_text.caretIndex = emuenv.ime.caretIndex;
        emuenv.ime.edit_text.preeditIndex = emuenv.ime.caretIndex;
        emuenv.ime.param.maxTextLength = p->maxTextLength;
    }
    emuenv.common_dialog.active_ime = &emuenv.ime;

#ifdef __ANDROID__
    ime::set_keyboard_active(true);
#endif

    return 0;
}

EXPORT(int, sceImeDialogTerm) {
    TRACY_FUNC(sceImeDialogTerm);
    if (emuenv.common_dialog.type != IME_DIALOG)
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_IN_USE);

    if (emuenv.common_dialog.status != SCE_COMMON_DIALOG_STATUS_FINISHED)
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_FINISHED);

    std::lock_guard<std::recursive_mutex> lock(emuenv.common_dialog.mutex);
    emuenv.common_dialog.active_ime = nullptr;
    emuenv.common_dialog.status = SCE_COMMON_DIALOG_STATUS_NONE;
    emuenv.common_dialog.type = NO_DIALOG;

    // clear the shared ime state.
    {
        std::lock_guard lock2(emuenv.ime.mutex);
        emuenv.ime.str.clear();
        emuenv.ime.caretIndex = 0;
        emuenv.ime.edit_text = {};
        emuenv.ime.event_id = SCE_IME_EVENT_OPEN;
    }

#ifdef __ANDROID__
    ime::set_keyboard_active(false);
#endif

    return 0;
}

EXPORT(int, sceMsgDialogAbort) {
    TRACY_FUNC(sceMsgDialogAbort);
    if (emuenv.common_dialog.type != MESSAGE_DIALOG)
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_IN_USE);

    std::lock_guard<std::recursive_mutex> lock(emuenv.common_dialog.mutex);
    emuenv.common_dialog.status = SCE_COMMON_DIALOG_STATUS_FINISHED;
    emuenv.common_dialog.result = SCE_COMMON_DIALOG_RESULT_ABORTED;
    return 0;
}

EXPORT(int, sceMsgDialogClose) {
    TRACY_FUNC(sceMsgDialogClose);
    if (emuenv.common_dialog.type != MESSAGE_DIALOG || emuenv.common_dialog.status != SCE_COMMON_DIALOG_STATUS_RUNNING)
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_RUNNING);

    std::lock_guard<std::recursive_mutex> lock(emuenv.common_dialog.mutex);
    emuenv.common_dialog.status = SCE_COMMON_DIALOG_STATUS_FINISHED;
    emuenv.common_dialog.result = SCE_COMMON_DIALOG_RESULT_OK;
    return 0;
}

EXPORT(int, sceMsgDialogGetResult, SceMsgDialogResult *result) {
    TRACY_FUNC(sceMsgDialogGetResult, result);
    if (emuenv.common_dialog.type != MESSAGE_DIALOG || emuenv.common_dialog.status != SCE_COMMON_DIALOG_STATUS_FINISHED)
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_FINISHED);

    result->result = emuenv.common_dialog.result;
    result->mode = emuenv.common_dialog.msg.mode;
    result->buttonId = emuenv.common_dialog.msg.status;
    return 0;
}

EXPORT(int, sceMsgDialogGetStatus) {
    TRACY_FUNC(sceMsgDialogGetStatus);
    if (emuenv.common_dialog.type != MESSAGE_DIALOG)
        return SCE_COMMON_DIALOG_STATUS_NONE;

    return emuenv.common_dialog.status;
}

EXPORT(int, sceMsgDialogInit, const Ptr<SceMsgDialogParam> param) {
    TRACY_FUNC(sceMsgDialogInit, param);
    if (emuenv.common_dialog.type != NO_DIALOG)
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_BUSY);

    std::lock_guard<std::recursive_mutex> lock(emuenv.common_dialog.mutex);

    SceMsgDialogParam *p = param.get(emuenv.mem);
    SceMsgDialogUserMessageParam *up;
    SceMsgDialogButtonsParam *bp;
    SceMsgDialogProgressBarParam *pp;

    emuenv.common_dialog.status = SCE_COMMON_DIALOG_STATUS_RUNNING;
    emuenv.common_dialog.type = MESSAGE_DIALOG;
    emuenv.common_dialog.opened++;
    emuenv.common_dialog.msg.has_progress_bar = false;

    emuenv.common_dialog.msg.mode = p->mode;
    emuenv.common_dialog.msg.status = SCE_MSG_DIALOG_BUTTON_ID_INVALID;

    const auto &CANCEL = lang::get(lang::str::cancel);

    switch (p->mode) {
    case SCE_MSG_DIALOG_MODE_USER_MSG:
        up = p->userMsgParam.get(emuenv.mem);
        emuenv.common_dialog.msg.message = reinterpret_cast<char *>(up->msg.get(emuenv.mem));
        switch (up->buttonType) {
        case SCE_MSG_DIALOG_BUTTON_TYPE_OK:
            emuenv.common_dialog.msg.btn_num = 1;
            emuenv.common_dialog.msg.btn[0] = lang::get(lang::str::ok);
            emuenv.common_dialog.msg.btn_val[0] = SCE_MSG_DIALOG_BUTTON_ID_OK;
            break;
        case SCE_MSG_DIALOG_BUTTON_TYPE_YESNO:
            emuenv.common_dialog.msg.btn_num = 2;
            emuenv.common_dialog.msg.btn[0] = lang::get(lang::str::yes);
            emuenv.common_dialog.msg.btn_val[0] = SCE_MSG_DIALOG_BUTTON_ID_YES;
            emuenv.common_dialog.msg.btn[1] = lang::get(lang::str::no);
            emuenv.common_dialog.msg.btn_val[1] = SCE_MSG_DIALOG_BUTTON_ID_NO;
            break;
        case SCE_MSG_DIALOG_BUTTON_TYPE_NONE:
            emuenv.common_dialog.msg.btn_num = 0;
            break;
        case SCE_MSG_DIALOG_BUTTON_TYPE_OK_CANCEL:
            emuenv.common_dialog.msg.btn_num = 2;
            emuenv.common_dialog.msg.btn[0] = lang::get(lang::str::ok);
            emuenv.common_dialog.msg.btn_val[0] = SCE_MSG_DIALOG_BUTTON_ID_OK;
            emuenv.common_dialog.msg.btn[1] = CANCEL;
            emuenv.common_dialog.msg.btn_val[1] = SCE_MSG_DIALOG_BUTTON_ID_NO;
            break;
        case SCE_MSG_DIALOG_BUTTON_TYPE_CANCEL:
            emuenv.common_dialog.msg.btn_num = 1;
            emuenv.common_dialog.msg.btn[0] = CANCEL;
            emuenv.common_dialog.msg.btn_val[0] = SCE_MSG_DIALOG_BUTTON_ID_INVALID;
            break;
        case SCE_MSG_DIALOG_BUTTON_TYPE_3BUTTONS:
            bp = up->buttonParam.get(emuenv.mem);
            emuenv.common_dialog.msg.btn_num = 3;
            emuenv.common_dialog.msg.btn[0] = bp->msg1.get(emuenv.mem);
            emuenv.common_dialog.msg.btn_val[0] = SCE_MSG_DIALOG_BUTTON_ID_YES;
            emuenv.common_dialog.msg.btn[1] = bp->msg2.get(emuenv.mem);
            emuenv.common_dialog.msg.btn_val[1] = SCE_MSG_DIALOG_BUTTON_ID_NO;
            emuenv.common_dialog.msg.btn[2] = bp->msg3.get(emuenv.mem);
            emuenv.common_dialog.msg.btn_val[2] = SCE_MSG_DIALOG_BUTTON_ID_RETRY;
            break;
        }
        break;
    case SCE_MSG_DIALOG_MODE_SYSTEM_MSG:
        // TODO: implement the remaining system message types
        switch (p->sysMsgParam.get(emuenv.mem)->sysMsgType) {
        case SCE_MSG_DIALOG_SYSMSG_TYPE_WAIT:
        case SCE_MSG_DIALOG_SYSMSG_TYPE_WAIT_SMALL:
            emuenv.common_dialog.msg.message = lang::get(lang::str::please_wait);
            emuenv.common_dialog.msg.btn_num = 0;
            break;
        case SCE_MSG_DIALOG_SYSMSG_TYPE_NOSPACE:
            emuenv.common_dialog.msg.message = lang::get(lang::str::not_free_space);
            emuenv.common_dialog.msg.btn_num = 0;
            break;
        case SCE_MSG_DIALOG_SYSMSG_TYPE_MAGNETIC_CALIBRATION:
            emuenv.common_dialog.msg.message = "Move away from the source of interference, or adjust the compass by moving your PS Vita system as shown below.";
            emuenv.common_dialog.msg.btn_num = 1;
            emuenv.common_dialog.msg.btn[0] = CANCEL;
            emuenv.common_dialog.msg.btn_val[0] = SCE_MSG_DIALOG_BUTTON_ID_INVALID;
            break;
        case SCE_MSG_DIALOG_SYSMSG_TYPE_MIC_DISABLED:
            emuenv.common_dialog.msg.message = lang::get(lang::str::microphone_disabled);
            emuenv.common_dialog.msg.btn_num = 1;
            emuenv.common_dialog.msg.btn[0] = lang::get(lang::str::ok);
            emuenv.common_dialog.msg.btn_val[0] = SCE_MSG_DIALOG_BUTTON_ID_INVALID;
            break;
        case SCE_MSG_DIALOG_SYSMSG_TYPE_WAIT_CANCEL:
            emuenv.common_dialog.msg.message = lang::get(lang::str::please_wait);
            emuenv.common_dialog.msg.btn[0] = CANCEL;
            emuenv.common_dialog.msg.btn_val[0] = SCE_MSG_DIALOG_BUTTON_ID_NO;
            emuenv.common_dialog.msg.btn_num = 1;
            break;
        case SCE_MSG_DIALOG_SYSMSG_TYPE_NEED_MC_CONTINUE:
            emuenv.common_dialog.msg.message = "Cannot continue the application. No memory card is inserted.";
            emuenv.common_dialog.msg.btn_num = 0;
            break;
        case SCE_MSG_DIALOG_SYSMSG_TYPE_NEED_MC_OPERATION:
            emuenv.common_dialog.msg.message = "Cannot perform this operation. No memory card is inserted.";
            emuenv.common_dialog.msg.btn_num = 0;
            break;
        case SCE_MSG_DIALOG_SYSMSG_TYPE_NOSPACE_CONTINUABLE:
            emuenv.common_dialog.msg.message = fmt::format(fmt::runtime(lang::get(lang::str::not_free_space)), "8000 KB");
            emuenv.common_dialog.msg.btn_num = 1;
            emuenv.common_dialog.msg.btn[0] = lang::get(lang::str::ok);
            emuenv.common_dialog.msg.btn_val[0] = SCE_MSG_DIALOG_BUTTON_ID_OK;
            break;
        case SCE_MSG_DIALOG_SYSMSG_TYPE_TRC_MIC_DISABLED:
            emuenv.common_dialog.msg.message = lang::get(lang::str::microphone_disabled);
            emuenv.common_dialog.msg.btn_num = 1;
            emuenv.common_dialog.msg.btn[0] = lang::get(lang::str::ok);
            emuenv.common_dialog.msg.btn_val[0] = SCE_MSG_DIALOG_BUTTON_ID_OK;
            break;
        case SCE_MSG_DIALOG_SYSMSG_TYPE_TRC_WIFI_REQUIRED_OPERATION:
            emuenv.common_dialog.msg.message = "You must use Wi-Fi to do this.";
            emuenv.common_dialog.msg.btn_num = 0;
            break;
        case SCE_MSG_DIALOG_SYSMSG_TYPE_TRC_WIFI_REQUIRED_APPLICATION:
            emuenv.common_dialog.msg.message = "You must use Wi-Fi to use this application.";
            emuenv.common_dialog.msg.btn_num = 0;
            break;
        case SCE_MSG_DIALOG_SYSMSG_TYPE_TRC_EMPTY_STORE:
            emuenv.common_dialog.msg.message = "No content is available yet.";
            emuenv.common_dialog.msg.btn_num = 0;
            break;
        case SCE_MSG_DIALOG_SYSMSG_TYPE_INVALID:
        default:
            LOG_ERROR("Attempt to init message dialog with unknown system message mode: {}", log_hex(p->sysMsgParam.get(emuenv.mem)->sysMsgType));
        }
        break;
    case SCE_MSG_DIALOG_MODE_ERROR_CODE:
        emuenv.common_dialog.msg.message = fmt::format(fmt::runtime(lang::get(lang::str::an_error_occurred)), log_hex(p->errorCodeParam.get(emuenv.mem)->errorCode));
        emuenv.common_dialog.msg.btn_num = 1;
        emuenv.common_dialog.msg.btn[0] = lang::get(lang::str::ok);
        emuenv.common_dialog.msg.btn_val[0] = SCE_MSG_DIALOG_BUTTON_ID_OK;
        break;
    case SCE_MSG_DIALOG_MODE_PROGRESS_BAR:
        pp = p->progBarParam.get(emuenv.mem);
        emuenv.common_dialog.msg.bar_percent = 0;
        emuenv.common_dialog.msg.btn_num = 0;
        emuenv.common_dialog.msg.has_progress_bar = true;
        if (pp->msg.get(emuenv.mem) != nullptr) {
            emuenv.common_dialog.msg.message = reinterpret_cast<char *>(pp->msg.get(emuenv.mem));
        } else {
            switch (pp->sysMsgParam.sysMsgType) {
            case SCE_MSG_DIALOG_SYSMSG_TYPE_WAIT:
            case SCE_MSG_DIALOG_SYSMSG_TYPE_WAIT_SMALL:
                emuenv.common_dialog.msg.message = lang::get(lang::str::please_wait);
                break;
            case SCE_MSG_DIALOG_SYSMSG_TYPE_WAIT_CANCEL:
                emuenv.common_dialog.msg.message = lang::get(lang::str::please_wait);
                emuenv.common_dialog.msg.btn_num = 1;
                emuenv.common_dialog.msg.btn[0] = CANCEL;
                emuenv.common_dialog.msg.btn_val[0] = SCE_MSG_DIALOG_BUTTON_ID_NO;
                break;
            }
        }
        break;
    case SCE_MSG_DIALOG_MODE_INVALID:
    default:
        LOG_ERROR("Attempt to init message dialog with unknown mode: {}", log_hex(p->mode));
        break;
    }

    return 0;
}

EXPORT(int, sceMsgDialogProgressBarInc, SceMsgDialogProgressBarTarget target, SceUInt32 delta) {
    TRACY_FUNC(sceMsgDialogProgressBarInc, target, delta);
    if (emuenv.common_dialog.type != MESSAGE_DIALOG) {
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_RUNNING);
    }

    if (emuenv.common_dialog.msg.mode != SCE_MSG_DIALOG_MODE_PROGRESS_BAR) {
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_SUPPORTED);
    }
    std::lock_guard<std::recursive_mutex> lock(emuenv.common_dialog.mutex);
    emuenv.common_dialog.msg.bar_percent += delta;
    return 0;
}

EXPORT(int, sceMsgDialogProgressBarSetMsg, SceMsgDialogProgressBarTarget target, const SceChar8 *msg) {
    TRACY_FUNC(sceMsgDialogProgressBarSetMsg, target, msg);
    if (emuenv.common_dialog.type != MESSAGE_DIALOG) {
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_RUNNING);
    }

    if (emuenv.common_dialog.msg.mode != SCE_MSG_DIALOG_MODE_PROGRESS_BAR) {
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_SUPPORTED);
    }
    std::lock_guard<std::recursive_mutex> lock2(emuenv.common_dialog.mutex);
    emuenv.common_dialog.msg.message = reinterpret_cast<const char *>(msg);
    return 0;
}

EXPORT(int, sceMsgDialogProgressBarSetValue, SceMsgDialogProgressBarTarget target, SceUInt32 rate) {
    TRACY_FUNC(sceMsgDialogProgressBarSetValue, target, rate);
    if (emuenv.common_dialog.type != MESSAGE_DIALOG) {
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_RUNNING);
    }

    if (emuenv.common_dialog.msg.mode != SCE_MSG_DIALOG_MODE_PROGRESS_BAR) {
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_SUPPORTED);
    }
    std::lock_guard<std::recursive_mutex> lock3(emuenv.common_dialog.mutex);
    emuenv.common_dialog.msg.bar_percent = rate;
    if (emuenv.common_dialog.msg.bar_percent > 100) {
        emuenv.common_dialog.msg.bar_percent = 100;
    }
    return 0;
}

EXPORT(int, sceMsgDialogTerm) {
    TRACY_FUNC(sceMsgDialogTerm);
    if (emuenv.common_dialog.type != MESSAGE_DIALOG)
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_IN_USE);

    if (emuenv.common_dialog.status != SCE_COMMON_DIALOG_STATUS_FINISHED)
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_FINISHED);

    std::lock_guard<std::recursive_mutex> lock(emuenv.common_dialog.mutex);
    emuenv.common_dialog.status = SCE_COMMON_DIALOG_STATUS_NONE;
    emuenv.common_dialog.type = NO_DIALOG;
    return 0;
}

EXPORT(int, sceNetCheckDialogAbort) {
    TRACY_FUNC(sceNetCheckDialogAbort);
    if (emuenv.common_dialog.type != NETCHECK_DIALOG)
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_IN_USE);

    std::lock_guard<std::recursive_mutex> lock(emuenv.common_dialog.mutex);
    if (emuenv.common_dialog.status == SCE_COMMON_DIALOG_STATUS_RUNNING) {
        emuenv.common_dialog.status = SCE_COMMON_DIALOG_STATUS_FINISHED;
        emuenv.common_dialog.result = SCE_COMMON_DIALOG_RESULT_ABORTED;
    }
    return 0;
}

EXPORT(int, sceNetCheckDialogGetPS3ConnectInfo) {
    TRACY_FUNC(sceNetCheckDialogGetPS3ConnectInfo);
    return UNIMPLEMENTED();
}

// Only the modes that need PSN or a PS3 are refused and only when the user has not asked us to pretend to be signed in
static bool netcheck_mode_needs_psn(SceNetCheckDialogMode mode) {
    switch (mode) {
    case SCE_NETCHECK_DIALOG_MODE_PSN:
    case SCE_NETCHECK_DIALOG_MODE_PSN_ONLINE:
    case SCE_NETCHECK_DIALOG_MODE_PS3_CONNECT:
        return true;
    default:
        // ADHOC_CONN and the three PSP adhoc modes, plus INVALID
        return false;
    }
}

EXPORT(int, sceNetCheckDialogGetResult, SceNetCheckDialogResult *result) {
    TRACY_FUNC(sceNetCheckDialogGetResult, result);
    if (!result)
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NULL);

    *result = {};
    result->result = emuenv.common_dialog.result;

    if (netcheck_mode_needs_psn(emuenv.common_dialog.netcheck.mode)) {
        const bool pretend_signed_in = emuenv.cfg.current_config.psn_signed_in;
        result->result = pretend_signed_in ? SCE_COMMON_DIALOG_RESULT_OK : SCE_COMMON_DIALOG_RESULT_USER_CANCELED;
        result->psnModeSucceeded = pretend_signed_in;
    }

    return 0;
}

EXPORT(SceCommonDialogStatus, sceNetCheckDialogGetStatus) {
    TRACY_FUNC(sceNetCheckDialogGetStatus);
    if (emuenv.common_dialog.type != NETCHECK_DIALOG)
        return SCE_COMMON_DIALOG_STATUS_NONE;

    if (emuenv.common_dialog.netcheck.mode != SCE_NETCHECK_DIALOG_MODE_ADHOC_CONN)
        STUBBED("SCE_COMMON_DIALOG_STATUS_FINISHED");

    return emuenv.common_dialog.status;
}

EXPORT(int, sceNetCheckDialogInit, const SceNetCheckDialogParam *param) {
    TRACY_FUNC(sceNetCheckDialogInit);
    if (!param)
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NULL);
    if (emuenv.common_dialog.type != NO_DIALOG)
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_BUSY);

    emuenv.common_dialog.type = NETCHECK_DIALOG;
    emuenv.common_dialog.opened++;
    emuenv.common_dialog.netcheck.mode = param->mode;

    switch (param->mode) {
    case SCE_NETCHECK_DIALOG_MODE_ADHOC_CONN:
        LOG_INFO("Triggering adhoc thread");
        emuenv.netctl.adhocCondVarReady = true;
        emuenv.netctl.adhocCondVar.notify_all();
        emuenv.netctl.adhocState = SCE_NET_CTL_STATE_CONNECTING;
        emuenv.common_dialog.status = SCE_COMMON_DIALOG_STATUS_RUNNING;
        break;
    default:
        emuenv.common_dialog.status = SCE_COMMON_DIALOG_STATUS_FINISHED;
        emuenv.common_dialog.result = SCE_COMMON_DIALOG_RESULT_OK;
        break;
    }

    return 0;
}

EXPORT(int, sceNetCheckDialogTerm) {
    TRACY_FUNC(sceNetCheckDialogTerm);
    if (emuenv.common_dialog.type != NETCHECK_DIALOG)
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_IN_USE);

    std::lock_guard<std::recursive_mutex> lock(emuenv.common_dialog.mutex);
    emuenv.common_dialog.status = SCE_COMMON_DIALOG_STATUS_NONE;
    emuenv.common_dialog.type = NO_DIALOG;
    emuenv.common_dialog.netcheck.mode = SCE_NETCHECK_DIALOG_MODE_INVALID;
    return 0;
}

EXPORT(int, sceNpFriendList2DialogAbort) {
    TRACY_FUNC(sceNpFriendList2DialogAbort);
    return stub_dialog_abort(emuenv.common_dialog, stub_dialog::Kind::NpFriendList2);
}

EXPORT(int, sceNpFriendList2DialogGetResult, void *result) {
    TRACY_FUNC(sceNpFriendList2DialogGetResult, result);
    return stub_dialog_get_result(emuenv.common_dialog, stub_dialog::Kind::NpFriendList2, result, 0);
}

EXPORT(int, sceNpFriendList2DialogGetStatus) {
    TRACY_FUNC(sceNpFriendList2DialogGetStatus);
    return stub_dialog_get_status(emuenv.common_dialog, stub_dialog::Kind::NpFriendList2);
}

EXPORT(int, sceNpFriendList2DialogInit, const void *param) {
    TRACY_FUNC(sceNpFriendList2DialogInit, param);
    return stub_dialog_init(emuenv.common_dialog, stub_dialog::Kind::NpFriendList2, param);
}

EXPORT(int, sceNpFriendList2DialogTerm) {
    TRACY_FUNC(sceNpFriendList2DialogTerm);
    return stub_dialog_term(emuenv.common_dialog, stub_dialog::Kind::NpFriendList2);
}

EXPORT(int, sceNpFriendListDialogAbort) {
    TRACY_FUNC(sceNpFriendListDialogAbort);
    return stub_dialog_abort(emuenv.common_dialog, stub_dialog::Kind::NpFriendList);
}

EXPORT(int, sceNpFriendListDialogGetResult, void *result) {
    TRACY_FUNC(sceNpFriendListDialogGetResult, result);
    return stub_dialog_get_result(emuenv.common_dialog, stub_dialog::Kind::NpFriendList, result, 0);
}

EXPORT(int, sceNpFriendListDialogGetStatus) {
    TRACY_FUNC(sceNpFriendListDialogGetStatus);
    return stub_dialog_get_status(emuenv.common_dialog, stub_dialog::Kind::NpFriendList);
}

EXPORT(int, sceNpFriendListDialogInit, const void *param) {
    TRACY_FUNC(sceNpFriendListDialogInit, param);
    return stub_dialog_init(emuenv.common_dialog, stub_dialog::Kind::NpFriendList, param);
}

EXPORT(int, sceNpFriendListDialogTerm) {
    TRACY_FUNC(sceNpFriendListDialogTerm);
    return stub_dialog_term(emuenv.common_dialog, stub_dialog::Kind::NpFriendList);
}

EXPORT(int, sceNpMessageDialogAbort) {
    TRACY_FUNC(sceNpMessageDialogAbort);
    return stub_dialog_abort(emuenv.common_dialog, stub_dialog::Kind::NpMessage);
}

EXPORT(int, sceNpMessageDialogGetResult, void *result) {
    TRACY_FUNC(sceNpMessageDialogGetResult, result);
    return stub_dialog_get_result(emuenv.common_dialog, stub_dialog::Kind::NpMessage, result, 0);
}

EXPORT(int, sceNpMessageDialogGetStatus) {
    TRACY_FUNC(sceNpMessageDialogGetStatus);
    return stub_dialog_get_status(emuenv.common_dialog, stub_dialog::Kind::NpMessage);
}

EXPORT(int, sceNpMessageDialogInit, const void *param) {
    TRACY_FUNC(sceNpMessageDialogInit, param);
    return stub_dialog_init(emuenv.common_dialog, stub_dialog::Kind::NpMessage, param);
}

EXPORT(int, sceNpMessageDialogTerm) {
    TRACY_FUNC(sceNpMessageDialogTerm);
    return stub_dialog_term(emuenv.common_dialog, stub_dialog::Kind::NpMessage);
}

EXPORT(int, sceNpProfileDialogAbort) {
    TRACY_FUNC(sceNpProfileDialogAbort);
    return stub_dialog_abort(emuenv.common_dialog, stub_dialog::Kind::NpProfile);
}

EXPORT(int, sceNpProfileDialogGetResult, void *result) {
    TRACY_FUNC(sceNpProfileDialogGetResult, result);
    return stub_dialog_get_result(emuenv.common_dialog, stub_dialog::Kind::NpProfile, result, 0);
}

EXPORT(int, sceNpProfileDialogGetStatus) {
    TRACY_FUNC(sceNpProfileDialogGetStatus);
    return stub_dialog_get_status(emuenv.common_dialog, stub_dialog::Kind::NpProfile);
}

EXPORT(int, sceNpProfileDialogInit, const void *param) {
    TRACY_FUNC(sceNpProfileDialogInit, param);
    return stub_dialog_init(emuenv.common_dialog, stub_dialog::Kind::NpProfile, param);
}

EXPORT(int, sceNpProfileDialogTerm) {
    TRACY_FUNC(sceNpProfileDialogTerm);
    return stub_dialog_term(emuenv.common_dialog, stub_dialog::Kind::NpProfile);
}

EXPORT(int, sceNpSnsFacebookDialogAbort) {
    TRACY_FUNC(sceNpSnsFacebookDialogAbort);
    return stub_dialog_abort(emuenv.common_dialog, stub_dialog::Kind::SnsFacebook);
}

EXPORT(int, sceNpSnsFacebookDialogGetResult, void *result) {
    TRACY_FUNC(sceNpSnsFacebookDialogGetResult, result);
    return stub_dialog_get_result(emuenv.common_dialog, stub_dialog::Kind::SnsFacebook, result, 0);
}

EXPORT(int, sceNpSnsFacebookDialogGetResultLongToken, void *result) {
    TRACY_FUNC(sceNpSnsFacebookDialogGetResultLongToken, result);
    return stub_dialog_get_result(emuenv.common_dialog, stub_dialog::Kind::SnsFacebook, result, 0);
}

EXPORT(int, sceNpSnsFacebookDialogGetStatus) {
    TRACY_FUNC(sceNpSnsFacebookDialogGetStatus);
    return stub_dialog_get_status(emuenv.common_dialog, stub_dialog::Kind::SnsFacebook);
}

EXPORT(int, sceNpSnsFacebookDialogInit, const void *param) {
    TRACY_FUNC(sceNpSnsFacebookDialogInit, param);
    return stub_dialog_init(emuenv.common_dialog, stub_dialog::Kind::SnsFacebook, param);
}

EXPORT(int, sceNpSnsFacebookDialogTerm) {
    TRACY_FUNC(sceNpSnsFacebookDialogTerm);
    return stub_dialog_term(emuenv.common_dialog, stub_dialog::Kind::SnsFacebook);
}

EXPORT(int, sceNpTrophySetupDialogAbort) {
    TRACY_FUNC(sceNpTrophySetupDialogAbort);
    if (emuenv.common_dialog.type != TROPHY_SETUP_DIALOG)
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_IN_USE);

    emuenv.common_dialog.status = SCE_COMMON_DIALOG_STATUS_FINISHED;
    emuenv.common_dialog.result = SCE_COMMON_DIALOG_RESULT_ABORTED;
    return 0;
}

EXPORT(int, sceNpTrophySetupDialogGetResult, Ptr<SceNpTrophySetupDialogResult> result) {
    TRACY_FUNC(sceNpTrophySetupDialogGetResult, result);
    complete_trophy_setup_dialog(emuenv.common_dialog);
    if (emuenv.common_dialog.type != TROPHY_SETUP_DIALOG || emuenv.common_dialog.status != SCE_COMMON_DIALOG_STATUS_FINISHED)
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_FINISHED);

    result.get(emuenv.mem)->result = emuenv.common_dialog.result;
    return 0;
}

EXPORT(int, sceNpTrophySetupDialogGetStatus) {
    TRACY_FUNC(sceNpTrophySetupDialogGetStatus);
    complete_trophy_setup_dialog(emuenv.common_dialog);
    return emuenv.common_dialog.status;
}

EXPORT(int, sceNpTrophySetupDialogInit, const Ptr<SceNpTrophySetupDialogParam> param) {
    TRACY_FUNC(sceNpTrophySetupDialogInit, param);
    if (emuenv.common_dialog.type != NO_DIALOG)
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_BUSY);

    emuenv.common_dialog.status = SCE_COMMON_DIALOG_STATUS_RUNNING;
    emuenv.common_dialog.type = TROPHY_SETUP_DIALOG;
    emuenv.common_dialog.opened++;
    emuenv.common_dialog.trophy.tick = host_clock::ticks_ms() + ((param.get(emuenv.mem)->options & 0x01) ? 3000 : 0);
    return 0;
}

EXPORT(int, sceNpTrophySetupDialogTerm) {
    TRACY_FUNC(sceNpTrophySetupDialogTerm);
    complete_trophy_setup_dialog(emuenv.common_dialog);
    if (emuenv.common_dialog.type != TROPHY_SETUP_DIALOG)
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_IN_USE);

    if (emuenv.common_dialog.status != SCE_COMMON_DIALOG_STATUS_FINISHED)
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_FINISHED);

    emuenv.common_dialog.status = SCE_COMMON_DIALOG_STATUS_NONE;
    emuenv.common_dialog.type = NO_DIALOG;
    return 0;
}

EXPORT(int, scePhotoImportDialogAbort) {
    TRACY_FUNC(scePhotoImportDialogAbort);
    return stub_dialog_abort(emuenv.common_dialog, stub_dialog::Kind::PhotoImport);
}

EXPORT(int, scePhotoImportDialogGetResult, void *result) {
    TRACY_FUNC(scePhotoImportDialogGetResult, result);
    return stub_dialog_get_result(emuenv.common_dialog, stub_dialog::Kind::PhotoImport, result, 0x28);
}

EXPORT(int, scePhotoImportDialogGetStatus) {
    TRACY_FUNC(scePhotoImportDialogGetStatus);
    return stub_dialog_get_status(emuenv.common_dialog, stub_dialog::Kind::PhotoImport);
}

EXPORT(int, scePhotoImportDialogInit, const void *param) {
    TRACY_FUNC(scePhotoImportDialogInit, param);
    return stub_dialog_init(emuenv.common_dialog, stub_dialog::Kind::PhotoImport, param);
}

EXPORT(int, scePhotoImportDialogTerm) {
    TRACY_FUNC(scePhotoImportDialogTerm);
    return stub_dialog_term(emuenv.common_dialog, stub_dialog::Kind::PhotoImport);
}

EXPORT(int, scePhotoReviewDialogAbort) {
    TRACY_FUNC(scePhotoReviewDialogAbort);
    return stub_dialog_abort(emuenv.common_dialog, stub_dialog::Kind::PhotoReview);
}

EXPORT(int, scePhotoReviewDialogGetResult, void *result) {
    TRACY_FUNC(scePhotoReviewDialogGetResult, result);
    return stub_dialog_get_result(emuenv.common_dialog, stub_dialog::Kind::PhotoReview, result, 0x24);
}

EXPORT(int, scePhotoReviewDialogGetStatus) {
    TRACY_FUNC(scePhotoReviewDialogGetStatus);
    return stub_dialog_get_status(emuenv.common_dialog, stub_dialog::Kind::PhotoReview);
}

EXPORT(int, scePhotoReviewDialogInit, const void *param) {
    TRACY_FUNC(scePhotoReviewDialogInit, param);
    return stub_dialog_init(emuenv.common_dialog, stub_dialog::Kind::PhotoReview, param);
}

EXPORT(int, scePhotoReviewDialogTerm) {
    TRACY_FUNC(scePhotoReviewDialogTerm);
    return stub_dialog_term(emuenv.common_dialog, stub_dialog::Kind::PhotoReview);
}

EXPORT(int, scePspSaveDataDialogContinue) {
    TRACY_FUNC(scePspSaveDataDialogContinue);
    return UNIMPLEMENTED();
}

EXPORT(int, scePspSaveDataDialogGetResult, void *result) {
    TRACY_FUNC(scePspSaveDataDialogGetResult, result);
    return stub_dialog_get_result(emuenv.common_dialog, stub_dialog::Kind::PspSaveData, result, 0);
}

EXPORT(int, scePspSaveDataDialogInit, const void *param) {
    TRACY_FUNC(scePspSaveDataDialogInit, param);
    return stub_dialog_init(emuenv.common_dialog, stub_dialog::Kind::PspSaveData, param);
}

EXPORT(int, scePspSaveDataDialogTerm) {
    TRACY_FUNC(scePspSaveDataDialogTerm);
    return stub_dialog_term(emuenv.common_dialog, stub_dialog::Kind::PspSaveData);
}

EXPORT(int, sceRemoteOSKDialogAbort) {
    TRACY_FUNC(sceRemoteOSKDialogAbort);
    return stub_dialog_abort(emuenv.common_dialog, stub_dialog::Kind::RemoteOsk);
}

EXPORT(int, sceRemoteOSKDialogGetResult, void *result) {
    TRACY_FUNC(sceRemoteOSKDialogGetResult, result);
    return stub_dialog_get_result(emuenv.common_dialog, stub_dialog::Kind::RemoteOsk, result, 0);
}

EXPORT(int, sceRemoteOSKDialogGetStatus) {
    TRACY_FUNC(sceRemoteOSKDialogGetStatus);
    return stub_dialog_get_status(emuenv.common_dialog, stub_dialog::Kind::RemoteOsk);
}

EXPORT(int, sceRemoteOSKDialogInit, const void *param) {
    TRACY_FUNC(sceRemoteOSKDialogInit, param);
    return stub_dialog_init(emuenv.common_dialog, stub_dialog::Kind::RemoteOsk, param);
}

EXPORT(int, sceRemoteOSKDialogTerm) {
    TRACY_FUNC(sceRemoteOSKDialogTerm);
    return stub_dialog_term(emuenv.common_dialog, stub_dialog::Kind::RemoteOsk);
}

EXPORT(int, sceSaveDataDialogAbort) {
    TRACY_FUNC(sceSaveDataDialogAbort);
    if (emuenv.common_dialog.type != SAVEDATA_DIALOG) {
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_IN_USE);
    }

    std::lock_guard<std::recursive_mutex> lock(emuenv.common_dialog.mutex);
    emuenv.common_dialog.savedata.bar_percent = 0;
    emuenv.common_dialog.status = SCE_COMMON_DIALOG_STATUS_FINISHED;
    emuenv.common_dialog.savedata.button_id = SCE_SAVEDATA_DIALOG_BUTTON_ID_INVALID;
    // it stays the dialog in use until the game ends it: the game waits for its status first, in the fixed mode too
    emuenv.common_dialog.substatus = SCE_COMMON_DIALOG_STATUS_RUNNING;
    emuenv.common_dialog.result = SCE_COMMON_DIALOG_RESULT_ABORTED;
    return 0;
}

static void initialize_savedata_vectors(EmuEnvState &emuenv, unsigned int size) {
    emuenv.common_dialog.savedata.icon_texture.resize(size);
    emuenv.common_dialog.savedata.slot_info.resize(size);
    emuenv.common_dialog.savedata.title.resize(size);
    emuenv.common_dialog.savedata.subtitle.resize(size);
    emuenv.common_dialog.savedata.details.resize(size);
    emuenv.common_dialog.savedata.has_date.resize(size);
    emuenv.common_dialog.savedata.date.resize(size);
    emuenv.common_dialog.savedata.icon_buffer.resize(size);
    emuenv.common_dialog.savedata.slot_id.resize(size);
    emuenv.common_dialog.savedata.list_empty_param.resize(size);
}

// The slot the guest just named is the one about to be used: grow the vectors rather than drop it
static bool ensure_slot_index(EmuEnvState &emuenv, const char *export_name) {
    const auto index = emuenv.common_dialog.savedata.selected_save;
    if (index < emuenv.common_dialog.savedata.slot_id.size()
        && index < emuenv.common_dialog.savedata.list_empty_param.size())
        return true;

    if (index >= SCE_SAVEDATA_DIALOG_SLOTLIST_MAXSIZE) {
        LOG_ERROR("{}: selected slot {} exceeds the maximum slot list size", export_name, index);
        return false;
    }

    LOG_WARN("{}: selected slot {} is past the {} slot(s) this dialog was initialised with; resizing",
        export_name, index, emuenv.common_dialog.savedata.slot_id.size());
    initialize_savedata_vectors(emuenv, index + 1);
    return true;
}

static void check_save_file(const uint32_t index, EmuEnvState &emuenv, const char *export_name) {
    emuenv.common_dialog.savedata.title[index].clear();
    emuenv.common_dialog.savedata.subtitle[index].clear();
    emuenv.common_dialog.savedata.icon_texture[index] = {};
    emuenv.common_dialog.savedata.has_date[index] = false;
    emuenv.common_dialog.savedata.slot_info[index].isExist = 0;
    auto &icon_buf_tmp = emuenv.common_dialog.savedata.icon_buffer[index];
    icon_buf_tmp.clear();

    SceUID fd = open_file(emuenv.io, construct_slotparam_path(emuenv.common_dialog.savedata.slot_id[index]).c_str(), SCE_O_RDONLY, emuenv.vita_fs_path, export_name);
    if (fd < 0) {
        auto empty_param = emuenv.common_dialog.savedata.list_empty_param[index];
        if (empty_param) {
            emuenv.common_dialog.savedata.title[index] = empty_param->title ? empty_param->title.get(emuenv.mem) : lang::get(lang::str::new_saved_data);
            const char *iconPath = empty_param->iconPath.get(emuenv.mem);
            SceUChar8 *iconBuf = empty_param->iconBuf.cast<SceUChar8>().get(emuenv.mem);
            const auto iconBufSize = empty_param->iconBufSize;
            if (iconPath && (std::strlen(iconPath) > 0)) {
                auto device = device::get_device(iconPath);
                const auto thumbnail_path = translate_path(empty_param->iconPath.get(emuenv.mem), device, emuenv.io.device_paths);
                vfs::read_file(VitaIoDevice::ux0, icon_buf_tmp, emuenv.vita_fs_path, thumbnail_path);
            } else if (iconBuf && (iconBufSize > 0)) {
                const Address icon_start = empty_param->iconBuf.address();
                if (is_valid_addr_range(emuenv.mem, icon_start, icon_start + iconBufSize - 1)) {
                    icon_buf_tmp.insert(icon_buf_tmp.end(), iconBuf, iconBuf + iconBufSize);
                } else {
                    LOG_WARN("Save slot {} empty-param iconBuf 0x{:X} size 0x{:X} is not mapped - icon skipped", index, icon_start, iconBufSize);
                }
            }
        }
    } else {
        vfs::FileBuffer thumbnail_buffer;
        SceAppUtilSaveDataSlotParam slot_param{};
        read_file(&slot_param, emuenv.io, fd, sizeof(SceAppUtilSaveDataSlotParam), export_name);
        close_file(emuenv.io, fd, export_name);
        emuenv.common_dialog.savedata.slot_info[index].isExist = 1;
        emuenv.common_dialog.savedata.title[index] = slot_param.title;
        emuenv.common_dialog.savedata.subtitle[index] = slot_param.subTitle;
        emuenv.common_dialog.savedata.details[index] = slot_param.detail;
        emuenv.common_dialog.savedata.date[index] = slot_param.modifiedTime;
        emuenv.common_dialog.savedata.has_date[index] = true;
        auto device = device::get_device(slot_param.iconPath);
        auto thumbnail_path = translate_path(slot_param.iconPath, device, emuenv.io.device_paths);
        vfs::read_file(device, thumbnail_buffer, emuenv.vita_fs_path, thumbnail_path);
        icon_buf_tmp = thumbnail_buffer;
    }
}

static void handle_user_message(SceSaveDataDialogUserMessageParam *user_message, EmuEnvState &emuenv) {
    switch (user_message->buttonType) {
    case SCE_SAVEDATA_DIALOG_BUTTON_TYPE_OK:
        emuenv.common_dialog.savedata.btn_num = 1;
        emuenv.common_dialog.savedata.btn[0] = lang::get(lang::str::ok);
        emuenv.common_dialog.savedata.btn_val[0] = SCE_SAVEDATA_DIALOG_BUTTON_ID_OK;
        break;
    case SCE_SAVEDATA_DIALOG_BUTTON_TYPE_YESNO:
        emuenv.common_dialog.savedata.btn_num = 2;
        emuenv.common_dialog.savedata.btn[0] = lang::get(lang::str::no);
        emuenv.common_dialog.savedata.btn_val[0] = SCE_SAVEDATA_DIALOG_BUTTON_ID_NO;
        emuenv.common_dialog.savedata.btn[1] = lang::get(lang::str::yes);
        emuenv.common_dialog.savedata.btn_val[1] = SCE_SAVEDATA_DIALOG_BUTTON_ID_YES;
        break;
    case SCE_SAVEDATA_DIALOG_BUTTON_TYPE_NONE:
        emuenv.common_dialog.savedata.btn_num = 0;
        emuenv.common_dialog.savedata.btn_val[0] = SCE_SAVEDATA_DIALOG_BUTTON_ID_INVALID;
        break;
    }
}

static void handle_error_code(const SceInt32 code, EmuEnvState &emuenv) {
    save_error::fill(emuenv.common_dialog.savedata, code,
        { lang::get(lang::str::could_not_save), lang::get(lang::str::could_not_load), "An error has occurred while deleting.", lang::get(lang::str::ok) });
}

static void handle_sys_message(SceSaveDataDialogSystemMessageParam *sys_message, EmuEnvState &emuenv) {
    switch (sys_message->sysMsgType) {
    case SCE_SAVEDATA_DIALOG_SYSMSG_TYPE_NODATA:
        emuenv.common_dialog.savedata.msg = lang::get(lang::str::no_saved_data);
        emuenv.common_dialog.savedata.btn_num = 1;
        emuenv.common_dialog.savedata.btn[0] = lang::get(lang::str::ok);
        emuenv.common_dialog.savedata.btn_val[0] = SCE_SAVEDATA_DIALOG_BUTTON_ID_OK;
        break;
    case SCE_SAVEDATA_DIALOG_SYSMSG_TYPE_CONFIRM:
        switch (emuenv.common_dialog.savedata.display_type) {
        case SCE_SAVEDATA_DIALOG_TYPE_SAVE:
            emuenv.common_dialog.savedata.msg = lang::get(lang::str::save_the_data);
            break;
        case SCE_SAVEDATA_DIALOG_TYPE_LOAD:
            emuenv.common_dialog.savedata.msg = lang::get(lang::str::load_saved_data);
            break;
        case SCE_SAVEDATA_DIALOG_TYPE_DELETE:
            emuenv.common_dialog.savedata.msg = lang::get(lang::str::delete_saved_data);
            break;
        }
        emuenv.common_dialog.savedata.btn_num = 2;
        emuenv.common_dialog.savedata.btn[0] = lang::get(lang::str::no);
        emuenv.common_dialog.savedata.btn_val[0] = SCE_SAVEDATA_DIALOG_BUTTON_ID_NO;
        emuenv.common_dialog.savedata.btn[1] = lang::get(lang::str::yes);
        emuenv.common_dialog.savedata.btn_val[1] = SCE_SAVEDATA_DIALOG_BUTTON_ID_YES;
        break;
    case SCE_SAVEDATA_DIALOG_SYSMSG_TYPE_OVERWRITE:
        emuenv.common_dialog.savedata.msg = lang::get(lang::str::overwrite_saved_data);
        emuenv.common_dialog.savedata.btn_num = 2;
        emuenv.common_dialog.savedata.btn[0] = lang::get(lang::str::no);
        emuenv.common_dialog.savedata.btn_val[0] = SCE_SAVEDATA_DIALOG_BUTTON_ID_NO;
        emuenv.common_dialog.savedata.btn[1] = lang::get(lang::str::yes);
        emuenv.common_dialog.savedata.btn_val[1] = SCE_SAVEDATA_DIALOG_BUTTON_ID_YES;
        break;
    case SCE_SAVEDATA_DIALOG_SYSMSG_TYPE_NOSPACE:
        emuenv.common_dialog.savedata.msg = fmt::format(fmt::runtime(lang::get(lang::str::not_free_space)), "8000 KB");
        emuenv.common_dialog.savedata.btn_num = 0;
        break;
    case SCE_SAVEDATA_DIALOG_SYSMSG_TYPE_PROGRESS:
        emuenv.common_dialog.savedata.btn_num = 0;
        switch (emuenv.common_dialog.savedata.display_type) {
        case SCE_SAVEDATA_DIALOG_TYPE_SAVE:
            emuenv.common_dialog.savedata.msg = lang::get(lang::str::warning_saving);
            break;
        case SCE_SAVEDATA_DIALOG_TYPE_LOAD:
            emuenv.common_dialog.savedata.msg = lang::get(lang::str::loading);
            break;
        case SCE_SAVEDATA_DIALOG_TYPE_DELETE:
            emuenv.common_dialog.savedata.msg = lang::get(lang::str::please_wait);
            break;
        }
        break;
    case SCE_SAVEDATA_DIALOG_SYSMSG_TYPE_FINISHED:
        switch (emuenv.common_dialog.savedata.display_type) {
        case SCE_SAVEDATA_DIALOG_TYPE_SAVE:
            emuenv.common_dialog.savedata.msg = lang::get(lang::str::saving_complete);
            break;
        case SCE_SAVEDATA_DIALOG_TYPE_LOAD:
            emuenv.common_dialog.savedata.msg = lang::get(lang::str::load_complete);
            break;
        case SCE_SAVEDATA_DIALOG_TYPE_DELETE:
            emuenv.common_dialog.savedata.msg = lang::get(lang::str::deletion_complete);
            break;
        }
        emuenv.common_dialog.savedata.btn_num = 1;
        emuenv.common_dialog.savedata.btn[0] = lang::get(lang::str::ok);
        emuenv.common_dialog.savedata.btn_val[0] = SCE_SAVEDATA_DIALOG_BUTTON_ID_OK;
        break;
    case SCE_SAVEDATA_DIALOG_SYSMSG_TYPE_CONFIRM_CANCEL:
        switch (emuenv.common_dialog.savedata.display_type) {
        case SCE_SAVEDATA_DIALOG_TYPE_SAVE:
            emuenv.common_dialog.savedata.msg = lang::get(lang::str::cancel_saving);
            break;
        case SCE_SAVEDATA_DIALOG_TYPE_LOAD:
            emuenv.common_dialog.savedata.msg = lang::get(lang::str::cancel_loading);
            break;
        case SCE_SAVEDATA_DIALOG_TYPE_DELETE:
            emuenv.common_dialog.savedata.msg = lang::get(lang::str::cancel_deleting);
            break;
        }
        emuenv.common_dialog.savedata.btn_num = 2;
        emuenv.common_dialog.savedata.btn[0] = lang::get(lang::str::no);
        emuenv.common_dialog.savedata.btn_val[0] = SCE_SAVEDATA_DIALOG_BUTTON_ID_NO;
        emuenv.common_dialog.savedata.btn[1] = lang::get(lang::str::yes);
        emuenv.common_dialog.savedata.btn_val[1] = SCE_SAVEDATA_DIALOG_BUTTON_ID_YES;
        break;
    case SCE_SAVEDATA_DIALOG_SYSMSG_TYPE_FILE_CORRUPTED:
        emuenv.common_dialog.savedata.msg = lang::get(lang::str::file_corrupted);
        emuenv.common_dialog.savedata.btn_num = 1;
        emuenv.common_dialog.savedata.btn[0] = lang::get(lang::str::ok);
        emuenv.common_dialog.savedata.btn_val[0] = SCE_SAVEDATA_DIALOG_BUTTON_ID_OK;
        break;
    case SCE_SAVEDATA_DIALOG_SYSMSG_TYPE_NOSPACE_CONTINUABLE:
        emuenv.common_dialog.savedata.msg = fmt::format(fmt::runtime(lang::get(lang::str::could_not_save_dialog)), "8000 KB");
        emuenv.common_dialog.savedata.btn_num = 1;
        emuenv.common_dialog.savedata.btn[0] = lang::get(lang::str::ok);
        emuenv.common_dialog.savedata.btn_val[0] = SCE_SAVEDATA_DIALOG_BUTTON_TYPE_OK;
        break;
    case SCE_SAVEDATE_DIALOG_SYSMSG_TYPE_NODATA_IMPORT:
        emuenv.common_dialog.savedata.msg = "There is no saved data that can be used with this application.\n\
            If the saved data you want to use is on the memory card, select the \"import saved data\" icon on the LiveArea screen.";
        emuenv.common_dialog.savedata.btn_num = 1;
        emuenv.common_dialog.savedata.btn[0] = lang::get(lang::str::ok);
        emuenv.common_dialog.savedata.btn_val[0] = SCE_SAVEDATA_DIALOG_BUTTON_ID_OK;
        break;
    default: break;
    }
}

EXPORT(int, sceSaveDataDialogContinue, const SceSaveDataDialogParam *p) {
    TRACY_FUNC(sceSaveDataDialogContinue, p);
    if (p == nullptr) {
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NULL);
    }

    if (emuenv.common_dialog.type != SAVEDATA_DIALOG || emuenv.common_dialog.status != SCE_COMMON_DIALOG_STATUS_RUNNING) {
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_RUNNING);
    }

    if (emuenv.common_dialog.substatus != SCE_COMMON_DIALOG_STATUS_FINISHED) {
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_FINISHED);
    }

    std::lock_guard<std::recursive_mutex> lock(emuenv.common_dialog.mutex);
    emuenv.common_dialog.status = SCE_COMMON_DIALOG_STATUS_RUNNING;
    emuenv.common_dialog.substatus = SCE_COMMON_DIALOG_STATUS_RUNNING;
    emuenv.common_dialog.savedata.button_id = SCE_SAVEDATA_DIALOG_BUTTON_ID_INVALID;
    emuenv.common_dialog.savedata.has_progress_bar = false;

    SceSaveDataDialogListParam *list_param;
    SceSaveDataDialogUserMessageParam *user_message;
    SceSaveDataDialogSystemMessageParam *sys_message;
    SceSaveDataDialogErrorCodeParam *error_code;
    SceSaveDataDialogProgressBarParam *progress_bar;
    std::vector<SceAppUtilSaveDataSlot> slot_list;
    vfs::FileBuffer thumbnail_buffer;

    emuenv.common_dialog.savedata.mode = p->mode;
    emuenv.common_dialog.savedata.display_type = p->dispType == 0 ? emuenv.common_dialog.savedata.display_type : p->dispType;
    emuenv.common_dialog.savedata.userdata = p->userdata;

    switch (emuenv.common_dialog.savedata.mode) {
    default:
    case SCE_SAVEDATA_DIALOG_MODE_FIXED: {
        emuenv.common_dialog.savedata.mode_to_display = SCE_SAVEDATA_DIALOG_MODE_FIXED;
        const bool slot_valid = ensure_slot_index(emuenv, export_name);
        switch (p->mode) {
        case SCE_SAVEDATA_DIALOG_MODE_USER_MSG:
            user_message = p->userMsgParam.get(emuenv.mem);
            emuenv.common_dialog.savedata.msg = reinterpret_cast<const char *>(user_message->msg.get(emuenv.mem));
            if (slot_valid) {
                emuenv.common_dialog.savedata.slot_id[emuenv.common_dialog.savedata.selected_save] = user_message->targetSlot.id;
                emuenv.common_dialog.savedata.list_empty_param[emuenv.common_dialog.savedata.selected_save] = user_message->targetSlot.emptyParam.get(emuenv.mem);
            }

            handle_user_message(user_message, emuenv);
            break;
        case SCE_SAVEDATA_DIALOG_MODE_SYSTEM_MSG:
            sys_message = p->sysMsgParam.get(emuenv.mem);
            if (slot_valid) {
                emuenv.common_dialog.savedata.slot_id[emuenv.common_dialog.savedata.selected_save] = sys_message->targetSlot.id;
                emuenv.common_dialog.savedata.list_empty_param[emuenv.common_dialog.savedata.selected_save] = sys_message->targetSlot.emptyParam.get(emuenv.mem);
            }

            handle_sys_message(sys_message, emuenv);
            break;
        case SCE_SAVEDATA_DIALOG_MODE_ERROR_CODE:
            error_code = p->errorCodeParam.get(emuenv.mem);
            if (slot_valid) {
                emuenv.common_dialog.savedata.slot_id[emuenv.common_dialog.savedata.selected_save] = error_code->targetSlot.id;
                emuenv.common_dialog.savedata.list_empty_param[emuenv.common_dialog.savedata.selected_save] = error_code->targetSlot.emptyParam.get(emuenv.mem);
            }

            handle_error_code(error_code->errorCode, emuenv);
            break;
        case SCE_SAVEDATA_DIALOG_MODE_PROGRESS_BAR:
            emuenv.common_dialog.savedata.btn_num = 0;
            progress_bar = p->progressBarParam.get(emuenv.mem);
            emuenv.common_dialog.savedata.has_progress_bar = true;
            if (slot_valid) {
                emuenv.common_dialog.savedata.slot_id[emuenv.common_dialog.savedata.selected_save] = progress_bar->targetSlot.id;
                emuenv.common_dialog.savedata.list_empty_param[emuenv.common_dialog.savedata.selected_save] = progress_bar->targetSlot.emptyParam.get(emuenv.mem);
            }
            if (progress_bar->msg) {
                emuenv.common_dialog.savedata.msg = progress_bar->msg.cast<char>().get(emuenv.mem);
            } else {
                switch (progress_bar->sysMsgParam.sysMsgType) {
                case SCE_SAVEDATA_DIALOG_SYSMSG_TYPE_PROGRESS:
                    switch (emuenv.common_dialog.savedata.display_type) {
                    case SCE_SAVEDATA_DIALOG_TYPE_SAVE:
                        emuenv.common_dialog.savedata.msg = lang::get(lang::str::saving);
                        break;
                    case SCE_SAVEDATA_DIALOG_TYPE_LOAD:
                        emuenv.common_dialog.savedata.msg = lang::get(lang::str::loading);
                        break;
                    case SCE_SAVEDATA_DIALOG_TYPE_DELETE:
                        emuenv.common_dialog.savedata.msg = lang::get(lang::str::please_wait);
                        break;
                    }
                    break;
                default:
                    LOG_ERROR("Attempt to continue savedata progress dialog with unknown system message type: {}", log_hex(progress_bar->sysMsgParam.sysMsgType));
                    break;
                }
            }
            break;
        default:
            LOG_ERROR("Attempt to continue savedata dialog with unknown mode: {}", log_hex(p->mode));
            break;
        }
        if (slot_valid)
            check_save_file(emuenv.common_dialog.savedata.selected_save, emuenv, export_name);
        break;
    }
    case SCE_SAVEDATA_DIALOG_MODE_LIST:
        emuenv.common_dialog.savedata.mode_to_display = SCE_SAVEDATA_DIALOG_MODE_LIST;
        list_param = p->listParam.get(emuenv.mem);
        emuenv.common_dialog.savedata.focus_pos = list_param->focusPos;
        emuenv.common_dialog.savedata.focus_id = list_param->focusId;
        if (list_param->slotListSize > 0) {
            emuenv.common_dialog.savedata.slot_list_size = std::min(list_param->slotListSize, emuenv.common_dialog.savedata.slot_list_size);
            slot_list.resize(emuenv.common_dialog.savedata.slot_list_size);
            for (std::uint32_t i = 0; i < emuenv.common_dialog.savedata.slot_list_size; i++) {
                slot_list[i] = list_param->slotList.get(emuenv.mem)[i];
                emuenv.common_dialog.savedata.slot_id[i] = slot_list[i].id;
                emuenv.common_dialog.savedata.list_empty_param[i] = slot_list[i].emptyParam.get(emuenv.mem);
                check_save_file(i, emuenv, export_name);
            }
        }
        break;
    }
    return 0;
}

EXPORT(int, sceSaveDataDialogFinish, const SceSaveDataDialogFinishParam *finishParam) {
    TRACY_FUNC(sceSaveDataDialogFinish, finishParam);
    if (!finishParam) {
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NULL);
    }

    if (emuenv.common_dialog.type != SAVEDATA_DIALOG || emuenv.common_dialog.status != SCE_COMMON_DIALOG_STATUS_RUNNING) {
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_RUNNING);
    }

    if (emuenv.common_dialog.substatus != SCE_COMMON_DIALOG_STATUS_FINISHED) {
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_FINISHED);
    }

    std::lock_guard<std::recursive_mutex> lock(emuenv.common_dialog.mutex);
    emuenv.common_dialog.savedata.bar_percent = 0;
    emuenv.common_dialog.substatus = SCE_COMMON_DIALOG_STATUS_RUNNING;
    emuenv.common_dialog.status = SCE_COMMON_DIALOG_STATUS_FINISHED;
    return 0;
}

EXPORT(SceInt32, sceSaveDataDialogGetResult, SceSaveDataDialogResult *result) {
    TRACY_FUNC(sceSaveDataDialogGetResult, result);
    if (emuenv.common_dialog.type != SAVEDATA_DIALOG)
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_FINISHED);

    if (!result) {
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NULL);
    }

    if (result->reserved[0] != 0) {
        return RET_ERROR(SCE_SAVEDATA_DIALOG_ERROR_PARAM);
    }

    if (emuenv.common_dialog.status == SCE_COMMON_DIALOG_STATUS_FINISHED || emuenv.common_dialog.substatus == SCE_COMMON_DIALOG_STATUS_FINISHED) {
        auto &save_dialog = emuenv.common_dialog.savedata;
        auto result_slotinfo = result->slotInfo.get(emuenv.mem);

        result->mode = save_dialog.mode;
        result->result = emuenv.common_dialog.result;
        result->buttonId = save_dialog.button_id;

        const auto selected = save_dialog.selected_save;
        if (selected < save_dialog.slot_id.size()) {
            result->slotId = save_dialog.slot_id[selected];
        } else if (!save_dialog.slot_id.empty()) {
            LOG_ERROR("{}: selected slot {} is out of range for {} slot(s)", export_name, selected, save_dialog.slot_id.size());
        }
        if (result->slotInfo && selected < save_dialog.slot_info.size()) {
            result_slotinfo->isExist = save_dialog.slot_info[selected].isExist;
            if (result_slotinfo->isExist && result_slotinfo->slotParam.valid(emuenv.mem)) {
                const SceUID fd = open_file(emuenv.io, construct_slotparam_path(save_dialog.slot_id[selected]).c_str(), SCE_O_RDONLY, emuenv.vita_fs_path, export_name);
                if (fd >= 0) {
                    read_file(result_slotinfo->slotParam.get(emuenv.mem), emuenv.io, fd, sizeof(SceAppUtilSaveDataSlotParam), export_name);
                    close_file(emuenv.io, fd, export_name);
                }
            }
        }
        result->userdata = save_dialog.userdata;
        return 0;
    } else {
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_FINISHED);
    }
}

EXPORT(int, sceSaveDataDialogGetStatus) {
    TRACY_FUNC(sceSaveDataDialogGetStatus);
    if ((emuenv.common_dialog.type != SAVEDATA_DIALOG) || ((emuenv.common_dialog.status != SCE_COMMON_DIALOG_STATUS_RUNNING) && (emuenv.common_dialog.substatus != SCE_COMMON_DIALOG_STATUS_RUNNING)))
        return SCE_COMMON_DIALOG_STATUS_NONE;

    return emuenv.common_dialog.status;
}

EXPORT(int, sceSaveDataDialogGetSubStatus) {
    TRACY_FUNC(sceSaveDataDialogGetSubStatus);
    if (emuenv.common_dialog.type != SAVEDATA_DIALOG || emuenv.common_dialog.status != SCE_COMMON_DIALOG_STATUS_RUNNING) {
        return SCE_COMMON_DIALOG_STATUS_NONE;
    }
    return emuenv.common_dialog.substatus;
}

EXPORT(int, sceSaveDataDialogInit, const SceSaveDataDialogParam *p) {
    TRACY_FUNC(sceSaveDataDialogInit, p);
    if (p == nullptr) {
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NULL);
    }

    if (emuenv.common_dialog.type != NO_DIALOG) {
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_BUSY);
    }

    std::lock_guard<std::recursive_mutex> lock(emuenv.common_dialog.mutex);

    emuenv.common_dialog.status = SCE_COMMON_DIALOG_STATUS_RUNNING;
    emuenv.common_dialog.substatus = SCE_COMMON_DIALOG_STATUS_RUNNING;

    SceSaveDataDialogFixedParam *fixed_param;
    SceSaveDataDialogListParam *list_param;
    SceSaveDataDialogUserMessageParam *user_message;
    SceSaveDataDialogSystemMessageParam *sys_message;
    SceSaveDataDialogProgressBarParam *progress_bar;
    std::vector<SceAppUtilSaveDataSlot> slot_list;

    emuenv.common_dialog.savedata = {};

    emuenv.common_dialog.savedata.mode = p->mode;
    emuenv.common_dialog.savedata.mode_to_display = p->mode;
    emuenv.common_dialog.savedata.display_type = p->dispType;
    emuenv.common_dialog.savedata.userdata = p->userdata;

    switch (p->mode) {
    case SCE_SAVEDATA_DIALOG_MODE_FIXED:
        fixed_param = p->fixedParam.get(emuenv.mem);
        initialize_savedata_vectors(emuenv, 1);
        emuenv.common_dialog.savedata.list_empty_param[0] = fixed_param->targetSlot.emptyParam.get(emuenv.mem);
        emuenv.common_dialog.savedata.slot_id[0] = fixed_param->targetSlot.id;
        check_save_file(0, emuenv, export_name);
        emuenv.common_dialog.substatus = SCE_COMMON_DIALOG_STATUS_FINISHED;
        break;
    case SCE_SAVEDATA_DIALOG_MODE_LIST: {
        list_param = p->listParam.get(emuenv.mem);
        const uint32_t slot_list_size = std::min(list_param->slotListSize, (uint32_t)SCE_SAVEDATA_DIALOG_SLOTLIST_MAXSIZE);
        emuenv.common_dialog.savedata.slot_list_size = slot_list_size;
        emuenv.common_dialog.savedata.list_style = list_param->itemStyle;
        emuenv.common_dialog.savedata.focus_pos = list_param->focusPos;
        emuenv.common_dialog.savedata.focus_id = list_param->focusId;

        slot_list.resize(slot_list_size);
        initialize_savedata_vectors(emuenv, slot_list_size);

        if (list_param->listTitle) {
            emuenv.common_dialog.savedata.list_title = list_param->listTitle.cast<char>().get(emuenv.mem);
        } else {
            switch (p->dispType) {
            case SCE_SAVEDATA_DIALOG_TYPE_SAVE:
                emuenv.common_dialog.savedata.list_title = lang::get(lang::str::save_title);
                break;
            case SCE_SAVEDATA_DIALOG_TYPE_LOAD:
                emuenv.common_dialog.savedata.list_title = lang::get(lang::str::load_title);
                break;
            case SCE_SAVEDATA_DIALOG_TYPE_DELETE:
                emuenv.common_dialog.savedata.list_title = lang::get(lang::str::delete_);
                break;
            }
        }

        const std::span slots(list_param->slotList.get(emuenv.mem), slot_list_size);
        const bool has_invalid_id = std::ranges::any_of(slots, [](const SceAppUtilSaveDataSlot &slot) {
            return !save_list::slot_id_allowed(slot.id);
        });

        if (has_invalid_id) {
            // Hardware finishes the sub status with this error and slot id -1
            emuenv.common_dialog.savedata.slot_id[0] = 0xFFFFFFFF;
            emuenv.common_dialog.result = (SceCommonDialogResult)SCE_SAVEDATA_DIALOG_ERROR_PARAM;
            emuenv.common_dialog.substatus = SCE_COMMON_DIALOG_STATUS_FINISHED;
            break;
        }

        for (SceUInt i = 0; i < slot_list_size; i++) {
            slot_list[i] = list_param->slotList.get(emuenv.mem)[i];
            emuenv.common_dialog.savedata.slot_id[i] = slot_list[i].id;
            emuenv.common_dialog.savedata.list_empty_param[i] = slot_list[i].emptyParam.get(emuenv.mem);
            check_save_file(i, emuenv, export_name);
        }

        break;
    }
    case SCE_SAVEDATA_DIALOG_MODE_USER_MSG:
        user_message = p->userMsgParam.get(emuenv.mem);
        initialize_savedata_vectors(emuenv, 1);
        emuenv.common_dialog.savedata.slot_id[0] = user_message->targetSlot.id;
        emuenv.common_dialog.savedata.mode_to_display = SCE_SAVEDATA_DIALOG_MODE_FIXED;
        emuenv.common_dialog.savedata.msg = reinterpret_cast<const char *>(user_message->msg.get(emuenv.mem));
        emuenv.common_dialog.savedata.list_empty_param[0] = user_message->targetSlot.emptyParam.get(emuenv.mem);
        check_save_file(0, emuenv, export_name);

        handle_user_message(user_message, emuenv);
        break;
    case SCE_SAVEDATA_DIALOG_MODE_SYSTEM_MSG:
        sys_message = p->sysMsgParam.get(emuenv.mem);
        initialize_savedata_vectors(emuenv, 1);
        if (p->dispType == 0) {
            emuenv.common_dialog.savedata.slot_id[0] = static_cast<SceAppUtilSaveDataSlotId>(-1);
            emuenv.common_dialog.result = static_cast<SceCommonDialogResult>(SCE_SAVEDATA_DIALOG_ERROR_PARAM);
            // substatus stays RUNNING so GetStatus reports FINISHED, as after sceSaveDataDialogFinish
            emuenv.common_dialog.status = SCE_COMMON_DIALOG_STATUS_FINISHED;
            break;
        }
        emuenv.common_dialog.savedata.slot_id[0] = sys_message->targetSlot.id;
        emuenv.common_dialog.savedata.mode_to_display = SCE_SAVEDATA_DIALOG_MODE_FIXED;
        emuenv.common_dialog.savedata.list_empty_param[0] = sys_message->targetSlot.emptyParam.get(emuenv.mem);
        check_save_file(0, emuenv, export_name);

        handle_sys_message(sys_message, emuenv);
        break;
    case SCE_SAVEDATA_DIALOG_MODE_ERROR_CODE: {
        const auto *error_code = p->errorCodeParam.get(emuenv.mem);
        initialize_savedata_vectors(emuenv, 1);
        emuenv.common_dialog.savedata.slot_id[0] = error_code->targetSlot.id;
        emuenv.common_dialog.savedata.list_empty_param[0] = error_code->targetSlot.emptyParam.get(emuenv.mem);
        check_save_file(0, emuenv, export_name);

        handle_error_code(error_code->errorCode, emuenv);
        break;
    }
    case SCE_SAVEDATA_DIALOG_MODE_PROGRESS_BAR:
        progress_bar = p->progressBarParam.get(emuenv.mem);
        initialize_savedata_vectors(emuenv, 1);
        emuenv.common_dialog.savedata.btn_num = 0;
        emuenv.common_dialog.savedata.slot_id[0] = progress_bar->targetSlot.id;
        emuenv.common_dialog.savedata.has_progress_bar = true;
        emuenv.common_dialog.savedata.list_empty_param[0] = progress_bar->targetSlot.emptyParam.get(emuenv.mem);
        check_save_file(0, emuenv, export_name);

        if (progress_bar->msg.get(emuenv.mem) != nullptr) {
            emuenv.common_dialog.savedata.msg = reinterpret_cast<const char *>(progress_bar->msg.get(emuenv.mem));
        } else {
            switch (progress_bar->sysMsgParam.sysMsgType) {
            case SCE_SAVEDATA_DIALOG_SYSMSG_TYPE_PROGRESS:
                switch (emuenv.common_dialog.savedata.display_type) {
                case SCE_SAVEDATA_DIALOG_TYPE_SAVE:
                    emuenv.common_dialog.savedata.msg = lang::get(lang::str::saving);
                    break;
                case SCE_SAVEDATA_DIALOG_TYPE_LOAD:
                    emuenv.common_dialog.savedata.msg = lang::get(lang::str::loading);
                    break;
                case SCE_SAVEDATA_DIALOG_TYPE_DELETE:
                    emuenv.common_dialog.savedata.msg = lang::get(lang::str::please_wait);
                    break;
                }
                break;
            default:
                LOG_ERROR("Attempt to continue savedata progress dialog with unknown system message type: {}", log_hex(progress_bar->sysMsgParam.sysMsgType));
                break;
            }
        }
        break;
    default:
        LOG_ERROR("Attempt to initialize savedata dialog with unknown mode: {}", log_hex(p->mode));
        // nothing to show: over at once with an error, a window without a button could never be closed
        initialize_savedata_vectors(emuenv, 1);
        emuenv.common_dialog.savedata.slot_id[0] = static_cast<SceAppUtilSaveDataSlotId>(-1);
        emuenv.common_dialog.result = static_cast<SceCommonDialogResult>(SCE_SAVEDATA_DIALOG_ERROR_PARAM);
        emuenv.common_dialog.status = SCE_COMMON_DIALOG_STATUS_FINISHED;
        break;
    }
    emuenv.common_dialog.type = SAVEDATA_DIALOG;
    emuenv.common_dialog.opened++;
    return 0;
}

EXPORT(int, sceSaveDataDialogProgressBarInc, SceSaveDataDialogProgressBarTarget target, SceUInt32 delta) {
    TRACY_FUNC(sceSaveDataDialogProgressBarInc, target, delta);
    if (emuenv.common_dialog.savedata.mode != SCE_SAVEDATA_DIALOG_MODE_PROGRESS_BAR) {
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_SUPPORTED);
    }

    if (emuenv.common_dialog.status != SCE_COMMON_DIALOG_STATUS_RUNNING && emuenv.common_dialog.substatus != SCE_COMMON_DIALOG_STATUS_RUNNING) {
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_RUNNING);
    }

    std::lock_guard<std::recursive_mutex> lock(emuenv.common_dialog.mutex);
    emuenv.common_dialog.savedata.bar_percent += delta;
    if (emuenv.common_dialog.savedata.bar_percent >= 100) {
        emuenv.common_dialog.savedata.bar_percent = 100;
    }
    return 0;
}

EXPORT(int, sceSaveDataDialogProgressBarSetValue, SceSaveDataDialogProgressBarTarget target, SceUInt32 rate) {
    TRACY_FUNC(sceSaveDataDialogProgressBarSetValue, target, rate);
    if (emuenv.common_dialog.savedata.mode != SCE_SAVEDATA_DIALOG_MODE_PROGRESS_BAR) {
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_SUPPORTED);
    }

    if (emuenv.common_dialog.status != SCE_COMMON_DIALOG_STATUS_RUNNING && emuenv.common_dialog.substatus != SCE_COMMON_DIALOG_STATUS_RUNNING) {
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_RUNNING);
    }

    std::lock_guard<std::recursive_mutex> lock(emuenv.common_dialog.mutex);
    emuenv.common_dialog.savedata.bar_percent = rate;
    if (emuenv.common_dialog.savedata.bar_percent >= 100) {
        emuenv.common_dialog.savedata.bar_percent = 100;
    }
    return 0;
}

EXPORT(int, sceSaveDataDialogSubClose) {
    TRACY_FUNC(sceSaveDataDialogSubClose);
    if (emuenv.common_dialog.substatus != SCE_COMMON_DIALOG_STATUS_RUNNING) {
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_RUNNING);
    }

    std::lock_guard<std::recursive_mutex> lock(emuenv.common_dialog.mutex);
    emuenv.common_dialog.substatus = SCE_COMMON_DIALOG_STATUS_FINISHED;
    emuenv.common_dialog.result = SCE_COMMON_DIALOG_RESULT_OK;
    emuenv.common_dialog.savedata.button_id = SCE_SAVEDATA_DIALOG_BUTTON_ID_INVALID;
    return 0;
}

EXPORT(int, sceSaveDataDialogTerm) {
    TRACY_FUNC(sceSaveDataDialogTerm);
    if (emuenv.common_dialog.type != SAVEDATA_DIALOG) {
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_IN_USE);
    }

    if (emuenv.common_dialog.status != SCE_COMMON_DIALOG_STATUS_FINISHED) {
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_NOT_FINISHED);
    }

    std::lock_guard<std::recursive_mutex> lock(emuenv.common_dialog.mutex);
    emuenv.common_dialog.savedata.bar_percent = 0;
    emuenv.common_dialog.status = SCE_COMMON_DIALOG_STATUS_NONE;
    emuenv.common_dialog.type = NO_DIALOG;
    return 0;
}

EXPORT(int, sceStoreCheckoutDialogAbort) {
    TRACY_FUNC(sceStoreCheckoutDialogAbort);
    return stub_dialog_abort(emuenv.common_dialog, stub_dialog::Kind::StoreCheckout);
}

EXPORT(int, sceStoreCheckoutDialogGetResult, void *result) {
    TRACY_FUNC(sceStoreCheckoutDialogGetResult, result);
    return stub_dialog_get_result(emuenv.common_dialog, stub_dialog::Kind::StoreCheckout, result, 0);
}

EXPORT(int, sceStoreCheckoutDialogGetStatus) {
    TRACY_FUNC(sceStoreCheckoutDialogGetStatus);
    return stub_dialog_get_status(emuenv.common_dialog, stub_dialog::Kind::StoreCheckout);
}

EXPORT(int, sceStoreCheckoutDialogInit, const void *param) {
    TRACY_FUNC(sceStoreCheckoutDialogInit, param);
    return stub_dialog_init(emuenv.common_dialog, stub_dialog::Kind::StoreCheckout, param);
}

EXPORT(int, sceStoreCheckoutDialogTerm) {
    TRACY_FUNC(sceStoreCheckoutDialogTerm);
    return stub_dialog_term(emuenv.common_dialog, stub_dialog::Kind::StoreCheckout);
}

EXPORT(int, sceTwDialogAbort) {
    TRACY_FUNC(sceTwDialogAbort);
    return stub_dialog_abort(emuenv.common_dialog, stub_dialog::Kind::Twitter);
}

EXPORT(int, sceTwDialogGetResult, void *result) {
    TRACY_FUNC(sceTwDialogGetResult, result);
    return stub_dialog_get_result(emuenv.common_dialog, stub_dialog::Kind::Twitter, result, 0);
}

EXPORT(int, sceTwDialogGetStatus) {
    TRACY_FUNC(sceTwDialogGetStatus);
    return stub_dialog_get_status(emuenv.common_dialog, stub_dialog::Kind::Twitter);
}

EXPORT(int, sceTwDialogInit, const void *param) {
    TRACY_FUNC(sceTwDialogInit, param);
    return stub_dialog_init(emuenv.common_dialog, stub_dialog::Kind::Twitter, param);
}

EXPORT(int, sceTwDialogTerm) {
    TRACY_FUNC(sceTwDialogTerm);
    return stub_dialog_term(emuenv.common_dialog, stub_dialog::Kind::Twitter);
}

EXPORT(int, sceTwLoginDialogAbort) {
    TRACY_FUNC(sceTwLoginDialogAbort);
    return stub_dialog_abort(emuenv.common_dialog, stub_dialog::Kind::TwitterLogin);
}

EXPORT(int, sceTwLoginDialogGetResult, void *result) {
    TRACY_FUNC(sceTwLoginDialogGetResult, result);
    return stub_dialog_get_result(emuenv.common_dialog, stub_dialog::Kind::TwitterLogin, result, 0);
}

EXPORT(int, sceTwLoginDialogGetStatus) {
    TRACY_FUNC(sceTwLoginDialogGetStatus);
    return stub_dialog_get_status(emuenv.common_dialog, stub_dialog::Kind::TwitterLogin);
}

EXPORT(int, sceTwLoginDialogTerm) {
    TRACY_FUNC(sceTwLoginDialogTerm);
    return stub_dialog_term(emuenv.common_dialog, stub_dialog::Kind::TwitterLogin);
}

EXPORT(int, sceVideoImportDialogAbort) {
    TRACY_FUNC(sceVideoImportDialogAbort);
    return stub_dialog_abort(emuenv.common_dialog, stub_dialog::Kind::VideoImport);
}

EXPORT(int, sceVideoImportDialogGetResult, void *result) {
    TRACY_FUNC(sceVideoImportDialogGetResult, result);
    return stub_dialog_get_result(emuenv.common_dialog, stub_dialog::Kind::VideoImport, result, 0);
}

EXPORT(int, sceVideoImportDialogGetStatus) {
    TRACY_FUNC(sceVideoImportDialogGetStatus);
    return stub_dialog_get_status(emuenv.common_dialog, stub_dialog::Kind::VideoImport);
}

EXPORT(int, sceVideoImportDialogInit, const void *param) {
    TRACY_FUNC(sceVideoImportDialogInit, param);
    return stub_dialog_init(emuenv.common_dialog, stub_dialog::Kind::VideoImport, param);
}

EXPORT(int, sceVideoImportDialogTerm) {
    TRACY_FUNC(sceVideoImportDialogTerm);
    return stub_dialog_term(emuenv.common_dialog, stub_dialog::Kind::VideoImport);
}
