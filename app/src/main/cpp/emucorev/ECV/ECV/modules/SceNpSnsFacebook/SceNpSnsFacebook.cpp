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

#include <util/tracy.h>
TRACY_MODULE_NAME(SceNpSnsFacebook);

// There is no account to ask for: the library starts and makes requests, a request for the token fails. The library gives this code for
// every failure of the account service that has no code of its own (np_sns_facebook.suprx).
constexpr uint32_t SCE_NP_SNS_FACEBOOK_ERROR_UNKNOWN = 0x80552601;

EXPORT(int, sceNpSnsFacebookAbortRequest, SceInt32 reqId) {
    TRACY_FUNC(sceNpSnsFacebookAbortRequest, reqId);
    return 0;
}

EXPORT(int, sceNpSnsFacebookCreateRequest) {
    TRACY_FUNC(sceNpSnsFacebookCreateRequest);
    return 1; // the id: a zero would be no request
}

EXPORT(int, sceNpSnsFacebookDeleteRequest, SceInt32 reqId) {
    TRACY_FUNC(sceNpSnsFacebookDeleteRequest, reqId);
    return 0;
}

EXPORT(int, sceNpSnsFacebookGetAccessToken, SceInt32 reqId) {
    TRACY_FUNC(sceNpSnsFacebookGetAccessToken, reqId);
    return RET_ERROR(SCE_NP_SNS_FACEBOOK_ERROR_UNKNOWN);
}

EXPORT(int, sceNpSnsFacebookGetLongAccessToken, SceInt32 reqId) {
    TRACY_FUNC(sceNpSnsFacebookGetLongAccessToken, reqId);
    return RET_ERROR(SCE_NP_SNS_FACEBOOK_ERROR_UNKNOWN);
}

EXPORT(int, sceNpSnsFacebookInit) {
    TRACY_FUNC(sceNpSnsFacebookInit);
    return 0;
}

EXPORT(int, sceNpSnsFacebookTerm) {
    TRACY_FUNC(sceNpSnsFacebookTerm);
    return 0;
}
