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

#include "../SceNpScore/offline_answer.h"

#include <util/tracy.h>
TRACY_MODULE_NAME(SceNpTus);

enum SceNpCommunityServerErrorCode : uint32_t {
    SCE_NP_COMMUNITY_SERVER_ERROR_BAD_REQUEST = 0x80550801,
    SCE_NP_COMMUNITY_SERVER_ERROR_INVALID_TICKET = 0x80550802,
    SCE_NP_COMMUNITY_SERVER_ERROR_INVALID_SIGNATURE = 0x80550803,
    SCE_NP_COMMUNITY_SERVER_ERROR_INVALID_NPID = 0x80550805,
    SCE_NP_COMMUNITY_SERVER_ERROR_FORBIDDEN = 0x80550806,
    SCE_NP_COMMUNITY_SERVER_ERROR_INTERNAL_SERVER_ERROR = 0x80550807,
    SCE_NP_COMMUNITY_SERVER_ERROR_VERSION_NOT_SUPPORTED = 0x80550808,
    SCE_NP_COMMUNITY_SERVER_ERROR_SERVICE_UNAVAILABLE = 0x80550809,
    SCE_NP_COMMUNITY_SERVER_ERROR_PLAYER_BANNED = 0x8055080a,
    SCE_NP_COMMUNITY_SERVER_ERROR_CENSORED = 0x8055080b,
    SCE_NP_COMMUNITY_SERVER_ERROR_RANKING_RECORD_FORBIDDEN = 0x8055080c,
    SCE_NP_COMMUNITY_SERVER_ERROR_USER_PROFILE_NOT_FOUND = 0x8055080d,
    SCE_NP_COMMUNITY_SERVER_ERROR_UPLOADER_DATA_NOT_FOUND = 0x8055080e,
    SCE_NP_COMMUNITY_SERVER_ERROR_QUOTA_MASTER_NOT_FOUND = 0x8055080f,
    SCE_NP_COMMUNITY_SERVER_ERROR_RANKING_TITLE_NOT_FOUND = 0x80550810,
    SCE_NP_COMMUNITY_SERVER_ERROR_BLACKLISTED_USER_ID = 0x80550811,
    SCE_NP_COMMUNITY_SERVER_ERROR_GAME_RANKING_NOT_FOUND = 0x80550812,
    SCE_NP_COMMUNITY_SERVER_ERROR_RANKING_STORE_NOT_FOUND = 0x80550814,
    SCE_NP_COMMUNITY_SERVER_ERROR_NOT_BEST_SCORE = 0x80550815,
    SCE_NP_COMMUNITY_SERVER_ERROR_LATEST_UPDATE_NOT_FOUND = 0x80550816,
    SCE_NP_COMMUNITY_SERVER_ERROR_RANKING_BOARD_MASTER_NOT_FOUND = 0x80550817,
    SCE_NP_COMMUNITY_SERVER_ERROR_RANKING_GAME_DATA_MASTER_NOT_FOUND = 0x80550818,
    SCE_NP_COMMUNITY_SERVER_ERROR_INVALID_ANTICHEAT_DATA = 0x80550819,
    SCE_NP_COMMUNITY_SERVER_ERROR_TOO_LARGE_DATA = 0x8055081a,
    SCE_NP_COMMUNITY_SERVER_ERROR_NO_SUCH_USER_NPID = 0x8055081b,
    SCE_NP_COMMUNITY_SERVER_ERROR_INVALID_ENVIRONMENT = 0x8055081d,
    SCE_NP_COMMUNITY_SERVER_ERROR_INVALID_ONLINE_NAME_CHARACTER = 0x8055081f,
    SCE_NP_COMMUNITY_SERVER_ERROR_INVALID_ONLINE_NAME_LENGTH = 0x80550820,
    SCE_NP_COMMUNITY_SERVER_ERROR_INVALID_ABOUT_ME_CHARACTER = 0x80550821,
    SCE_NP_COMMUNITY_SERVER_ERROR_INVALID_ABOUT_ME_LENGTH = 0x80550822,
    SCE_NP_COMMUNITY_SERVER_ERROR_INVALID_SCORE = 0x80550823,
    SCE_NP_COMMUNITY_SERVER_ERROR_OVER_THE_RANKING_LIMIT = 0x80550824,
    SCE_NP_COMMUNITY_SERVER_ERROR_FAIL_TO_CREATE_SIGNATURE = 0x80550826,
    SCE_NP_COMMUNITY_SERVER_ERROR_RANKING_MASTER_INFO_NOT_FOUND = 0x80550827,
    SCE_NP_COMMUNITY_SERVER_ERROR_OVER_THE_GAME_DATA_LIMIT = 0x80550828,
    SCE_NP_COMMUNITY_SERVER_ERROR_SELF_DATA_NOT_FOUND = 0x8055082a,
    SCE_NP_COMMUNITY_SERVER_ERROR_USER_NOT_ASSIGNED = 0x8055082b,
    SCE_NP_COMMUNITY_SERVER_ERROR_GAME_DATA_ALREADY_EXISTS = 0x8055082c,
    SCE_NP_COMMUNITY_SERVER_ERROR_MATCHING_BEFORE_SERVICE = 0x805508a0,
    SCE_NP_COMMUNITY_SERVER_ERROR_MATCHING_END_OF_SERVICE = 0x805508a1,
    SCE_NP_COMMUNITY_SERVER_ERROR_MATCHING_MAINTENANCE = 0x805508a2,
    SCE_NP_COMMUNITY_SERVER_ERROR_RANKING_BEFORE_SERVICE = 0x805508a3,
    SCE_NP_COMMUNITY_SERVER_ERROR_RANKING_END_OF_SERVICE = 0x805508a4,
    SCE_NP_COMMUNITY_SERVER_ERROR_RANKING_MAINTENANCE = 0x805508a5,
    SCE_NP_COMMUNITY_SERVER_ERROR_NO_SUCH_TITLE = 0x805508a6,
    SCE_NP_COMMUNITY_SERVER_ERROR_UNSPECIFIED = 0x805508ff
};

enum SceNpCommunityErrorCode : uint32_t {
    SCE_NP_COMMUNITY_ERROR_ALREADY_INITIALIZED = 0x80550701,
    SCE_NP_COMMUNITY_ERROR_NOT_INITIALIZED = 0x80550702,
    SCE_NP_COMMUNITY_ERROR_OUT_OF_MEMORY = 0x80550703,
    SCE_NP_COMMUNITY_ERROR_INVALID_ARGUMENT = 0x80550704,
    SCE_NP_COMMUNITY_ERROR_NO_LOGIN = 0x80550705,
    SCE_NP_COMMUNITY_ERROR_TOO_MANY_OBJECTS = 0x80550706,
    SCE_NP_COMMUNITY_ERROR_ABORTED = 0x80550707,
    SCE_NP_COMMUNITY_ERROR_BAD_RESPONSE = 0x80550708,
    SCE_NP_COMMUNITY_ERROR_BODY_TOO_LARGE = 0x80550709,
    SCE_NP_COMMUNITY_ERROR_HTTP_SERVER = 0x8055070a,
    SCE_NP_COMMUNITY_ERROR_INVALID_SIGNATURE = 0x8055070b,
    SCE_NP_COMMUNITY_ERROR_INSUFFICIENT_ARGUMENT = 0x8055070c,
    SCE_NP_COMMUNITY_ERROR_UNKNOWN_TYPE = 0x8055070d,
    SCE_NP_COMMUNITY_ERROR_INVALID_ID = 0x8055070e,
    SCE_NP_COMMUNITY_ERROR_INVALID_ONLINE_ID = 0x8055070f,
    SCE_NP_COMMUNITY_ERROR_CONNECTION_HANDLE_ALREADY_EXISTS = 0x80550710,
    SCE_NP_COMMUNITY_ERROR_INVALID_TYPE = 0x80550711,
    SCE_NP_COMMUNITY_ERROR_TRANSACTION_ALREADY_END = 0x80550712,
    SCE_NP_COMMUNITY_ERROR_INVALID_PARTITION = 0x80550713,
    SCE_NP_COMMUNITY_ERROR_INVALID_ALIGNMENT = 0x80550714,
    SCE_NP_COMMUNITY_ERROR_CLIENT_HANDLE_ALREADY_EXISTS = 0x80550715,
    SCE_NP_COMMUNITY_ERROR_NO_RESOURCE = 0x80550716
};

EXPORT(int, sceNpTssGetData, SceInt32 reqId) {
    TRACY_FUNC(sceNpTssGetData, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpTssGetDataAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpTssGetDataAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpTssGetDataNoLimit, SceInt32 reqId) {
    TRACY_FUNC(sceNpTssGetDataNoLimit, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpTssGetDataNoLimitAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpTssGetDataNoLimitAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpTssGetSmallStorage, SceInt32 requestId, char *pBuffer, SceSize bSize, SceSize *contentLength, void *optionPtr) {
    std::string buffer = "";
    strcpy(pBuffer, buffer.c_str());
    *contentLength = buffer.size();

    // TSS files come from PSN and are unavailable unless dumped
    LOG_WARN_ONCE("Stubbed {} import called. ({})", export_name, "Returning empty string w/ NO_RESOURCE for TSS Content");
    return SCE_NP_COMMUNITY_ERROR_NO_RESOURCE;
}

EXPORT(int, sceNpTssGetSmallStorageAsync, SceInt32 requestId, char *pBuffer, SceSize bSize, SceSize *contentLength, void *optionPtr) {
    std::string buffer = "";
    strcpy(pBuffer, buffer.c_str());
    *contentLength = buffer.size();

    // TSS files come from PSN and are unavailable unless dumped
    LOG_WARN_ONCE("Stubbed {} import called. ({})", export_name, "Returning empty string w/ NO_RESOURCE for TSS Content");
    return SCE_NP_COMMUNITY_ERROR_NO_RESOURCE;
}

EXPORT(int, sceNpTssGetStorage, SceInt32 reqId) {
    TRACY_FUNC(sceNpTssGetStorage, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpTssGetStorageAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpTssGetStorageAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpTusAbortRequest, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusAbortRequest, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.abort(reqId));
}

EXPORT(int, sceNpTusAddAndGetVariable, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusAddAndGetVariable, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpTusAddAndGetVariableAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusAddAndGetVariableAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpTusAddAndGetVariableVUser, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusAddAndGetVariableVUser, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpTusAddAndGetVariableVUserAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusAddAndGetVariableVUserAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpTusChangeModeForOtherSaveDataOwners) {
    TRACY_FUNC(sceNpTusChangeModeForOtherSaveDataOwners);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.inited ? 0 : static_cast<int>(np::COMMUNITY_NOT_INITIALIZED));
}

EXPORT(int, sceNpTusCreateRequest, SceInt32 titleCtxId) {
    TRACY_FUNC(sceNpTusCreateRequest, titleCtxId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.create_request(titleCtxId));
}

EXPORT(int, sceNpTusCreateTitleCtx) {
    TRACY_FUNC(sceNpTusCreateTitleCtx);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.create_context());
}

EXPORT(int, sceNpTusDeleteMultiSlotData, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusDeleteMultiSlotData, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpTusDeleteMultiSlotDataAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusDeleteMultiSlotDataAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpTusDeleteMultiSlotDataVUser, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusDeleteMultiSlotDataVUser, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpTusDeleteMultiSlotDataVUserAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusDeleteMultiSlotDataVUserAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpTusDeleteMultiSlotVariable, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusDeleteMultiSlotVariable, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpTusDeleteMultiSlotVariableAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusDeleteMultiSlotVariableAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpTusDeleteMultiSlotVariableVUser, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusDeleteMultiSlotVariableVUser, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpTusDeleteMultiSlotVariableVUserAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusDeleteMultiSlotVariableVUserAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpTusDeleteRequest, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusDeleteRequest, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.delete_request(reqId));
}

EXPORT(int, sceNpTusDeleteTitleCtx, SceInt32 titleCtxId) {
    TRACY_FUNC(sceNpTusDeleteTitleCtx, titleCtxId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.delete_context(titleCtxId));
}

EXPORT(int, sceNpTusGetData, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusGetData, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpTusGetDataAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusGetDataAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpTusGetDataVUser, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusGetDataVUser, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpTusGetDataVUserAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusGetDataVUserAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpTusGetFriendsDataStatus, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusGetFriendsDataStatus, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpTusGetFriendsDataStatusAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusGetFriendsDataStatusAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpTusGetFriendsVariable, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusGetFriendsVariable, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpTusGetFriendsVariableAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusGetFriendsVariableAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpTusGetMultiSlotDataStatus, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusGetMultiSlotDataStatus, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpTusGetMultiSlotDataStatusAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusGetMultiSlotDataStatusAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpTusGetMultiSlotDataStatusVUser, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusGetMultiSlotDataStatusVUser, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpTusGetMultiSlotDataStatusVUserAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusGetMultiSlotDataStatusVUserAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpTusGetMultiSlotVariable, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusGetMultiSlotVariable, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpTusGetMultiSlotVariableAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusGetMultiSlotVariableAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpTusGetMultiSlotVariableVUser, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusGetMultiSlotVariableVUser, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpTusGetMultiSlotVariableVUserAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusGetMultiSlotVariableVUserAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpTusGetMultiUserDataStatus, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusGetMultiUserDataStatus, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpTusGetMultiUserDataStatusAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusGetMultiUserDataStatusAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpTusGetMultiUserDataStatusVUser, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusGetMultiUserDataStatusVUser, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpTusGetMultiUserDataStatusVUserAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusGetMultiUserDataStatusVUserAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpTusGetMultiUserVariable, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusGetMultiUserVariable, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpTusGetMultiUserVariableAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusGetMultiUserVariableAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpTusGetMultiUserVariableVUser, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusGetMultiUserVariableVUser, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpTusGetMultiUserVariableVUserAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusGetMultiUserVariableVUserAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpTusInit) {
    TRACY_FUNC(sceNpTusInit);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.init());
}

EXPORT(int, sceNpTusPollAsync, SceInt32 reqId, SceInt32 *result) {
    TRACY_FUNC(sceNpTusPollAsync, reqId, result);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.poll(reqId, result));
}

EXPORT(int, sceNpTusSetData, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusSetData, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpTusSetDataAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusSetDataAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpTusSetDataVUser, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusSetDataVUser, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpTusSetDataVUserAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusSetDataVUserAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpTusSetMultiSlotVariable, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusSetMultiSlotVariable, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpTusSetMultiSlotVariableAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusSetMultiSlotVariableAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpTusSetMultiSlotVariableVUser, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusSetMultiSlotVariableVUser, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpTusSetMultiSlotVariableVUserAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusSetMultiSlotVariableVUserAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpTusSetTimeout, SceInt32 id, SceUInt32 timeout) {
    TRACY_FUNC(sceNpTusSetTimeout, id, timeout);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.set_timeout(id, timeout));
}

EXPORT(int, sceNpTusTerm) {
    TRACY_FUNC(sceNpTusTerm);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.term());
}

EXPORT(int, sceNpTusTryAndSetVariable, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusTryAndSetVariable, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpTusTryAndSetVariableAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusTryAndSetVariableAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpTusTryAndSetVariableVUser, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusTryAndSetVariableVUser, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpTusTryAndSetVariableVUserAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpTusTryAndSetVariableVUserAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpTusWaitAsync, SceInt32 reqId, SceInt32 *result) {
    TRACY_FUNC(sceNpTusWaitAsync, reqId, result);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.tus.wait(reqId, result));
}
