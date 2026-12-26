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

#include <util/tracy.h>
TRACY_MODULE_NAME(SceNpWebApiCommonDialog);

EXPORT(int, sceGameCustomDataDialogAbort) {
    TRACY_FUNC(sceGameCustomDataDialogAbort);
    return stub_dialog_abort(emuenv.common_dialog, stub_dialog::Kind::GameCustomData);
}

EXPORT(int, sceGameCustomDataDialogGetResult, void *result) {
    TRACY_FUNC(sceGameCustomDataDialogGetResult, result);
    return stub_dialog_get_result(emuenv.common_dialog, stub_dialog::Kind::GameCustomData, result, 0);
}

EXPORT(int, sceGameCustomDataDialogGetStatus) {
    TRACY_FUNC(sceGameCustomDataDialogGetStatus);
    return stub_dialog_get_status(emuenv.common_dialog, stub_dialog::Kind::GameCustomData);
}

EXPORT(int, sceGameCustomDataDialogInit, const void *param) {
    TRACY_FUNC(sceGameCustomDataDialogInit, param);
    return stub_dialog_init(emuenv.common_dialog, stub_dialog::Kind::GameCustomData, param);
}

EXPORT(int, sceGameCustomDataDialogTerm) {
    TRACY_FUNC(sceGameCustomDataDialogTerm);
    return stub_dialog_term(emuenv.common_dialog, stub_dialog::Kind::GameCustomData);
}

EXPORT(int, sceInvitationDialogAbort) {
    TRACY_FUNC(sceInvitationDialogAbort);
    return stub_dialog_abort(emuenv.common_dialog, stub_dialog::Kind::Invitation);
}

EXPORT(int, sceInvitationDialogGetResult, void *result) {
    TRACY_FUNC(sceInvitationDialogGetResult, result);
    return stub_dialog_get_result(emuenv.common_dialog, stub_dialog::Kind::Invitation, result, 0);
}

EXPORT(int, sceInvitationDialogGetStatus) {
    TRACY_FUNC(sceInvitationDialogGetStatus);
    return stub_dialog_get_status(emuenv.common_dialog, stub_dialog::Kind::Invitation);
}

EXPORT(int, sceInvitationDialogInit, const void *param) {
    TRACY_FUNC(sceInvitationDialogInit, param);
    return stub_dialog_init(emuenv.common_dialog, stub_dialog::Kind::Invitation, param);
}

EXPORT(int, sceInvitationDialogTerm) {
    TRACY_FUNC(sceInvitationDialogTerm);
    return stub_dialog_term(emuenv.common_dialog, stub_dialog::Kind::Invitation);
}
