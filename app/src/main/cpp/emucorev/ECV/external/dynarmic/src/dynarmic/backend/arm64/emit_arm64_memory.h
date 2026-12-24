/* This file is part of the dynarmic project.
 * Copyright (c) 2022 MerryMage
 * SPDX-License-Identifier: 0BSD
 */

#include <optional>

#include <mcl/stdint.hpp>

namespace oaknut {
struct CodeGenerator;
struct Label;
}  // namespace oaknut

namespace Dynarmic::IR {
enum class AccType;
class Inst;
}  // namespace Dynarmic::IR

namespace Dynarmic::Backend::Arm64 {

struct EmitContext;
enum class LinkTarget;

template<size_t bitsize>
void EmitReadMemory(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst);
template<size_t bitsize>
void EmitExclusiveReadMemory(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst);
template<size_t bitsize>
void EmitWriteMemory(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst);
template<size_t bitsize>
void EmitExclusiveWriteMemory(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst);

// The only load of a block that waits for other processors to change what it loads: it loads, compares and, while nothing has changed, would
// do just the same again. A plain load has to be at [register, #offset] and to leave what it loaded in a register.
struct WaitedLoad {
    const IR::Inst* load;
    int address_register = -1;  // of the guest; -1: an exclusive load, the reservation has both
    u32 offset = 0;
    int value_register = -1;
};
// Nothing: some other block, or a machine where waiting could last too long.
std::optional<WaitedLoad> FindWaitedLoad(EmitContext& ctx);
// Behind such a load: sleeps in the processor until the memory changes (or for the period of the event stream of the kernel, 0.1 ms).
// Leaves the flags alone.
void EmitWaitForChange(oaknut::CodeGenerator& code, EmitContext& ctx, const WaitedLoad& waited);

// Two accesses of UseGuestPointers with one instruction. False: nothing emitted, they have to be done one by one.
bool EmitMemoryPair(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* first, IR::Inst* second);

}  // namespace Dynarmic::Backend::Arm64
