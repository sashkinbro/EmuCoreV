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

#include <io/state.h>
#include <kernel/state.h>
#include <np/common.h>
#include <np/state.h>

#include <algorithm>
#include <mutex>

#include <util/tracy.h>
TRACY_MODULE_NAME(SceNpCommon);

enum SceNpUtilErrorCode {
    SCE_NP_UTIL_Ok = 0x0,
    SCE_NP_UTIL_ERROR_INVALID_ARGUMENT = 0x80550601,
    SCE_NP_UTIL_ERROR_INVALID_NP_ID = 0x80550605,
    SCE_NP_UTIL_ERROR_NOT_MATCH = 0x80550609,
};

// Offline answer of the ticket request: there is no PSN session, so no ticket can be issued.
// PROVISIONAL value: the real SCE_NP_AUTH error for "not signed in" was not recovered; any negative result tells a game that the
// request failed and sends it down its offline path, which is all they test.
constexpr int SCE_NP_AUTH_ERROR_OFFLINE = static_cast<int>(0x80550703);

EXPORT(int, sceNpAuthAbortRequest, int requestId) {
    TRACY_FUNC(sceNpAuthAbortRequest, requestId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    std::erase_if(emuenv.np.offline.auth_requests, [requestId](const auto &r) { return r.id == requestId; });
    return 0;
}

struct SceNpAuthRequestParameter {
    SceSize size;
    uint32_t version;
    Ptr<const char> serviceId;
    Ptr<const void> cookie;
    SceSize cookieSize;
    Ptr<const char> entitlementId;
    SceUInt32 consumedCount;
    Ptr<void> ticketCb; // int (*ticketCb)(SceNpAuthRequestId, int, void *);
    Ptr<void> cbArg;
};

EXPORT(int, sceNpAuthCreateStartRequest, const SceNpAuthRequestParameter *param) {
    TRACY_FUNC(sceNpAuthCreateStartRequest, param);
    if (!param)
        return RET_ERROR(0x80550003); // SCE_NP_ERROR_INVALID_ARGUMENT
    // The request is created and failed offline: the ticket callback gets the error from sceNpCheckCallback, like the real
    // asynchronous callback (a game polls sceNpCheckCallback on its own thread), never inside this call.
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    if (!emuenv.np.inited)
        return RET_ERROR(0x80550002); // SCE_NP_ERROR_NOT_INITIALIZED
    const int32_t id = emuenv.np.offline.auth_next_request_id++;
    if (param->ticketCb)
        emuenv.np.offline.auth_requests.push_back({ id, param->ticketCb.address(), param->cbArg.address() });
    return id;
}

EXPORT(int, sceNpAuthDestroyRequest, int requestId) {
    TRACY_FUNC(sceNpAuthDestroyRequest, requestId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    std::erase_if(emuenv.np.offline.auth_requests, [requestId](const auto &r) { return r.id == requestId; });
    return 0;
}

EXPORT(int, sceNpAuthGetEntitlementById) {
    TRACY_FUNC(sceNpAuthGetEntitlementById);
    // A look into a ticket, and there never was one (see sceNpAuthCreateStartRequest)
    return RET_ERROR(0x80550603);
}

EXPORT(int, sceNpAuthGetEntitlementByIdPrefix) {
    TRACY_FUNC(sceNpAuthGetEntitlementByIdPrefix);
    // A look into a ticket, and there never was one (see sceNpAuthCreateStartRequest)
    return RET_ERROR(0x80550603);
}

EXPORT(int, sceNpAuthGetEntitlementIdList) {
    TRACY_FUNC(sceNpAuthGetEntitlementIdList);
    // A look into a ticket, and there never was one (see sceNpAuthCreateStartRequest)
    return RET_ERROR(0x80550603);
}

EXPORT(int, sceNpAuthGetTicket) {
    TRACY_FUNC(sceNpAuthGetTicket);
    // No ticket exists offline (see sceNpAuthCreateStartRequest).
    return RET_ERROR(SCE_NP_AUTH_ERROR_OFFLINE);
}

EXPORT(int, sceNpAuthGetTicketParam) {
    TRACY_FUNC(sceNpAuthGetTicketParam);
    // A look into a ticket, and there never was one (see sceNpAuthCreateStartRequest)
    return RET_ERROR(0x80550603);
}

EXPORT(int, sceNpAuthInit) {
    TRACY_FUNC(sceNpAuthInit);
    return 0;
}

EXPORT(int, sceNpAuthTerm) {
    TRACY_FUNC(sceNpAuthTerm);
    return 0;
}

EXPORT(int, sceNpCmpNpId, np::SceNpId *npid1, np::SceNpId *npid2) {
    TRACY_FUNC(sceNpCmpNpId, npid1, npid2);

    if (npid1 == nullptr || npid2 == nullptr)
        return SCE_NP_UTIL_ERROR_INVALID_ARGUMENT;
    if (!npid1->isIdValid || !npid2->isIdValid)
        return SCE_NP_UTIL_ERROR_INVALID_NP_ID;
    if (std::strncmp(npid1->handle.data, npid2->handle.data, SCE_NP_ONLINEID_MAX_LENGTH) != 0)
        return SCE_NP_UTIL_ERROR_NOT_MATCH;

    if (std::memcmp(npid1->opt.unknown, npid2->opt.unknown, 4) != 0)
        return SCE_NP_UTIL_ERROR_NOT_MATCH;

    if (npid1->opt.platformType[0] == 0 && npid2->opt.platformType[0] == 0)
        return SCE_NP_UTIL_Ok;
    if (std::memcmp(&npid1->opt.platformType, &npid2->opt.platformType, 4) != 0)
        return SCE_NP_UTIL_ERROR_NOT_MATCH;

    return SCE_NP_UTIL_Ok;
}

EXPORT(int, sceNpCmpNpIdInOrder) {
    TRACY_FUNC(sceNpCmpNpIdInOrder);
    return UNIMPLEMENTED();
}

EXPORT(int, sceNpCmpOnlineId) {
    TRACY_FUNC(sceNpCmpOnlineId);
    return UNIMPLEMENTED();
}

EXPORT(int, sceNpCommonBase64Encode) {
    TRACY_FUNC(sceNpCommonBase64Encode);
    return UNIMPLEMENTED();
}

EXPORT(int, sceNpCommonFreeNpServerName) {
    TRACY_FUNC(sceNpCommonFreeNpServerName);
    return UNIMPLEMENTED();
}

EXPORT(int, sceNpCommonGetNpEnviroment) {
    TRACY_FUNC(sceNpCommonGetNpEnviroment);
    return UNIMPLEMENTED();
}

EXPORT(int, sceNpCommonGetSystemSwVersion) {
    TRACY_FUNC(sceNpCommonGetSystemSwVersion);
    return UNIMPLEMENTED();
}

EXPORT(int, sceNpCommonMallocNpServerName) {
    TRACY_FUNC(sceNpCommonMallocNpServerName);
    return UNIMPLEMENTED();
}

EXPORT(int, sceNpGetPlatformType) {
    TRACY_FUNC(sceNpGetPlatformType);
    return UNIMPLEMENTED();
}

EXPORT(int, sceNpSetPlatformType) {
    TRACY_FUNC(sceNpSetPlatformType);
    return UNIMPLEMENTED();
}
