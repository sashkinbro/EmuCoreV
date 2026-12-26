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
TRACY_MODULE_NAME(SceNpScore);

EXPORT(int, sceNpScoreAbortRequest, SceInt32 reqId) {
    TRACY_FUNC(sceNpScoreAbortRequest, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.score.abort(reqId));
}

EXPORT(int, sceNpScoreCensorComment, SceInt32 reqId) {
    TRACY_FUNC(sceNpScoreCensorComment, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.score.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpScoreCensorCommentAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpScoreCensorCommentAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.score.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpScoreChangeModeForOtherSaveDataOwners) {
    TRACY_FUNC(sceNpScoreChangeModeForOtherSaveDataOwners);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.score.inited ? 0 : static_cast<int>(np::COMMUNITY_NOT_INITIALIZED));
}

EXPORT(int, sceNpScoreCreateRequest, SceInt32 titleCtxId) {
    TRACY_FUNC(sceNpScoreCreateRequest, titleCtxId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.score.create_request(titleCtxId));
}

EXPORT(int, sceNpScoreCreateTitleCtx) {
    TRACY_FUNC(sceNpScoreCreateTitleCtx);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.score.create_context());
}

EXPORT(int, sceNpScoreDeleteRequest, SceInt32 reqId) {
    TRACY_FUNC(sceNpScoreDeleteRequest, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.score.delete_request(reqId));
}

EXPORT(int, sceNpScoreDeleteTitleCtx, SceInt32 titleCtxId) {
    TRACY_FUNC(sceNpScoreDeleteTitleCtx, titleCtxId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.score.delete_context(titleCtxId));
}

EXPORT(int, sceNpScoreGetBoardInfo, SceInt32 reqId) {
    TRACY_FUNC(sceNpScoreGetBoardInfo, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.score.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpScoreGetBoardInfoAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpScoreGetBoardInfoAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.score.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpScoreGetFriendsRanking, SceInt32 reqId) {
    TRACY_FUNC(sceNpScoreGetFriendsRanking, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.score.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpScoreGetFriendsRankingAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpScoreGetFriendsRankingAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.score.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpScoreGetGameData, SceInt32 reqId) {
    TRACY_FUNC(sceNpScoreGetGameData, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.score.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpScoreGetGameDataAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpScoreGetGameDataAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.score.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpScoreGetRankingByNpId, SceInt32 reqId) {
    TRACY_FUNC(sceNpScoreGetRankingByNpId, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.score.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpScoreGetRankingByNpIdAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpScoreGetRankingByNpIdAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.score.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpScoreGetRankingByNpIdPcId, SceInt32 reqId) {
    TRACY_FUNC(sceNpScoreGetRankingByNpIdPcId, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.score.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpScoreGetRankingByNpIdPcIdAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpScoreGetRankingByNpIdPcIdAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.score.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpScoreGetRankingByRange, SceInt32 reqId) {
    TRACY_FUNC(sceNpScoreGetRankingByRange, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.score.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpScoreGetRankingByRangeAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpScoreGetRankingByRangeAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.score.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpScoreInit) {
    TRACY_FUNC(sceNpScoreInit);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.score.init());
}

EXPORT(int, sceNpScorePollAsync, SceInt32 reqId, SceInt32 *result) {
    TRACY_FUNC(sceNpScorePollAsync, reqId, result);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.score.poll(reqId, result));
}

EXPORT(int, sceNpScoreRecordGameData, SceInt32 reqId) {
    TRACY_FUNC(sceNpScoreRecordGameData, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.score.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpScoreRecordGameDataAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpScoreRecordGameDataAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.score.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpScoreRecordScore, SceInt32 reqId) {
    TRACY_FUNC(sceNpScoreRecordScore, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.score.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpScoreRecordScoreAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpScoreRecordScoreAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.score.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpScoreSanitizeComment, SceInt32 reqId) {
    TRACY_FUNC(sceNpScoreSanitizeComment, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.score.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpScoreSanitizeCommentAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpScoreSanitizeCommentAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.score.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpScoreSetPlayerCharacterId, SceInt32 id, SceInt32 pcId) {
    TRACY_FUNC(sceNpScoreSetPlayerCharacterId, id, pcId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.score.set(id));
}

EXPORT(int, sceNpScoreSetTimeout, SceInt32 id, SceUInt32 timeout) {
    TRACY_FUNC(sceNpScoreSetTimeout, id, timeout);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.score.set_timeout(id, timeout));
}

EXPORT(int, sceNpScoreTerm) {
    TRACY_FUNC(sceNpScoreTerm);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.score.term());
}

EXPORT(int, sceNpScoreWaitAsync, SceInt32 reqId, SceInt32 *result) {
    TRACY_FUNC(sceNpScoreWaitAsync, reqId, result);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.score.wait(reqId, result));
}
