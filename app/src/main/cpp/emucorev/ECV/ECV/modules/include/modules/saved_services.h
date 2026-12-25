// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.

#pragma once

// What a quick save needs from modules that keep their state to themselves.

#include <net/netctl_model.h>

#include <cstdint>
#include <vector>

struct EmuEnvState;

namespace saved_services {

std::vector<int32_t> power_callbacks(EmuEnvState &emuenv);
void set_power_callbacks(EmuEnvState &emuenv, const std::vector<int32_t> &ids);

// The state of libnetctl, and with it the thread that serves the ad hoc connection.
void set_net_ctl(EmuEnvState &emuenv, const netctl::Model::Saved &saved);

std::vector<uint8_t> shared_screen(EmuEnvState &emuenv);
void set_shared_screen(EmuEnvState &emuenv, const std::vector<uint8_t> &bytes);

} // namespace saved_services
