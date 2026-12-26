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

// The buttons of a shop call these. Every request ends with an error, so a game never gets goods to look into.

static int start(EmuEnvState &emuenv, const uint32_t request, const bool arguments_right) {
    const np::Store &store = emuenv.np.offline.store;
    return store.inited && !arguments_right ? np::Store::error(np::STORE_INVALID_ARGUMENT) : store.start(request);
}

// PROVISIONAL: the error of a session without a sign-in comes from the shell of the console and was not measured
static int result(EmuEnvState &emuenv, const uint32_t request, const bool arguments_right) {
    const np::Store &store = emuenv.np.offline.store;
    return store.inited && !arguments_right ? np::Store::error(np::STORE_INVALID_ARGUMENT) : store.result(request, offline_result(emuenv));
}

static int goods(EmuEnvState &emuenv, const uint32_t request, const void *buffer, const uint32_t size, const uint32_t *filled) {
    if (emuenv.np.offline.store.inited && size < np::Store::smallest_buffer)
        return np::Store::error(np::STORE_SMALL_BUFFER);
    return result(emuenv, request, buffer && filled);
}

// How much more memory the library would need for its own connections: none are made
static int shortfall_of_pool(EmuEnvState &emuenv, const uint32_t context, uint32_t *shortfall) {
    const np::Store &store = emuenv.np.offline.store;
    if (!store.inited)
        return np::Store::error(np::STORE_NOT_INITIALIZED);
    if (!shortfall)
        return np::Store::error(np::STORE_INVALID_ARGUMENT);
    if (!store.contexts.contains(context))
        return np::Store::error(np::STORE_UNKNOWN_CONTEXT);
    *shortfall = 0;
    return 0;
}

// A look into an answer that never came
static int look_into_answer(EmuEnvState &emuenv, const bool arguments_right) {
    if (!emuenv.np.offline.store.inited)
        return np::Store::error(np::STORE_NOT_INITIALIZED);
    return np::Store::error(arguments_right ? np::STORE_BROKEN_ANSWER : np::STORE_INVALID_ARGUMENT);
}

EXPORT(int, sceNpCommerce2AbortReq, uint32_t reqId) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.store.abort(reqId));
}

EXPORT(int, sceNpCommerce2CreateCtx, uint32_t version, uint32_t *ctxId) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.store.create_context(version, ctxId));
}

EXPORT(int, sceNpCommerce2CreateSessionCreateReq, uint32_t ctxId, uint32_t *reqId) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.store.create_request(ctxId, reqId));
}

EXPORT(int, sceNpCommerce2CreateSessionGetResult, uint32_t reqId, void *buffer, uint32_t size, uint32_t *filled) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, result(emuenv, reqId, buffer && size && filled));
}

EXPORT(int, sceNpCommerce2CreateSessionStart, uint32_t reqId) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.store.start(reqId));
}

EXPORT(int, sceNpCommerce2DestroyCtx, uint32_t ctxId) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.store.destroy_context(ctxId));
}

EXPORT(int, sceNpCommerce2DestroyGetCategoryContentsResult) {
    return 0; // nothing to give back, as on the console
}

EXPORT(int, sceNpCommerce2DestroyGetProductInfoListResult) {
    return 0; // nothing to give back, as on the console
}

EXPORT(int, sceNpCommerce2DestroyGetProductInfoResult) {
    return 0; // nothing to give back, as on the console
}

EXPORT(int, sceNpCommerce2DestroyReq, uint32_t reqId) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.store.destroy_request(reqId));
}

EXPORT(int, sceNpCommerce2GetCategoryContentsCreateReq, uint32_t ctxId, uint32_t *reqId) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.store.create_request(ctxId, reqId));
}

EXPORT(int, sceNpCommerce2GetCategoryContentsGetResult, uint32_t reqId, void *buffer, uint32_t size, uint32_t *filled) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, goods(emuenv, reqId, buffer, size, filled));
}

EXPORT(int, sceNpCommerce2GetCategoryContentsStart, uint32_t reqId, const char *categoryId, uint32_t startPosition, uint32_t maxCount) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, start(emuenv, reqId, categoryId && maxCount <= 60));
}

EXPORT(int, sceNpCommerce2GetCategoryInfo) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, look_into_answer(emuenv, true));
}

EXPORT(int, sceNpCommerce2GetCategoryInfoFromContentInfo) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, look_into_answer(emuenv, true));
}

EXPORT(int, sceNpCommerce2GetContentInfo) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, look_into_answer(emuenv, true));
}

EXPORT(int, sceNpCommerce2GetContentRatingDescriptor) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, look_into_answer(emuenv, true));
}

EXPORT(int, sceNpCommerce2GetContentRatingInfoFromCategoryInfo) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, look_into_answer(emuenv, true));
}

EXPORT(int, sceNpCommerce2GetContentRatingInfoFromGameProductInfo) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, look_into_answer(emuenv, true));
}

EXPORT(int, sceNpCommerce2GetGameProductInfo) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, look_into_answer(emuenv, true));
}

EXPORT(int, sceNpCommerce2GetGameProductInfoFromContentInfo) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, look_into_answer(emuenv, true));
}

EXPORT(int, sceNpCommerce2GetGameProductInfoFromGetProductInfoListResult) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, look_into_answer(emuenv, true));
}

EXPORT(int, sceNpCommerce2GetGameSkuInfoFromGameProductInfo) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, look_into_answer(emuenv, true));
}

EXPORT(int, sceNpCommerce2GetPrice) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, look_into_answer(emuenv, true));
}

EXPORT(int, sceNpCommerce2GetProductInfoCreateReq, uint32_t ctxId, uint32_t *reqId) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.store.create_request(ctxId, reqId));
}

EXPORT(int, sceNpCommerce2GetProductInfoGetResult, uint32_t reqId, void *buffer, uint32_t size, uint32_t *filled) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, goods(emuenv, reqId, buffer, size, filled));
}

EXPORT(int, sceNpCommerce2GetProductInfoListCreateReq, uint32_t ctxId, uint32_t *reqId) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.store.create_request(ctxId, reqId));
}

EXPORT(int, sceNpCommerce2GetProductInfoListGetResult, uint32_t reqId, void *buffer, uint32_t size, uint32_t *filled) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, goods(emuenv, reqId, buffer, size, filled));
}

EXPORT(int, sceNpCommerce2GetProductInfoListStart, uint32_t reqId, const Ptr<const char> *productIds, uint32_t count) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, start(emuenv, reqId, productIds && count && count <= 60));
}

EXPORT(int, sceNpCommerce2GetProductInfoStart, uint32_t reqId, const char *categoryId, const char *productId) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, start(emuenv, reqId, productId));
}

EXPORT(int, sceNpCommerce2GetSessionInfo) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, look_into_answer(emuenv, true));
}

EXPORT(int, sceNpCommerce2GetShortfallOfLibhttpPool, uint32_t ctxId, uint32_t *shortfall) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, shortfall_of_pool(emuenv, ctxId, shortfall));
}

EXPORT(int, sceNpCommerce2GetShortfallOfLibsslPool, uint32_t ctxId, uint32_t *shortfall) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, shortfall_of_pool(emuenv, ctxId, shortfall));
}

EXPORT(int, sceNpCommerce2HidePsStoreIcon) {
    return UNIMPLEMENTED();
}

EXPORT(int, sceNpCommerce2Init) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.store.init());
}

EXPORT(int, sceNpCommerce2InitGetCategoryContentsResult, void *result, const void *answer_data, uint32_t size) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, look_into_answer(emuenv, result && answer_data && size));
}

EXPORT(int, sceNpCommerce2InitGetProductInfoListResult, void *result, const void *answer_data, uint32_t size) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, look_into_answer(emuenv, result && answer_data && size));
}

EXPORT(int, sceNpCommerce2InitGetProductInfoResult, void *result, const void *answer_data, uint32_t size) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, look_into_answer(emuenv, result && answer_data && size));
}

EXPORT(int, sceNpCommerce2ShowPsStoreIcon) {
    return UNIMPLEMENTED();
}

EXPORT(int, sceNpCommerce2StartEmptyStoreCheck, int mode, const char *categoryId, const void *arg3, const void *arg4, const void *arg5) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    // Makes a session of its own and asks for the category in the call itself
    if (mode < 1 || mode > 2 || !categoryId || !arg3 || !arg4 || !arg5)
        return RET_ERROR(np::STORE_INVALID_ARGUMENT);
    return RET_ERROR(emuenv.np.offline.store.inited ? static_cast<uint32_t>(offline_result(emuenv)) : np::STORE_NOT_INITIALIZED);
}

EXPORT(int, sceNpCommerce2StopEmptyStoreCheck) {
    return 0; // no check goes on after the call that started it
}

EXPORT(int, sceNpCommerce2Term) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    return answer(export_name, emuenv.np.offline.store.term());
}
