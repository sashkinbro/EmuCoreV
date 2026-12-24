/*
 * EmuCoreV project
 * Copyright (C) 2026 EmuCoreV team
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "dynarmic/interface/A32/code_share.h"

namespace Dynarmic::A32 {

struct CodeShare::Impl {};

CodeShare::CodeShare() = default;
CodeShare::~CodeShare() = default;

bool CodeShare::TranslateAhead(const UserConfig&) {
    return false;
}

CodeShare::Experience CodeShare::Learned() const {
    return {};
}

void CodeShare::Remember(Experience) {}

void CodeShare::Foresee(std::vector<Place>) {}

}  // namespace Dynarmic::A32
