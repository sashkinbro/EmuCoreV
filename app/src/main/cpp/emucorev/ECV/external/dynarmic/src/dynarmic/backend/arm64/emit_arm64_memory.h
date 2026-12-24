/* This file is part of the dynarmic project.
 * Copyright (c) 2022 MerryMage
 * SPDX-License-Identifier: 0BSD
 */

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

// The load of a block that only waits for other processors to change a word: it loads the word with an exclusive load, compares and, while
// nothing has changed, would do just the same again. Null: some other block, or a machine where waiting could last too long.
const IR::Inst* FindWaitedLoad(EmitContext& ctx);
// Behind such a load: sleeps in the processor until the word changes (or for the period of the event stream of the kernel, 0.1 ms).
// Leaves the flags alone.
void EmitWaitForChange(oaknut::CodeGenerator& code, EmitContext& ctx, const IR::Inst* load);

// Two accesses of UseGuestPointers with one instruction. False: nothing emitted, they have to be done one by one.
bool EmitMemoryPair(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* first, IR::Inst* second);

}  // namespace Dynarmic::Backend::Arm64
