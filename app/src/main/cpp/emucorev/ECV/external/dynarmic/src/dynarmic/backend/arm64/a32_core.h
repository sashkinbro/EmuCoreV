/* This file is part of the dynarmic project.
 * Copyright (c) 2022 MerryMage
 * SPDX-License-Identifier: 0BSD
 */

#pragma once

#include "dynarmic/backend/arm64/a32_address_space.h"
#include "dynarmic/backend/arm64/a32_jitstate.h"

namespace Dynarmic::Backend::Arm64 {

class A32Core final {
public:
    static HaltReason Run(A32AddressSpace& process, A32JitState& state, ThreadCode& thread, volatile u32* halt_reason) {
        // A thread comes here after every call of the system: the code is known by then, and the lock of the space is for new code
        const auto location = state.GetLocationDescriptor();
        const CodePtr known = thread.FindFast(location);
        const CodePtr entry_point = known ? known : process.CodeFor(location, state, thread, true);
        return process.prelude_info.run_code(entry_point, &state, halt_reason);
    }

    static HaltReason Step(A32AddressSpace& process, A32JitState& state, ThreadCode& thread, volatile u32* halt_reason) {
        const auto location = A32::LocationDescriptor{state.GetLocationDescriptor()}.SetSingleStepping(true);
        const CodePtr entry_point = process.CodeFor(location, state, thread, false);
        return process.prelude_info.step_code(entry_point, &state, halt_reason);
    }
};

}  // namespace Dynarmic::Backend::Arm64
