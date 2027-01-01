/* This file is part of the dynarmic project.
 * Copyright (c) 2022 MerryMage
 * SPDX-License-Identifier: 0BSD
 */

#include "dynarmic/backend/arm64/a32_address_space.h"

#include <algorithm>
#include <chrono>
#include <iterator>
#include <thread>

#include <mcl/scope_exit.hpp>

#include "dynarmic/backend/arm64/a32_jitstate.h"
#include "dynarmic/backend/arm64/abi.h"
#include "dynarmic/backend/arm64/devirtualize.h"
#include "dynarmic/backend/arm64/guest_flag_use.h"
#include "dynarmic/backend/arm64/combine_vector.h"
#include "dynarmic/backend/arm64/guest_pointers.h"
#include "dynarmic/backend/arm64/guest_registers.h"
#include "dynarmic/backend/arm64/emit_arm64.h"
#include "dynarmic/backend/arm64/stack_layout.h"
#include "dynarmic/common/cast_util.h"
#include "dynarmic/common/fp/fpcr.h"
#include "dynarmic/frontend/A32/a32_location_descriptor.h"
#include "dynarmic/frontend/A32/translate/a32_translate.h"
#include "dynarmic/interface/A32/config.h"
#include "dynarmic/interface/exclusive_monitor.h"
#include "dynarmic/frontend/A32/a32_types.h"
#include "dynarmic/ir/microinstruction.h"
#include "dynarmic/ir/opcodes.h"
#include "dynarmic/ir/opt/passes.h"

#if ECV_ORACLE
// lab builds only, see tools/oracles/core-hooks/jit_map.cpp
#    include <vector>
extern "C" bool ecv_jit_map_enabled();
extern "C" void ecv_jit_map_block(uint32_t pc, uint32_t guest_size, const uint32_t* guest_words, uint64_t location, const void* host, uint32_t host_size);
#endif

namespace Dynarmic::Backend::Arm64 {

// X0: object, X1..: arguments, set by the caller. The guest registers are in the state while the function runs.
template<bool changes_state>
static void EmitCallAsState(oaknut::CodeGenerator& code, oaknut::Label& l_addr, bool sp_is_pointer = false) {
    using namespace oaknut::util;

    code.STR(X30, SP, PRE_INDEXED, -16);
    EmitStoreGuestRegisters(code);
    code.LDR(X0, Xstate, offsetof(A32JitState, callbacks));
    code.LDR(Xscratch0, l_addr);
    code.BLR(Xscratch0);
    if constexpr (changes_state) {
        EmitLoadGuestRegisters(code, sp_is_pointer);
    } else {
        EmitReloadGuestRegisters(code);
    }
    code.LDR(X30, SP, POST_INDEXED, 16);
    code.RET();
}

template<auto mfp, bool changes_state = false, typename T>
static void* EmitCallTrampoline(oaknut::CodeGenerator& code, T* this_, bool sp_is_pointer = false) {
    using namespace oaknut::util;

    // All threads have callbacks of the same class
    const auto info = Devirtualize<mfp>(this_);
    ASSERT(info.this_ptr == mcl::bit_cast<u64>(this_));

    oaknut::Label l_addr;

    void* target = code.xptr<void*>();
    EmitCallAsState<changes_state>(code, l_addr, sp_is_pointer);

    code.align(8);
    code.l(l_addr);
    code.dx(info.fn_ptr);

    return target;
}

template<auto mfp, typename T>
static void* EmitWrappedReadCallTrampoline(oaknut::CodeGenerator& code, T* this_) {
    using namespace oaknut::util;

    // All threads have callbacks of the same class
    const auto info = Devirtualize<mfp>(this_);
    ASSERT(info.this_ptr == mcl::bit_cast<u64>(this_));

    oaknut::Label l_addr;

    constexpr u64 save_regs = ABI_CALLER_SAVE & ~ToRegList(Xscratch0);

    void* target = code.xptr<void*>();
    ABI_PushRegisters(code, save_regs, ABI_FPSR_SLOT_SIZE);
    EmitStoreGuestRegisters(code);
    code.LDR(X0, Xstate, offsetof(A32JitState, callbacks));
    code.MOV(X1, Xscratch0);
    ABI_SaveFpsr(code);
    code.LDR(Xscratch0, l_addr);
    code.BLR(Xscratch0);
    ABI_RestoreFpsr(code);
    // AAPCS64 leaves the bits above an 8- or 16-bit result undefined
    using Value = decltype((this_->*mfp)(A32::VAddr{}));
    if constexpr (sizeof(Value) == 1) {
        code.UXTB(W0, W0);
    } else if constexpr (sizeof(Value) == 2) {
        code.UXTH(W0, W0);
    }
    code.MOV(Xscratch0, X0);
    ABI_PopRegisters(code, save_regs, ABI_FPSR_SLOT_SIZE);
    code.RET();

    code.align(8);
    code.l(l_addr);
    code.dx(info.fn_ptr);

    return target;
}

// Xscratch0: address, then the value. Keeps all other registers like the wrapped reads.
template<auto callback, typename T>
static void* EmitExclusiveReadCallTrampoline(oaknut::CodeGenerator& code) {
    using namespace oaknut::util;

    oaknut::Label l_addr;

    auto fn = [](const A32::UserConfig& conf, A32::VAddr vaddr, A32JitState& state) -> u64 {
        return conf.global_monitor->ReadAndMark<T>(state.exclusive, vaddr, [&]() -> T {
            return (state.callbacks->*callback)(vaddr);
        });
    };

    const u64 save_regs = ABI_CALLER_SAVE & ~ToRegList(Xscratch0);

    void* target = code.xptr<void*>();
    ABI_PushRegisters(code, save_regs, ABI_FPSR_SLOT_SIZE);
    EmitStoreGuestRegisters(code);
    code.LDR(X0, Xstate, offsetof(A32JitState, conf));
    code.MOV(X1, Xscratch0);
    code.MOV(X2, Xstate);
    ABI_SaveFpsr(code);
    code.LDR(Xscratch0, l_addr);
    code.BLR(Xscratch0);
    ABI_RestoreFpsr(code);
    code.MOV(Xscratch0, X0);
    ABI_PopRegisters(code, save_regs, ABI_FPSR_SLOT_SIZE);
    code.RET();

    code.align(8);
    code.l(l_addr);
    code.dx(mcl::bit_cast<u64>(Common::FptrCast(fn)));

    return target;
}

template<auto mfp, typename T>
static void* EmitWrappedWriteCallTrampoline(oaknut::CodeGenerator& code, T* this_) {
    using namespace oaknut::util;

    // All threads have callbacks of the same class
    const auto info = Devirtualize<mfp>(this_);
    ASSERT(info.this_ptr == mcl::bit_cast<u64>(this_));

    oaknut::Label l_addr;

    constexpr u64 save_regs = ABI_CALLER_SAVE;

    void* target = code.xptr<void*>();
    ABI_PushRegisters(code, save_regs, ABI_FPSR_SLOT_SIZE);
    EmitStoreGuestRegisters(code);
    code.LDR(X0, Xstate, offsetof(A32JitState, callbacks));
    code.MOV(X1, Xscratch0);
    code.MOV(X2, Xscratch1);
    ABI_SaveFpsr(code);
    code.LDR(Xscratch0, l_addr);
    code.BLR(Xscratch0);
    ABI_RestoreFpsr(code);
    ABI_PopRegisters(code, save_regs, ABI_FPSR_SLOT_SIZE);
    code.RET();

    code.align(8);
    code.l(l_addr);
    code.dx(info.fn_ptr);

    return target;
}

// Xscratch0: address, then the result (0: stored). Xscratch1: value. Keeps all other registers like the wrapped writes.
template<auto callback, typename T>
static void* EmitExclusiveWriteCallTrampoline(oaknut::CodeGenerator& code) {
    using namespace oaknut::util;

    oaknut::Label l_addr;

    auto fn = [](const A32::UserConfig& conf, A32::VAddr vaddr, u64 value, A32JitState& state) -> u64 {
        const bool stored = conf.global_monitor->DoExclusiveOperation<T>(state.exclusive, vaddr, [&](T expected) -> bool {
            return (state.callbacks->*callback)(vaddr, static_cast<T>(value), expected);
        });
        return stored ? 0 : 1;
    };

    const u64 save_regs = ABI_CALLER_SAVE & ~ToRegList(Xscratch0);

    void* target = code.xptr<void*>();
    ABI_PushRegisters(code, save_regs, ABI_FPSR_SLOT_SIZE);
    EmitStoreGuestRegisters(code);
    code.LDR(X0, Xstate, offsetof(A32JitState, conf));
    code.MOV(X1, Xscratch0);
    code.MOV(X2, Xscratch1);
    code.MOV(X3, Xstate);
    ABI_SaveFpsr(code);
    code.LDR(Xscratch0, l_addr);
    code.BLR(Xscratch0);
    ABI_RestoreFpsr(code);
    code.MOV(Xscratch0, X0);
    ABI_PopRegisters(code, save_regs, ABI_FPSR_SLOT_SIZE);
    code.RET();

    code.align(8);
    code.l(l_addr);
    code.dx(mcl::bit_cast<u64>(Common::FptrCast(fn)));

    return target;
}

// Without what belongs to the thread that happens to be the first
static A32::UserConfig OnlyShared(A32::UserConfig conf) {
    conf.callbacks = nullptr;
    conf.coprocessors = {};
    conf.coprocessor_data = nullptr;
    conf.code_share = nullptr;
    return conf;
}

A32AddressSpace::A32AddressSpace(const A32::UserConfig& conf)
        : AddressSpace(conf.code_cache_size)
        , conf(OnlyShared(conf))
        , serving(&conf)
        , flag_use([this](IR::LocationDescriptor location) -> const IR::Block* {
            constexpr size_t max_prepared = 8;
            if (!serving->callbacks->IsCodeReadable(A32::LocationDescriptor{location}.PC())) {
                return nullptr;
            }
            IR::Block block = Prepare(location);
            std::vector<u32> block_code = CodeOf(block);
            if (prepared.size() < max_prepared) {
                prepared.push_back({std::move(block), std::move(block_code)});
                return &prepared.back().block;
            }
            PreparedBlock& oldest = prepared[next_prepared++ % max_prepared];
            oldest = {std::move(block), std::move(block_code)};
            return &oldest.block;
        }) {
    flag_use.SetEndWithFunctions(conf.flags_end_with_functions);
    EmitPrelude(conf.callbacks);
    serving = nullptr;
}

ThreadCode A32AddressSpace::NewThreadCode() {
    ThreadCode result;
    if (conf.HasOptimization(OptimizationFlag::FastDispatch)) {
        result.AllocateFastDispatchTable();
    }
    if (GetEmitConfig().UseReturnStack()) {
        result.AllocateReturnStack();
    }
    return result;
}

void A32AddressSpace::Join(ThreadCode& thread) {
    const GuestLock lock{*this};
    threads.push_back(&thread);
}

void A32AddressSpace::Leave(ThreadCode& thread) {
    const GuestLock lock{*this};
    std::erase(threads, &thread);
}

CodePtr A32AddressSpace::CodeFor(IR::LocationDescriptor location, A32JitState& state, ThreadCode& thread, bool remember) {
    CodePtr result = nullptr;
    {
        const GuestLock lock{*this};
        if (!retired) {
            serving = state.conf;
            result = Get(location);
            if (!result) {
                serving->callbacks->WaitsForCode(true);
                result = GetOrEmit(location);
                serving->callbacks->WaitsForCode(false);
                translated_for_threads.fetch_add(1, std::memory_order_relaxed);
                if (result && !A32::LocationDescriptor{location}.SingleStepping()) {
                    entries.push_back({location.Value(), CodeWordAt(location)});
                }
            }
            serving = nullptr;
            if (result && remember) {
                thread.AddFastDispatchEntry(location, result);
                code_table.Add(location.Value(), OffsetOf(result));
            }
        }
    }
#ifdef __aarch64__
    // Maybe another thread wrote the code just now
    __asm__ volatile("isb");
#endif
    return result ? result : static_cast<CodePtr>(prelude_info.return_from_run_code);
}

u32 A32AddressSpace::CodeWordAt(IR::LocationDescriptor location) const {
    return serving->callbacks->MemoryReadCode(A32::LocationDescriptor{location}.PC() & ~u32(3)).value_or(0);
}

bool A32AddressSpace::TranslateAhead(const A32::UserConfig& helper) {
    // Code is made much faster than it is run; this is only for programs without an end
    constexpr size_t enough_code = 64 * 1024 * 1024, enough_code_for_someday = 32 * 1024 * 1024;
    // The threads of the guest come first, and a mutex alone does not see to that: while they come to new code one after the other, everything
    // done here is time they wait
    if (const u32 now = translated_for_threads.load(std::memory_order_relaxed); waiting.load(std::memory_order_relaxed) != 0 || now != translated_for_threads_seen) {
        translated_for_threads_seen = now;
        std::this_thread::sleep_for(std::chrono::microseconds(500));
        return true;
    }
    std::unique_lock lock{mutex};
    if (retired || threads.empty() || static_cast<size_t>(code.offset()) > enough_code) {
        return false;
    }
    const auto start = std::chrono::steady_clock::now();
    serving = &helper;
    SCOPE_EXIT {
        serving = nullptr;
    };
    while (true) {
        if (waiting.load(std::memory_order_relaxed) != 0) {
            return true;
        }
        const bool urgent = !expected.empty();
        std::deque<Place>& from = urgent ? expected : someday;
        if (from.empty() || (!urgent && static_cast<size_t>(code.offset()) > enough_code_for_someday)) {
            return false;
        }
        const Place place = from.front();
        from.pop_front();
        const IR::LocationDescriptor location{place.location};
        if (Get(location) || !helper.callbacks->IsCodeReadable(A32::LocationDescriptor{location}.PC())) {
            continue;
        }
        // Zeros are no code. They stand behind the last function of a module and in memory where nothing has been loaded yet
        const u32 word = CodeWordAt(location);
        if (word == 0 || (place.code != 0 && place.code != word)) {
            continue;
        }
        ahead = true;
        GetOrEmit(location);
        ahead = false;
        if (!urgent) {
            using namespace std::chrono_literals;
            spent_on_someday += std::chrono::steady_clock::now() - start;
            if (spent_on_someday >= 300us) {
                // one part of work, nineteen of rest
                const auto rest = std::min<std::chrono::steady_clock::duration>(spent_on_someday * 19, 10ms);
                spent_on_someday = {};
                something_expected.wait_for(lock, rest, [this] { return !expected.empty(); });
            }
        }
        return true;
    }
}

void A32AddressSpace::HasNoCodeYet(IR::LocationDescriptor location) {
    if (!known || A32::LocationDescriptor{location}.SingleStepping()) {
        return;
    }
    // What a thread is about to come to goes first
    if (ahead) {
        someday.push_back({location.Value(), 0});
    } else {
        expected.push_front({location.Value(), 0});
        something_expected.notify_one();
    }
}

void A32AddressSpace::Expect(std::shared_ptr<const std::vector<Place>> places) {
    std::scoped_lock lock{mutex};
    known = std::move(places);
    expected.insert(expected.end(), known->begin(), known->end());
}

A32AddressSpace::Experience A32AddressSpace::Learned() {
    std::scoped_lock lock{mutex};
    return {entries, conf.flags_end_with_functions && !flag_use.EndWithFunctions(), static_cast<size_t>(code.offset())};
}

void A32AddressSpace::Retire() {
    const GuestLock lock{*this};
    if (!retired) {
        retired = true;
        ForgetAllBlocks();
    }
}

// "POP {..., PC}" writes SP behind PC. With the branch as the last instruction of the block the code of a return needs no detour over the state.
static void MoveReturnToEnd(IR::Block& block) {
    const auto branch = std::find_if(block.begin(), block.end(), [](const IR::Inst& inst) { return inst.GetOpcode() == IR::Opcode::A32BXWritePC; });
    if (branch == block.end() || !std::all_of(std::next(branch), block.end(), [](const IR::Inst& inst) {
            switch (inst.GetOpcode()) {
            case IR::Opcode::Add32:
            case IR::Opcode::Sub32:
                return true;
            case IR::Opcode::A32SetRegister:
                return inst.GetArg(0).GetA32RegRef() != A32::Reg::PC;
            default:
                return false;
            }
        })) {
        return;
    }
    IR::Inst* const inst = &*branch;
    block.Instructions().remove(inst);
    block.Instructions().push_back(inst);
}

// VCMP and VMRS: the flags of the comparison are those of the processor, without a way over the memory. The FPSCR gets them behind that, for
// then they are still where the comparison left them.
static void ComparisonToFlags(IR::Block& block) {
    IR::Inst* compared = nullptr;
    for (auto iter = block.begin(); iter != block.end(); ++iter) {
        switch (iter->GetOpcode()) {
        case IR::Opcode::A32SetFpscrNZCV:
            compared = &*iter;
            break;
        case IR::Opcode::A32GetFpscr:
        case IR::Opcode::A32SetFpscr:
        case IR::Opcode::A32CallSupervisor:
        case IR::Opcode::A32ExceptionRaised:
            compared = nullptr;
            break;
        case IR::Opcode::A32SetCpsrNZCVRaw: {
            IR::Inst* const read = iter->GetArg(0).IsImmediate() ? nullptr : iter->GetArg(0).GetInst();
            IR::Inst* const comparison = std::exchange(compared, nullptr);
            if (!comparison || !read || read->GetOpcode() != IR::Opcode::A32GetFpscrNZCV || read->UseCount() != 1
                || std::find_if(IR::Block::iterator{comparison}, iter, [&](const IR::Inst& inst) { return &inst == read; }) == iter) {
                break;
            }
            IR::Inst* const old = &*iter;
            iter = block.PrependNewInst(iter, IR::Opcode::A32SetCpsrNZCV, {comparison->GetArg(0)});
            old->Invalidate();
            read->Invalidate();
            block.Instructions().remove(comparison);
            block.Instructions().insert_after(iter, comparison);
            break;
        }
        default:
            break;
        }
    }
}

// What a value is worked out to by MOVW and MOVT
static std::optional<u32> KnownValue(const IR::Value& value, int depth = 8) {
    if (value.IsImmediate()) {
        return value.GetType() == IR::Type::U32 ? std::optional<u32>{value.GetU32()} : std::nullopt;
    }
    const IR::Inst& inst = *value.GetInst();
    if (depth == 0) {
        return std::nullopt;
    }
    switch (inst.GetOpcode()) {
    case IR::Opcode::Identity:
        return KnownValue(inst.GetArg(0), depth - 1);
    case IR::Opcode::And32:
    case IR::Opcode::Or32: {
        const auto a = KnownValue(inst.GetArg(0), depth - 1);
        const auto b = a ? KnownValue(inst.GetArg(1), depth - 1) : std::nullopt;
        if (!b) {
            return std::nullopt;
        }
        return inst.GetOpcode() == IR::Opcode::And32 ? *a & *b : *a | *b;
    }
    default:
        return std::nullopt;
    }
}

// "MOVW IP, MOVT IP, BLX IP" is how a compiler calls what may be far away. That is as good as BL.
static void LinkKnownTarget(IR::Block& block) {
    const auto& terminal = block.GetTerminal();
    if (!boost::get<IR::Term::FastDispatchHint>(&terminal)) {
        return;
    }
    IR::Inst* branch = nullptr;
    IR::Inst* upper = nullptr;
    for (IR::Inst& inst : block) {
        switch (inst.GetOpcode()) {
        case IR::Opcode::A32BXWritePC:
            if (branch) {
                return;
            }
            branch = &inst;
            break;
        case IR::Opcode::A32SetRegister:
            if (inst.GetArg(0).GetA32RegRef() == A32::Reg::PC) {
                return;
            }
            break;
        case IR::Opcode::A32UpdateUpperLocationDescriptor:
            if (upper) {
                return;
            }
            upper = &inst;
            break;
        case IR::Opcode::A32CallSupervisor:
        case IR::Opcode::A32ExceptionRaised:
            return;  // (they ask for the location)
        default:
            break;
        }
    }
    const auto target = branch ? KnownValue(branch->GetArg(0)) : std::nullopt;
    if (!target) {
        return;
    }
    const bool thumb = (*target & 1) != 0;
    const auto next = A32::LocationDescriptor{block.EndLocation()}.SetPC(*target & ~(thumb ? u32{1} : u32{3})).SetTFlag(thumb).SetIT(A32::ITState{});
    branch->Invalidate();
    if (upper) {
        upper->Invalidate();
    }
    block.ReplaceTerminal(IR::Term::LinkBlock{next});
}

IR::Block A32AddressSpace::Translate(IR::LocationDescriptor descriptor) const {
    return A32::Translate(A32::LocationDescriptor{descriptor}, serving->callbacks, {conf.arch_version, conf.define_unpredictable_behaviour, conf.hook_hint_instructions, conf.hook_wfi_instruction, !conf.check_halt_on_memory_access, true});
}

std::optional<IR::LocationDescriptor> A32AddressSpace::BlockBehind(const IR::Block& block) const {
    if (!conf.HasOptimization(OptimizationFlag::BlockLinking) || conf.enable_cycle_counting) {
        return std::nullopt;
    }
    const auto next = A32BlockBehind(block);
    if (!next || !serving->callbacks->IsCodeReadable(A32::LocationDescriptor{*next}.PC())) {
        return std::nullopt;
    }
    return next;
}

std::vector<u32> A32AddressSpace::CodeOf(const IR::Block& block) const {
    const u32 begin = A32::LocationDescriptor{block.Location()}.PC(), end = A32::LocationDescriptor{block.EndLocation()}.PC();
    std::vector<u32> result;
    result.reserve((end - begin) / 4 + 2);
    for (u32 pc = begin & ~u32(3); pc < end; pc += 4) {
        result.push_back(serving->callbacks->MemoryReadCode(pc).value_or(0));
    }
    return result;
}

IR::Block A32AddressSpace::Prepare(IR::LocationDescriptor descriptor) {
    IR::Block ir_block = Translate(descriptor);
    Optimization::PolyfillPass(ir_block, {});
    if (GetEmitConfig().UseGuestPointers()) {
        SplitDoublewords(ir_block);
    }
    Optimization::NamingPass(ir_block);
    if (conf.HasOptimization(OptimizationFlag::GetSetElimination)) {
        Optimization::A32GetSetElimination(ir_block, {.convert_nzc_to_nz = true});
        Optimization::DeadCodeElimination(ir_block);
    }
    ComparisonToFlags(ir_block);
    LinkKnownTarget(ir_block);
    return ir_block;
}

IR::Block A32AddressSpace::GenerateIR(IR::LocationDescriptor descriptor) {
    IR::Block ir_block = [&] {
        const auto iter = std::find_if(prepared.begin(), prepared.end(), [&](const PreparedBlock& p) { return p.block.Location() == descriptor; });
        if (iter != prepared.end()) {
            PreparedBlock found = std::move(*iter);
            *iter = std::move(prepared.back());
            prepared.pop_back();
            if (found.block.OtherCode().empty() && found.code == CodeOf(found.block)) {
                return std::move(found.block);
            }
        }
        return Prepare(descriptor);
    }();
    for (const auto& [begin, end] : ir_block.OtherCode()) {
        block_ranges.AddRange(boost::icl::discrete_interval<u32>::closed(begin, end - 1), descriptor);
    }

    if (conf.HasOptimization(OptimizationFlag::GetSetElimination)) {
        if (conf.HasOptimization(OptimizationFlag::BlockLinking)) {
            if (serving->callbacks->IsCodeReadable(A32::LocationDescriptor{descriptor}.PC())) {
                flag_use.Remember(ir_block);
            }
            GuestFlagUse::LookedAt looked_at;
            bool end_at_calls = flag_use.EndWithFunctions();
            if (end_at_calls) {
                switch (flag_use.ReadsFlagsBehindCall(ir_block, looked_at)) {
                case GuestFlagUse::ReadsBehind::Nothing:
                    break;
                case GuestFlagUse::ReadsBehind::SupervisorCall:
                    end_at_calls = false;
                    break;
                case GuestFlagUse::ReadsBehind::Callee:
                    if (ahead) {
                        start_over = true;
                        break;
                    }
                    if (const auto code = flag_use.KeepFlagsOf(ir_block); !code.empty()) {
                        wrong_code += code;
                        start_over = true;
                    }
                    break;
                case GuestFlagUse::ReadsBehind::SomeCallee:
                    if (ahead) {
                        start_over = true;
                        break;
                    }
                    flag_use.SetEndWithFunctions(false);
                    end_at_calls = false;
                    wrong_code.clear();
                    start_over = true;
                    break;
                }
            }
            ir_block.SetFlagsEndAtCalls(end_at_calls);
            RemoveUnusedFlagWrites(ir_block, flag_use.LiveBehind(ir_block, looked_at));
            // The block is only good for as long as that code stays the same
            for (const auto& [begin, end] : looked_at) {
                if (begin < end) {
                    block_ranges.AddRange(boost::icl::discrete_interval<u32>::closed(begin, end - 1), descriptor);
                }
            }
        }
        Optimization::DeadCodeElimination(ir_block);
    }
    if (conf.HasOptimization(OptimizationFlag::ConstProp)) {
        // The block is only good for as long as what it has read stays the same
        Optimization::A32ConstantMemoryReads(ir_block, serving->callbacks, [&](u32 vaddr, u32 size) {
            block_ranges.AddRange(boost::icl::discrete_interval<u32>::closed(vaddr, vaddr + size - 1), descriptor);
        });
        Optimization::ConstantPropagation(ir_block);
        LinkKnownTarget(ir_block);
        Optimization::KnownBranch(ir_block);
        Optimization::DeadCodeElimination(ir_block);
        if (!ECV_LAB_OFF(lab_store_order)) {
            Optimization::A32OrderGlobalStores(ir_block);
        }
    }
    if (conf.HasOptimization(OptimizationFlag::GetSetElimination)) {
        Optimization::IdentityRemovalPass(ir_block);
        if (!ECV_LAB_OFF(lab_combine_vectors)) {
            CombineVectorOperations(ir_block, A32::LocationDescriptor{ir_block.Location()}.FPSCR().DN());
        }
        Optimization::DeadCodeElimination(ir_block);
    }
    Optimization::IdentityRemovalPass(ir_block);
    MoveReturnToEnd(ir_block);
#if DYNARMIC_CHECKS
    Optimization::VerificationPass(ir_block);
#endif

    return ir_block;
}

void A32AddressSpace::RemoveWrongCode() {
    flag_use.Clear();
    prepared.clear();
    if (!flag_use.EndWithFunctions()) {
        ForgetAllBlocks();
        if (known) {
            expected.insert(expected.end(), known->begin(), known->end());
        }
    } else {
        InvalidateBasicBlocks(block_ranges.InvalidateRanges(wrong_code));
    }
    wrong_code.clear();
}

void A32AddressSpace::InvalidateCacheRanges(const boost::icl::interval_set<u32>& ranges) {
    const GuestLock lock{*this};
    flag_use.Clear();
    prepared.clear();
    InvalidateBasicBlocks(block_ranges.InvalidateRanges(ranges));
    if (known) {
        // Maybe this is the code they were seen in
        for (const auto& range : ranges) {
            const auto pc = [](const Place& place) { return A32::LocationDescriptor{IR::LocationDescriptor{place.location}}.PC(); };
            auto place = std::partition_point(known->begin(), known->end(), [&](const Place& p) { return pc(p) < range.lower(); });
            for (; place != known->end() && pc(*place) <= range.upper(); ++place) {
                expected.push_back(*place);
            }
        }
    }
}

FakeCall A32AddressSpace::FastmemCallback(u64 host_pc) {
    const GuestLock lock{*this};
    return AddressSpace::FastmemCallback(host_pc);
}

void A32AddressSpace::EmitPrelude(A32::UserCallbacks* callbacks) {
    using namespace oaknut::util;

    UnprotectCodeMemory();

    const bool sp_is_pointer = GetEmitConfig().StackPointerIsPointer();

    oaknut::Label code_start;
    ASSERT(code.offset() == 0);
    code.l(code_start);

    prelude_info.read_memory_8 = EmitCallTrampoline<&A32::UserCallbacks::MemoryRead8>(code, callbacks);
    prelude_info.read_memory_16 = EmitCallTrampoline<&A32::UserCallbacks::MemoryRead16>(code, callbacks);
    prelude_info.read_memory_32 = EmitCallTrampoline<&A32::UserCallbacks::MemoryRead32>(code, callbacks);
    prelude_info.read_memory_64 = EmitCallTrampoline<&A32::UserCallbacks::MemoryRead64>(code, callbacks);
    prelude_info.wrapped_read_memory_8 = EmitWrappedReadCallTrampoline<&A32::UserCallbacks::MemoryRead8>(code, callbacks);
    prelude_info.wrapped_read_memory_16 = EmitWrappedReadCallTrampoline<&A32::UserCallbacks::MemoryRead16>(code, callbacks);
    prelude_info.wrapped_read_memory_32 = EmitWrappedReadCallTrampoline<&A32::UserCallbacks::MemoryRead32>(code, callbacks);
    prelude_info.wrapped_read_memory_64 = EmitWrappedReadCallTrampoline<&A32::UserCallbacks::MemoryRead64>(code, callbacks);
    prelude_info.exclusive_read_memory_8 = EmitExclusiveReadCallTrampoline<&A32::UserCallbacks::MemoryRead8, u8>(code);
    prelude_info.exclusive_read_memory_16 = EmitExclusiveReadCallTrampoline<&A32::UserCallbacks::MemoryRead16, u16>(code);
    prelude_info.exclusive_read_memory_32 = EmitExclusiveReadCallTrampoline<&A32::UserCallbacks::MemoryRead32, u32>(code);
    prelude_info.exclusive_read_memory_64 = EmitExclusiveReadCallTrampoline<&A32::UserCallbacks::MemoryRead64, u64>(code);
    prelude_info.write_memory_8 = EmitCallTrampoline<&A32::UserCallbacks::MemoryWrite8>(code, callbacks);
    prelude_info.write_memory_16 = EmitCallTrampoline<&A32::UserCallbacks::MemoryWrite16>(code, callbacks);
    prelude_info.write_memory_32 = EmitCallTrampoline<&A32::UserCallbacks::MemoryWrite32>(code, callbacks);
    prelude_info.write_memory_64 = EmitCallTrampoline<&A32::UserCallbacks::MemoryWrite64>(code, callbacks);
    prelude_info.wrapped_write_memory_8 = EmitWrappedWriteCallTrampoline<&A32::UserCallbacks::MemoryWrite8>(code, callbacks);
    prelude_info.wrapped_write_memory_16 = EmitWrappedWriteCallTrampoline<&A32::UserCallbacks::MemoryWrite16>(code, callbacks);
    prelude_info.wrapped_write_memory_32 = EmitWrappedWriteCallTrampoline<&A32::UserCallbacks::MemoryWrite32>(code, callbacks);
    prelude_info.wrapped_write_memory_64 = EmitWrappedWriteCallTrampoline<&A32::UserCallbacks::MemoryWrite64>(code, callbacks);
    prelude_info.exclusive_write_memory_8 = EmitExclusiveWriteCallTrampoline<&A32::UserCallbacks::MemoryWriteExclusive8, u8>(code);
    prelude_info.exclusive_write_memory_16 = EmitExclusiveWriteCallTrampoline<&A32::UserCallbacks::MemoryWriteExclusive16, u16>(code);
    prelude_info.exclusive_write_memory_32 = EmitExclusiveWriteCallTrampoline<&A32::UserCallbacks::MemoryWriteExclusive32, u32>(code);
    prelude_info.exclusive_write_memory_64 = EmitExclusiveWriteCallTrampoline<&A32::UserCallbacks::MemoryWriteExclusive64, u64>(code);
    prelude_info.call_svc = EmitCallTrampoline<&A32::UserCallbacks::CallSVC, true>(code, callbacks, sp_is_pointer);
    prelude_info.exception_raised = EmitCallTrampoline<&A32::UserCallbacks::ExceptionRaised, true>(code, callbacks, sp_is_pointer);
    prelude_info.isb_raised = EmitCallTrampoline<&A32::UserCallbacks::InstructionSynchronizationBarrierRaised, true>(code, callbacks, sp_is_pointer);
    prelude_info.add_ticks = EmitCallTrampoline<&A32::UserCallbacks::AddTicks>(code, callbacks);
    prelude_info.get_ticks_remaining = EmitCallTrampoline<&A32::UserCallbacks::GetTicksRemaining>(code, callbacks);

    oaknut::Label return_from_run_code;
    const bool return_stack = GetEmitConfig().UseReturnStack();
    const bool flags_stay_in_host = GetEmitConfig().FlagsStayInHost();

    prelude_info.run_code = code.xptr<PreludeInfo::RunCodeFuncType>();
    {
        ABI_PushRegisters(code, ABI_CALLEE_SAVE | (1 << 30), sizeof(StackLayout));

        code.MOV(Xstate, X1);
        code.MOV(Xhalt, X2);
        code.STR(X0, SP, offsetof(StackLayout, entry_point));
        if (conf.page_table) {
            code.MOV(Xpagetable, mcl::bit_cast<u64>(conf.page_table));
        }
        if (conf.fastmem_pointer) {
            code.MOV(Xfastmem, *conf.fastmem_pointer);
        }
        EmitLoadGuestRegisters(code, sp_is_pointer);

        if (return_stack) {
            code.LDR(Xrsb, Xstate, offsetof(A32JitState, return_stack));
            code.STR(Xrsb, SP, offsetof(StackLayout, rsb_base));
        }

        if (conf.enable_cycle_counting) {
            code.BL(prelude_info.get_ticks_remaining);
            code.MOV(Xticks, X0);
            code.STR(Xticks, SP, offsetof(StackLayout, cycles_to_run));
        }

        code.LDR(Wscratch0, Xstate, offsetof(A32JitState, upper_location_descriptor));
        code.AND(Wscratch0, Wscratch0, 0xffff0000);
        code.MRS(Xscratch1, oaknut::SystemReg::FPCR);
        code.STR(Wscratch1, SP, offsetof(StackLayout, save_host_fpcr));
        code.LDR(Wscratch1, Xstate, offsetof(A32JitState, fpsr));
        code.MSR(oaknut::SystemReg::FPSR, Xscratch1);
        if (flags_stay_in_host) {
            code.LDR(Wscratch1, Xstate, offsetof(A32JitState, cpsr_nzcv));
            code.MSR(oaknut::SystemReg::NZCV, Xscratch1);
        }
        code.MSR(oaknut::SystemReg::FPCR, Xscratch0);

        code.LDAR(Wscratch0, Xhalt);
        code.CBNZ(Wscratch0, return_from_run_code);

        code.LDR(Xscratch0, SP, offsetof(StackLayout, entry_point));
        code.BR(Xscratch0);
    }

    prelude_info.step_code = code.xptr<PreludeInfo::RunCodeFuncType>();
    {
        ABI_PushRegisters(code, ABI_CALLEE_SAVE | (1 << 30), sizeof(StackLayout));

        code.MOV(Xstate, X1);
        code.MOV(Xhalt, X2);
        code.STR(X0, SP, offsetof(StackLayout, entry_point));
        if (conf.page_table) {
            code.MOV(Xpagetable, mcl::bit_cast<u64>(conf.page_table));
        }
        if (conf.fastmem_pointer) {
            code.MOV(Xfastmem, *conf.fastmem_pointer);
        }
        EmitLoadGuestRegisters(code, sp_is_pointer);

        if (return_stack) {
            code.LDR(Xrsb, Xstate, offsetof(A32JitState, return_stack));
            code.STR(Xrsb, SP, offsetof(StackLayout, rsb_base));
        }

        if (conf.enable_cycle_counting) {
            code.MOV(Xticks, 1);
            code.STR(Xticks, SP, offsetof(StackLayout, cycles_to_run));
        }

        code.LDR(Wscratch0, Xstate, offsetof(A32JitState, upper_location_descriptor));
        code.AND(Wscratch0, Wscratch0, 0xffff0000);
        code.MRS(Xscratch1, oaknut::SystemReg::FPCR);
        code.STR(Wscratch1, SP, offsetof(StackLayout, save_host_fpcr));
        code.LDR(Wscratch1, Xstate, offsetof(A32JitState, fpsr));
        code.MSR(oaknut::SystemReg::FPSR, Xscratch1);
        if (flags_stay_in_host) {
            code.LDR(Wscratch1, Xstate, offsetof(A32JitState, cpsr_nzcv));
            code.MSR(oaknut::SystemReg::NZCV, Xscratch1);
        }
        code.MSR(oaknut::SystemReg::FPCR, Xscratch0);

        oaknut::Label step_hr_loop;
        code.l(step_hr_loop);
        code.LDAXR(Wscratch0, Xhalt);
        code.CBNZ(Wscratch0, return_from_run_code);
        code.ORR(Wscratch0, Wscratch0, static_cast<u32>(HaltReason::Step));
        code.STLXR(Wscratch1, Wscratch0, Xhalt);
        code.CBNZ(Wscratch1, step_hr_loop);

        code.LDR(Xscratch0, SP, offsetof(StackLayout, entry_point));
        code.BR(Xscratch0);
    }

    static_assert(offsetof(A32JitState, regs) + 16 * sizeof(u32) == offsetof(A32JitState, upper_location_descriptor));
    constexpr int location_offset = offsetof(A32JitState, regs) + 15 * sizeof(u32);
    oaknut::Label look_up;

    if (return_stack) {
        // Xscratch0: the instruction that found it full (FastmemCallback)
        prelude_info.return_stack_full = code.xptr<void*>();
        code.LDR(Xrsb, SP, offsetof(StackLayout, rsb_base));
        code.BR(Xscratch0);
    }

    prelude_info.call_return_to_dispatcher = code.xptr<void*>();
    oaknut::Label return_to_dispatcher;
    if (conf.HasOptimization(OptimizationFlag::ReturnStackBuffer)) {
        EmitPushReturn(code);
    }
    code.B(return_to_dispatcher);

    // LinkTarget::DispatchInMode0 and 1
    oaknut::Label dispatch_to;
    for (size_t mode = 0; mode < CodeTable::modes.size(); mode++) {
        oaknut::Label not_in_code_table;
        prelude_info.call_dispatch_in_mode[mode] = code.xptr<void*>();
        if (conf.HasOptimization(OptimizationFlag::ReturnStackBuffer)) {
            EmitPushReturn(code);
        }
        prelude_info.dispatch_in_mode[mode] = code.xptr<void*>();
        // W0: guest address. The index has to match CodeTable::Index, the entry CodeTable::Add
        code.LDR(Wscratch0, Xhalt);
        code.CBNZ(Wscratch0, not_in_code_table);
        code.LDR(X2, Xstate, offsetof(A32JitState, code_tables) + mode * sizeof(void*));
        code.EOR(W1, W0, W0, LSR, CodeTable::fold_shift);
        code.UBFX(W1, W1, CodeTable::index_shift, CodeTable::index_bits);
        code.LDR(X3, X2, X1, LSL, 3);
        code.ADR(X2, code_start);
        code.EOR(W1, W3, W0);
        code.CBNZ(W1, not_in_code_table);
        code.ADD(X2, X2, X3, LSR, 32);
        code.BR(X2);

        code.l(not_in_code_table);
        code.MOV(W1, CodeTable::modes[mode]);
        code.B(dispatch_to);
    }

    // LinkTarget::DispatchTo
    prelude_info.call_dispatch_to = code.xptr<void*>();
    if (conf.HasOptimization(OptimizationFlag::ReturnStackBuffer)) {
        EmitPushReturn(code);
    }
    prelude_info.dispatch_to = code.xptr<void*>();
    code.l(dispatch_to);
    {
        // X0: location (the T flag is bit 32, not bit 0)
        code.AND(W2, W0, 1);
        code.EOR(W0, W0, W2);
        code.ORR(W1, W1, W2);
        code.ORR(X0, X0, X1, LSL, 32);
        code.B(look_up);
    }

    prelude_info.return_to_dispatcher = code.xptr<void*>();
    {
        oaknut::Label l_this, l_addr, table_miss, halted, thumb;

        code.l(return_to_dispatcher);
        code.LDUR(X0, Xstate, location_offset);

        code.l(look_up);
        code.LDR(Wscratch0, Xhalt);
        code.CBNZ(Wscratch0, halted);

        if (conf.enable_cycle_counting) {
            code.CMP(Xticks, 0);
            code.B(LE, halted);
        }

        if (conf.HasOptimization(OptimizationFlag::FastDispatch)) {
            // the index has to match FastDispatchIndex
            static_assert(sizeof(ThreadCode::FastDispatchEntry) == 16 && offsetof(ThreadCode::FastDispatchEntry, code_ptr) == 8 && ThreadCode::fast_dispatch_ways == 2);
            oaknut::Label second;
            code.LDR(X2, Xstate, offsetof(A32JitState, fast_dispatch_table));
            code.EOR(W1, W0, W0, LSR, fast_dispatch_bits);
            code.UBFX(W1, W1, 1, fast_dispatch_bits);
            code.ADD(X1, X2, X1, LSL, 5);
            code.LDP(X2, X3, X1);
            code.EON(X2, X2, X0);
            code.CBNZ(X2, second);
            code.BR(X3);
            code.l(second);
            code.LDP(X2, X3, X1, 16);
            code.EON(X2, X2, X0);
            code.CBNZ(X2, table_miss);
            code.BR(X3);
        }

        code.l(table_miss);
        // From here on the state has to know. Code for ARM is aligned.
        code.TBNZ(X0, 32, thumb);
        code.AND(X0, X0, ~u64{3});
        code.l(thumb);
        code.STUR(X0, Xstate, location_offset);
        EmitStoreGuestRegisters(code);
        code.MRS(Xscratch0, oaknut::SystemReg::FPSR);
        code.STR(Wscratch0, Xstate, offsetof(A32JitState, fpsr));
        if (flags_stay_in_host) {
            code.MRS(Xscratch0, oaknut::SystemReg::NZCV);
            code.STR(Wscratch0, Xstate, offsetof(A32JitState, cpsr_nzcv));
        }
        code.LDR(X0, l_this);
        code.MOV(X1, Xstate);
        code.LDR(Xscratch0, l_addr);
        code.BLR(Xscratch0);
        code.LDR(Wscratch0, Xstate, offsetof(A32JitState, fpsr));
        code.MSR(oaknut::SystemReg::FPSR, Xscratch0);
        if (flags_stay_in_host) {
            code.LDR(Wscratch0, Xstate, offsetof(A32JitState, cpsr_nzcv));
            code.MSR(oaknut::SystemReg::NZCV, Xscratch0);
        }
        EmitReloadGuestRegisters(code);
        code.BR(X0);

        code.l(halted);
        oaknut::Label halted_in_thumb;
        code.TBNZ(X0, 32, halted_in_thumb);
        code.AND(X0, X0, ~u64{3});
        code.l(halted_in_thumb);
        code.STUR(X0, Xstate, location_offset);
        code.B(return_from_run_code);

        const auto fn = [](A32AddressSpace& self, A32JitState& context) -> CodePtr {
            return self.CodeFor(context.GetLocationDescriptor(), context, *context.thread_code, true);
        };

        code.align(8);
        code.l(l_this);
        code.dx(mcl::bit_cast<u64>(this));
        code.l(l_addr);
        code.dx(mcl::bit_cast<u64>(Common::FptrCast(fn)));
    }

    prelude_info.return_from_run_code = code.xptr<void*>();
    {
        code.l(return_from_run_code);

        code.MRS(Xscratch0, oaknut::SystemReg::FPSR);
        code.STR(Wscratch0, Xstate, offsetof(A32JitState, fpsr));
        if (flags_stay_in_host) {
            code.MRS(Xscratch0, oaknut::SystemReg::NZCV);
            code.STR(Wscratch0, Xstate, offsetof(A32JitState, cpsr_nzcv));
        }

        EmitStoreGuestRegisters(code);

        if (conf.enable_cycle_counting) {
            code.LDR(X1, SP, offsetof(StackLayout, cycles_to_run));
            code.SUB(X1, X1, Xticks);
            code.BL(prelude_info.add_ticks);
        }

        code.LDR(Wscratch0, SP, offsetof(StackLayout, save_host_fpcr));
        code.MSR(oaknut::SystemReg::FPCR, Xscratch0);

        oaknut::Label exit_hr_loop;
        code.l(exit_hr_loop);
        code.LDAXR(W0, Xhalt);
        code.STLXR(Wscratch0, WZR, Xhalt);
        code.CBNZ(Wscratch0, exit_hr_loop);

        ABI_PopRegisters(code, ABI_CALLEE_SAVE | (1 << 30), sizeof(StackLayout));
        code.RET();
    }

    prelude_info.end_of_prelude = code.offset();

    // Only the prelude has been written: maintaining the caches over the whole code cache (128 MiB) costs about 10 ms
    // for every guest thread that is created.
    mem.invalidate(mem.ptr(), static_cast<std::size_t>(code.offset()));
    ProtectCodeMemory();
}

EmitConfig A32AddressSpace::GetEmitConfig() {
    return EmitConfig{
        .optimizations = conf.unsafe_optimizations ? conf.optimizations : conf.optimizations & all_safe_optimizations,

        .hook_isb = conf.hook_isb,

        .cntfreq_el0{},
        .ctr_el0{},
        .dczid_el0{},
        .tpidrro_el0{},
        .tpidr_el0{},

        .check_halt_on_memory_access = conf.check_halt_on_memory_access,

        .page_table_pointer = mcl::bit_cast<u64>(conf.page_table),
        .page_table_address_space_bits = 32,
        .page_table_pointer_mask_bits = conf.page_table_pointer_mask_bits,
        .silently_mirror_page_table = true,
        .absolute_offset_page_table = conf.absolute_offset_page_table,
        .detect_misaligned_access_via_page_table = conf.detect_misaligned_access_via_page_table,
        .only_detect_misalignment_via_page_table_on_page_boundary = conf.only_detect_misalignment_via_page_table_on_page_boundary,

        .fastmem_pointer = conf.fastmem_pointer,
        .recompile_on_fastmem_failure = conf.recompile_on_fastmem_failure,
        .fastmem_address_space_bits = 32,
        .silently_mirror_fastmem = true,
        .fastmem_has_guards = conf.fastmem_has_guards,

        .wall_clock_cntpct = conf.wall_clock_cntpct,
        .enable_cycle_counting = conf.enable_cycle_counting,

        .always_little_endian = conf.always_little_endian,

        .descriptor_to_fpcr = [](const IR::LocationDescriptor& location) { return FP::FPCR{A32::LocationDescriptor{location}.FPSCR().Value()}; },
        .emit_block_condition = EmitA32BlockCondition,
        .emit_terminal = EmitA32Terminal,
        .emit_check_memory_abort = EmitA32CheckMemoryAbort,

        .state_nzcv_offset = offsetof(A32JitState, cpsr_nzcv),
        .state_fpsr_offset = offsetof(A32JitState, fpsr),
        .state_exclusive_offset = offsetof(A32JitState, exclusive),
        .state_exclusive_counters_offset = offsetof(A32JitState, exclusive_counters),
        .state_coprocessor_data_offset = offsetof(A32JitState, coprocessor_data),

        .coprocessors = serving ? &serving->coprocessors : nullptr,
        .coprocessor_data = serving ? serving->coprocessor_data : nullptr,

        .very_verbose_debugging_output = conf.very_verbose_debugging_output,
    };
}

void A32AddressSpace::RegisterNewBasicBlock(const IR::Block& block, [[maybe_unused]] const EmittedBlockInfo& block_info) {
    const A32::LocationDescriptor descriptor{block.Location()};
    const A32::LocationDescriptor end_location{block.EndLocation()};
    const auto range = boost::icl::discrete_interval<u32>::closed(descriptor.PC(), end_location.PC() - 1);
    block_ranges.AddRange(range, descriptor);

#if ECV_ORACLE
    if (ecv_jit_map_enabled()) {
        std::vector<u32> words;
        for (u32 pc = descriptor.PC() & ~u32(3); pc < end_location.PC(); pc += 4) {
            words.push_back(serving->callbacks->MemoryReadCode(pc).value_or(0));
        }
        ecv_jit_map_block(descriptor.PC(), static_cast<u32>(words.size() * 4), words.data(), block.Location().Value(), block_info.entry_point, static_cast<u32>(block_info.size));
    }
#endif
}

}  // namespace Dynarmic::Backend::Arm64
