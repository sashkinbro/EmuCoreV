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

#pragma once

#include <np/common.h>
#include <np/requests.h>
#include <np/store.h>
#include <np/voice.h>
#include <np/trophy/context.h>

#include <mem/util.h> // Address.

#include <map>
#include <mutex>
#include <set>
#include <vector>

struct SceNpServiceStateCallback {
    Address pc;
    Address data;
    bool delivered = false;
    uint32_t last_state = 0;
};

typedef std::map<int, SceNpServiceStateCallback> np_callbacks;

struct NpTrophyUnlockCallbackData {
    std::string np_com_id;
    std::string trophy_id;
    std::string trophy_name;
    std::string trophy_detail;
    np::trophy::SceNpTrophyGrade trophy_kind{};
    std::vector<std::uint8_t> icon_buf;
};

using NpTrophyUnlockCallback = std::function<void(NpTrophyUnlockCallbackData &)>;

struct NpTrophyState {
    bool inited = false;
    std::mutex access_mutex;

    std::vector<np::trophy::Context> contexts;
    std::mutex callback_mutex;
    std::vector<NpTrophyUnlockCallback> trophy_unlock_callbacks;

    void add_trophy_unlock_callback(NpTrophyUnlockCallback cb) {
        std::lock_guard lock(callback_mutex);
        trophy_unlock_callbacks.push_back(std::move(cb));
    }

    void clear_trophy_unlock_callbacks() {
        std::lock_guard lock(callback_mutex);
        trophy_unlock_callbacks.clear();
    }
};

enum SceNpServiceState : uint32_t {
    SCE_NP_SERVICE_STATE_UNKNOWN = 0,
    SCE_NP_SERVICE_STATE_SIGNED_OUT = 1,
    SCE_NP_SERVICE_STATE_SIGNED_IN = 2,
    SCE_NP_SERVICE_STATE_ONLINE = 3
};

struct SceNpMatching2ContextEvent {
    uint32_t ctx_id;
    uint32_t event;
    uint32_t cause;
    uint32_t error_code;
};

struct NpMatching2State {
    std::mutex mutex;
    uint64_t callback_generation = 0;
    bool dispatching = false;
    Address context_cb_pc = 0;
    Address context_cb_arg = 0;
    uint32_t next_ctx_id = 1;
    std::vector<SceNpMatching2ContextEvent> pending;
};

// Init state and registered handlers of the NP services the emulator only provides offline
// (see the SceNpBasic / SceNpActivity / SceNpScore / SceNpCommerce2 modules).
struct NpOfflineServices {
    bool basic_inited = false;
    Address basic_handler_pc = 0;
    Address basic_handler_arg = 0;
    bool activity_inited = false;
    np::Requests score;
    np::Requests tus;
    np::Requests lookup;
    np::Requests word_filter;
    np::Store store; // SceNpCommerce2
    np::Voice voice; // SceVoice

    // sceNpAuthCreateStartRequest: the ticket callback of a request is answered from sceNpCheckCallback (see SceNpCommon).
    struct AuthRequest {
        int32_t id = 0;
        Address callback = 0;
        Address arg = 0;
    };
    int32_t auth_next_request_id = 1;
    std::vector<AuthRequest> auth_requests;
};

struct NpState {
    std::mutex mutex;
    bool inited = false;
    NpOfflineServices offline;
    uint64_t generation = 0;
    np_callbacks cbs;
    SceUID state_cb_id = 0;

    NpTrophyState trophy_state;
    NpMatching2State matching2;
    np::CommunicationID comm_id{};
};
