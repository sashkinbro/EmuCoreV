// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <module/module.h>

#include <np/state.h>

#include <mutex>

// Signed out, which is the default, or signed in to a network that has no servers any more
inline np::CommunityError offline_result(const EmuEnvState &emuenv) {
    return emuenv.cfg.current_config.psn_signed_in ? np::COMMUNITY_SERVICE_UNAVAILABLE : np::COMMUNITY_NO_LOGIN;
}

inline int answer(const char *export_name, const int result) {
    return result < 0 ? RET_ERROR(result) : result;
}
