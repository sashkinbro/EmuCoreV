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
TRACY_MODULE_NAME(SceNpUtility);

EXPORT(int, sceNpBandwidthTestAbort) {
    return UNIMPLEMENTED();
}

EXPORT(int, sceNpBandwidthTestGetStatus) {
    return UNIMPLEMENTED();
}

EXPORT(int, sceNpBandwidthTestInitStart) {
    return UNIMPLEMENTED();
}

EXPORT(int, sceNpBandwidthTestShutdown) {
    return UNIMPLEMENTED();
}

EXPORT(int, sceNpLookupAbortRequest, SceInt32 reqId) {
    TRACY_FUNC(sceNpLookupAbortRequest, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.lookup.abort(reqId));
}

EXPORT(int, sceNpLookupAvatarImage, SceInt32 reqId) {
    TRACY_FUNC(sceNpLookupAvatarImage, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.lookup.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpLookupAvatarImageAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpLookupAvatarImageAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.lookup.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpLookupCreateRequest, SceInt32 titleCtxId) {
    TRACY_FUNC(sceNpLookupCreateRequest, titleCtxId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.lookup.create_request(titleCtxId));
}

EXPORT(int, sceNpLookupCreateTitleCtx) {
    TRACY_FUNC(sceNpLookupCreateTitleCtx);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.lookup.create_context());
}

EXPORT(int, sceNpLookupDeleteRequest, SceInt32 reqId) {
    TRACY_FUNC(sceNpLookupDeleteRequest, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.lookup.delete_request(reqId));
}

EXPORT(int, sceNpLookupDeleteTitleCtx, SceInt32 titleCtxId) {
    TRACY_FUNC(sceNpLookupDeleteTitleCtx, titleCtxId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.lookup.delete_context(titleCtxId));
}

EXPORT(int, sceNpLookupInit) {
    TRACY_FUNC(sceNpLookupInit);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.lookup.init());
}

EXPORT(int, sceNpLookupNpId, SceInt32 reqId) {
    TRACY_FUNC(sceNpLookupNpId, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.lookup.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpLookupNpIdAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpLookupNpIdAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.lookup.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpLookupPollAsync, SceInt32 reqId, SceInt32 *result) {
    TRACY_FUNC(sceNpLookupPollAsync, reqId, result);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.lookup.poll(reqId, result));
}

EXPORT(int, sceNpLookupSetTimeout, SceInt32 id, SceUInt32 timeout) {
    TRACY_FUNC(sceNpLookupSetTimeout, id, timeout);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.lookup.set_timeout(id, timeout));
}

EXPORT(int, sceNpLookupTerm) {
    TRACY_FUNC(sceNpLookupTerm);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.lookup.term());
}

EXPORT(int, sceNpLookupUserProfile, SceInt32 reqId) {
    TRACY_FUNC(sceNpLookupUserProfile, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.lookup.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpLookupUserProfileAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpLookupUserProfileAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.lookup.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpLookupWaitAsync, SceInt32 reqId, SceInt32 *result) {
    TRACY_FUNC(sceNpLookupWaitAsync, reqId, result);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.lookup.wait(reqId, result));
}

EXPORT(int, sceNpWordFilterAbortRequest, SceInt32 reqId) {
    TRACY_FUNC(sceNpWordFilterAbortRequest, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.word_filter.abort(reqId));
}

EXPORT(int, sceNpWordFilterCensorComment, SceInt32 reqId) {
    TRACY_FUNC(sceNpWordFilterCensorComment, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.word_filter.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpWordFilterCensorCommentAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpWordFilterCensorCommentAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.word_filter.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpWordFilterCreateRequest, SceInt32 titleCtxId) {
    TRACY_FUNC(sceNpWordFilterCreateRequest, titleCtxId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.word_filter.create_request(titleCtxId));
}

EXPORT(int, sceNpWordFilterCreateTitleCtx) {
    TRACY_FUNC(sceNpWordFilterCreateTitleCtx);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.word_filter.create_context());
}

EXPORT(int, sceNpWordFilterDeleteRequest, SceInt32 reqId) {
    TRACY_FUNC(sceNpWordFilterDeleteRequest, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.word_filter.delete_request(reqId));
}

EXPORT(int, sceNpWordFilterDeleteTitleCtx, SceInt32 titleCtxId) {
    TRACY_FUNC(sceNpWordFilterDeleteTitleCtx, titleCtxId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.word_filter.delete_context(titleCtxId));
}

EXPORT(int, sceNpWordFilterInit) {
    TRACY_FUNC(sceNpWordFilterInit);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.word_filter.init());
}

EXPORT(int, sceNpWordFilterPollAsync, SceInt32 reqId, SceInt32 *result) {
    TRACY_FUNC(sceNpWordFilterPollAsync, reqId, result);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.word_filter.poll(reqId, result));
}

EXPORT(int, sceNpWordFilterSanitizeComment, SceInt32 reqId) {
    TRACY_FUNC(sceNpWordFilterSanitizeComment, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.word_filter.start(reqId, offline_result(emuenv), false));
}

EXPORT(int, sceNpWordFilterSanitizeCommentAsync, SceInt32 reqId) {
    TRACY_FUNC(sceNpWordFilterSanitizeCommentAsync, reqId);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.word_filter.start(reqId, offline_result(emuenv), true));
}

EXPORT(int, sceNpWordFilterSetTimeout, SceInt32 id, SceUInt32 timeout) {
    TRACY_FUNC(sceNpWordFilterSetTimeout, id, timeout);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.word_filter.set_timeout(id, timeout));
}

EXPORT(int, sceNpWordFilterTerm) {
    TRACY_FUNC(sceNpWordFilterTerm);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.word_filter.term());
}

EXPORT(int, sceNpWordFilterWaitAsync, SceInt32 reqId, SceInt32 *result) {
    TRACY_FUNC(sceNpWordFilterWaitAsync, reqId, result);
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.word_filter.wait(reqId, result));
}
