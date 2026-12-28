/* This file is part of the dynarmic project.
 * Copyright (c) 2022 MerryMage
 * SPDX-License-Identifier: 0BSD
 */

#include "dynarmic/backend/arm64/emit_arm64_memory.h"

#include <algorithm>
#include <array>
#include <initializer_list>
#include <optional>
#include <utility>

#if defined(__linux__)
#    include <asm/hwcap.h>
#    include <sys/auxv.h>
#endif

#include <mcl/bit_cast.hpp>
#include <oaknut/oaknut.hpp>

#include "dynarmic/backend/arm64/abi.h"
#include "dynarmic/backend/arm64/emit_arm64.h"
#include "dynarmic/backend/arm64/emit_context.h"
#include "dynarmic/backend/arm64/fastmem.h"
#include "dynarmic/backend/arm64/guest_registers.h"
#include "dynarmic/backend/arm64/fpsr_manager.h"
#include "dynarmic/backend/arm64/reg_alloc.h"
#include "dynarmic/ir/acc_type.h"
#include "dynarmic/ir/basic_block.h"
#include "dynarmic/ir/microinstruction.h"
#include "dynarmic/ir/opcodes.h"

namespace Dynarmic::Backend::Arm64 {

using namespace oaknut::util;

namespace {

bool IsOrdered(IR::AccType acctype) {
    return acctype == IR::AccType::ORDERED || acctype == IR::AccType::ORDEREDRW || acctype == IR::AccType::LIMITEDORDERED;
}

LinkTarget ReadMemoryLinkTarget(size_t bitsize) {
    switch (bitsize) {
    case 8:
        return LinkTarget::ReadMemory8;
    case 16:
        return LinkTarget::ReadMemory16;
    case 32:
        return LinkTarget::ReadMemory32;
    case 64:
        return LinkTarget::ReadMemory64;
    case 128:
        return LinkTarget::ReadMemory128;
    }
    UNREACHABLE();
}

LinkTarget WriteMemoryLinkTarget(size_t bitsize) {
    switch (bitsize) {
    case 8:
        return LinkTarget::WriteMemory8;
    case 16:
        return LinkTarget::WriteMemory16;
    case 32:
        return LinkTarget::WriteMemory32;
    case 64:
        return LinkTarget::WriteMemory64;
    case 128:
        return LinkTarget::WriteMemory128;
    }
    UNREACHABLE();
}

LinkTarget WrappedReadMemoryLinkTarget(size_t bitsize) {
    switch (bitsize) {
    case 8:
        return LinkTarget::WrappedReadMemory8;
    case 16:
        return LinkTarget::WrappedReadMemory16;
    case 32:
        return LinkTarget::WrappedReadMemory32;
    case 64:
        return LinkTarget::WrappedReadMemory64;
    case 128:
        return LinkTarget::WrappedReadMemory128;
    }
    UNREACHABLE();
}

LinkTarget WrappedWriteMemoryLinkTarget(size_t bitsize) {
    switch (bitsize) {
    case 8:
        return LinkTarget::WrappedWriteMemory8;
    case 16:
        return LinkTarget::WrappedWriteMemory16;
    case 32:
        return LinkTarget::WrappedWriteMemory32;
    case 64:
        return LinkTarget::WrappedWriteMemory64;
    case 128:
        return LinkTarget::WrappedWriteMemory128;
    }
    UNREACHABLE();
}

LinkTarget ExclusiveReadMemoryLinkTarget(size_t bitsize) {
    switch (bitsize) {
    case 8:
        return LinkTarget::ExclusiveReadMemory8;
    case 16:
        return LinkTarget::ExclusiveReadMemory16;
    case 32:
        return LinkTarget::ExclusiveReadMemory32;
    case 64:
        return LinkTarget::ExclusiveReadMemory64;
    case 128:
        return LinkTarget::ExclusiveReadMemory128;
    }
    UNREACHABLE();
}

LinkTarget ExclusiveWriteMemoryLinkTarget(size_t bitsize) {
    switch (bitsize) {
    case 8:
        return LinkTarget::ExclusiveWriteMemory8;
    case 16:
        return LinkTarget::ExclusiveWriteMemory16;
    case 32:
        return LinkTarget::ExclusiveWriteMemory32;
    case 64:
        return LinkTarget::ExclusiveWriteMemory64;
    case 128:
        return LinkTarget::ExclusiveWriteMemory128;
    }
    UNREACHABLE();
}

template<size_t bitsize>
void CallbackOnlyEmitReadMemory(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    auto args = ctx.reg_alloc.GetArgumentInfo(inst);
    ctx.reg_alloc.PrepareForCall({}, args[1]);
    const bool ordered = IsOrdered(args[2].GetImmediateAccType());

    EmitRelocation(code, ctx, ReadMemoryLinkTarget(bitsize));
    if (ordered) {
        code.DMB(oaknut::BarrierOp::ISH);
    }

    if constexpr (bitsize == 128) {
        code.MOV(Q8.B16(), Q0.B16());
        ctx.reg_alloc.DefineAsRegister(inst, Q8);
    } else {
        // AAPCS64 leaves the bits above an 8- or 16-bit result undefined
        if constexpr (bitsize == 8) {
            code.UXTB(W0, W0);
        } else if constexpr (bitsize == 16) {
            code.UXTH(W0, W0);
        }
        ctx.reg_alloc.DefineAsRegister(inst, X0);
    }
}

template<size_t bitsize>
void CallbackOnlyEmitWriteMemory(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    auto args = ctx.reg_alloc.GetArgumentInfo(inst);
    ctx.reg_alloc.PrepareForCall({}, args[1], args[2]);
    const bool ordered = IsOrdered(args[3].GetImmediateAccType());

    if (ordered) {
        code.DMB(oaknut::BarrierOp::ISH);
    }
    EmitRelocation(code, ctx, WriteMemoryLinkTarget(bitsize));
    if (ordered) {
        code.DMB(oaknut::BarrierOp::ISH);
    }
}

constexpr size_t page_bits = 12;
constexpr size_t page_size = 1 << page_bits;
constexpr size_t page_mask = (1 << page_bits) - 1;

// This function may use Xscratch0 as a scratch register
// Trashes NZCV
template<size_t bitsize>
void EmitDetectMisalignedVAddr(oaknut::CodeGenerator& code, EmitContext& ctx, oaknut::XReg Xaddr, const SharedLabel& fallback) {
    static_assert(bitsize == 8 || bitsize == 16 || bitsize == 32 || bitsize == 64 || bitsize == 128);

    if (bitsize == 8 || (ctx.conf.detect_misaligned_access_via_page_table & bitsize) == 0) {
        return;
    }

    if (!ctx.conf.only_detect_misalignment_via_page_table_on_page_boundary) {
        const u64 align_mask = []() -> u64 {
            switch (bitsize) {
            case 16:
                return 0b1;
            case 32:
                return 0b11;
            case 64:
                return 0b111;
            case 128:
                return 0b1111;
            default:
                UNREACHABLE();
            }
        }();

        code.TST(Xaddr, align_mask);
        code.B(NE, *fallback);
    } else {
        // If (addr & page_mask) > page_size - byte_size, use fallback.
        code.AND(Xscratch0, Xaddr, page_mask);
        code.CMP(Xscratch0, page_size - bitsize / 8);
        code.B(HI, *fallback);
    }
}

// Outputs Xscratch0 = page_table[addr >> page_bits]
// May use Xscratch1 as scratch register
// Address to read/write = [ret0 + ret1], ret0 is always Xscratch0 and ret1 is either Xaddr or Xscratch1
// Trashes NZCV
template<size_t bitsize>
std::pair<oaknut::XReg, oaknut::XReg> InlinePageTableEmitVAddrLookup(oaknut::CodeGenerator& code, EmitContext& ctx, oaknut::XReg Xaddr, const SharedLabel& fallback) {
    const size_t valid_page_index_bits = ctx.conf.page_table_address_space_bits - page_bits;
    const size_t unused_top_bits = 64 - ctx.conf.page_table_address_space_bits;

    EmitDetectMisalignedVAddr<bitsize>(code, ctx, Xaddr, fallback);

    if (ctx.conf.silently_mirror_page_table || unused_top_bits == 0) {
        code.UBFX(Xscratch0, Xaddr, page_bits, valid_page_index_bits);
    } else {
        code.LSR(Xscratch0, Xaddr, page_bits);
        code.TST(Xscratch0, u64(~u64(0)) << valid_page_index_bits);
        code.B(NE, *fallback);
    }

    code.LDR(Xscratch0, Xpagetable, Xscratch0, LSL, 3);

    if (ctx.conf.page_table_pointer_mask_bits != 0) {
        const u64 mask = u64(~u64(0)) << ctx.conf.page_table_pointer_mask_bits;
        code.AND(Xscratch0, Xscratch0, mask);
    }

    code.CBZ(Xscratch0, *fallback);

    if (ctx.conf.absolute_offset_page_table) {
        return std::make_pair(Xscratch0, Xaddr);
    }
    code.AND(Xscratch1, Xaddr, page_mask);
    return std::make_pair(Xscratch0, Xscratch1);
}

template<std::size_t bitsize>
CodePtr EmitMemoryLdr(oaknut::CodeGenerator& code, int value_idx, oaknut::XReg Xbase, oaknut::XReg Xoffset, bool ordered, bool extend32 = false, bool sign = false) {
    const auto index_ext = extend32 ? oaknut::IndexExt::UXTW : oaknut::IndexExt::LSL;
    const auto add_ext = extend32 ? oaknut::AddSubExt::UXTW : oaknut::AddSubExt::LSL;
    const auto Roffset = extend32 ? oaknut::RReg{Xoffset.toW()} : oaknut::RReg{Xoffset};

    CodePtr fastmem_location = code.xptr<CodePtr>();

    if (ordered) {
        code.ADD(Xscratch0, Xbase, Roffset, add_ext);

        fastmem_location = code.xptr<CodePtr>();

        switch (bitsize) {
        case 8:
            code.LDARB(oaknut::WReg{value_idx}, Xscratch0);
            break;
        case 16:
            code.LDARH(oaknut::WReg{value_idx}, Xscratch0);
            break;
        case 32:
            code.LDAR(oaknut::WReg{value_idx}, Xscratch0);
            break;
        case 64:
            code.LDAR(oaknut::XReg{value_idx}, Xscratch0);
            break;
        case 128:
            code.LDR(oaknut::QReg{value_idx}, Xscratch0);
            code.DMB(oaknut::BarrierOp::ISH);
            break;
        default:
            ASSERT_FALSE("Invalid bitsize");
        }
    } else {
        fastmem_location = code.xptr<CodePtr>();

        switch (bitsize) {
        case 8:
            sign ? code.LDRSB(oaknut::WReg{value_idx}, Xbase, Roffset, index_ext) : code.LDRB(oaknut::WReg{value_idx}, Xbase, Roffset, index_ext);
            break;
        case 16:
            sign ? code.LDRSH(oaknut::WReg{value_idx}, Xbase, Roffset, index_ext) : code.LDRH(oaknut::WReg{value_idx}, Xbase, Roffset, index_ext);
            break;
        case 32:
            code.LDR(oaknut::WReg{value_idx}, Xbase, Roffset, index_ext);
            break;
        case 64:
            code.LDR(oaknut::XReg{value_idx}, Xbase, Roffset, index_ext);
            break;
        case 128:
            code.LDR(oaknut::QReg{value_idx}, Xbase, Roffset, index_ext);
            break;
        default:
            ASSERT_FALSE("Invalid bitsize");
        }
    }

    return fastmem_location;
}

template<std::size_t bitsize>
CodePtr EmitMemoryStr(oaknut::CodeGenerator& code, int value_idx, oaknut::XReg Xbase, oaknut::XReg Xoffset, bool ordered, bool extend32 = false) {
    const auto index_ext = extend32 ? oaknut::IndexExt::UXTW : oaknut::IndexExt::LSL;
    const auto add_ext = extend32 ? oaknut::AddSubExt::UXTW : oaknut::AddSubExt::LSL;
    const auto Roffset = extend32 ? oaknut::RReg{Xoffset.toW()} : oaknut::RReg{Xoffset};

    CodePtr fastmem_location;

    if (ordered) {
        code.ADD(Xscratch0, Xbase, Roffset, add_ext);

        fastmem_location = code.xptr<CodePtr>();

        switch (bitsize) {
        case 8:
            code.STLRB(oaknut::WReg{value_idx}, Xscratch0);
            break;
        case 16:
            code.STLRH(oaknut::WReg{value_idx}, Xscratch0);
            break;
        case 32:
            code.STLR(oaknut::WReg{value_idx}, Xscratch0);
            break;
        case 64:
            code.STLR(oaknut::XReg{value_idx}, Xscratch0);
            break;
        case 128:
            code.DMB(oaknut::BarrierOp::ISH);
            code.STR(oaknut::QReg{value_idx}, Xscratch0);
            code.DMB(oaknut::BarrierOp::ISH);
            break;
        default:
            ASSERT_FALSE("Invalid bitsize");
        }
    } else {
        fastmem_location = code.xptr<CodePtr>();

        switch (bitsize) {
        case 8:
            code.STRB(oaknut::WReg{value_idx}, Xbase, Roffset, index_ext);
            break;
        case 16:
            code.STRH(oaknut::WReg{value_idx}, Xbase, Roffset, index_ext);
            break;
        case 32:
            code.STR(oaknut::WReg{value_idx}, Xbase, Roffset, index_ext);
            break;
        case 64:
            code.STR(oaknut::XReg{value_idx}, Xbase, Roffset, index_ext);
            break;
        case 128:
            code.STR(oaknut::QReg{value_idx}, Xbase, Roffset, index_ext);
            break;
        default:
            ASSERT_FALSE("Invalid bitsize");
        }
    }

    return fastmem_location;
}

template<size_t bitsize>
CodePtr EmitMemoryLdrVec(oaknut::CodeGenerator& code, int value_idx, oaknut::XReg Xbase, oaknut::XReg Xoffset, bool extend32) {
    static_assert(bitsize == 32 || bitsize == 64 || bitsize == 128);
    const auto index_ext = extend32 ? oaknut::IndexExt::UXTW : oaknut::IndexExt::LSL;
    const auto Roffset = extend32 ? oaknut::RReg{Xoffset.toW()} : oaknut::RReg{Xoffset};
    const CodePtr fastmem_location = code.xptr<CodePtr>();
    if constexpr (bitsize == 32) {
        code.LDR(oaknut::SReg{value_idx}, Xbase, Roffset, index_ext);
    } else if constexpr (bitsize == 64) {
        code.LDR(oaknut::DReg{value_idx}, Xbase, Roffset, index_ext);
    } else {
        code.LDR(oaknut::QReg{value_idx}, Xbase, Roffset, index_ext);
    }
    return fastmem_location;
}

template<size_t bitsize>
CodePtr EmitMemoryStrVec(oaknut::CodeGenerator& code, int value_idx, oaknut::XReg Xbase, oaknut::XReg Xoffset, bool extend32) {
    static_assert(bitsize == 32 || bitsize == 64 || bitsize == 128);
    const auto index_ext = extend32 ? oaknut::IndexExt::UXTW : oaknut::IndexExt::LSL;
    const auto Roffset = extend32 ? oaknut::RReg{Xoffset.toW()} : oaknut::RReg{Xoffset};
    const CodePtr fastmem_location = code.xptr<CodePtr>();
    if constexpr (bitsize == 32) {
        code.STR(oaknut::SReg{value_idx}, Xbase, Roffset, index_ext);
    } else if constexpr (bitsize == 64) {
        code.STR(oaknut::DReg{value_idx}, Xbase, Roffset, index_ext);
    } else {
        code.STR(oaknut::QReg{value_idx}, Xbase, Roffset, index_ext);
    }
    return fastmem_location;
}

template<size_t bitsize>
void InlinePageTableEmitReadMemory(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    auto args = ctx.reg_alloc.GetArgumentInfo(inst);
    auto Xaddr = ctx.reg_alloc.ReadX(args[1]);
    auto Rvalue = [&] {
        if constexpr (bitsize == 128) {
            return ctx.reg_alloc.WriteQ(inst);
        } else {
            return ctx.reg_alloc.WriteReg<std::max<std::size_t>(bitsize, 32)>(inst);
        }
    }();
    const bool ordered = IsOrdered(args[2].GetImmediateAccType());
    // FPSR stays live: the access itself does not touch it and the wrapped trampolines preserve it
    ctx.reg_alloc.SpillFlags();
    RegAlloc::Realize(Xaddr, Rvalue);

    SharedLabel fallback = GenSharedLabel(), end = GenSharedLabel();

    const auto [Xbase, Xoffset] = InlinePageTableEmitVAddrLookup<bitsize>(code, ctx, Xaddr, fallback);
    EmitMemoryLdr<bitsize>(code, Rvalue->index(), Xbase, Xoffset, ordered);

    ctx.deferred_emits.emplace_back([&code, &ctx, inst, Xaddr = *Xaddr, Rvalue = *Rvalue, ordered, fallback, end] {
        code.l(*fallback);
        code.MOV(Xscratch0, Xaddr);
        EmitRelocation(code, ctx, WrappedReadMemoryLinkTarget(bitsize));
        if (ordered) {
            code.DMB(oaknut::BarrierOp::ISH);
        }
        if constexpr (bitsize == 128) {
            code.MOV(Rvalue.B16(), Q0.B16());
        } else {
            code.MOV(Rvalue.toX(), Xscratch0);
        }
        ctx.conf.emit_check_memory_abort(code, ctx, inst, *end);
        code.B(*end);
    });

    code.l(*end);
}

template<size_t bitsize>
void InlinePageTableEmitWriteMemory(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    auto args = ctx.reg_alloc.GetArgumentInfo(inst);
    auto Xaddr = ctx.reg_alloc.ReadX(args[1]);
    auto Rvalue = [&] {
        if constexpr (bitsize == 128) {
            return ctx.reg_alloc.ReadQ(args[2]);
        } else {
            return ctx.reg_alloc.ReadReg<std::max<std::size_t>(bitsize, 32)>(args[2]);
        }
    }();
    const bool ordered = IsOrdered(args[3].GetImmediateAccType());
    // FPSR stays live: the access itself does not touch it and the wrapped trampolines preserve it
    ctx.reg_alloc.SpillFlags();
    RegAlloc::Realize(Xaddr, Rvalue);

    SharedLabel fallback = GenSharedLabel(), end = GenSharedLabel();

    const auto [Xbase, Xoffset] = InlinePageTableEmitVAddrLookup<bitsize>(code, ctx, Xaddr, fallback);
    EmitMemoryStr<bitsize>(code, Rvalue->index(), Xbase, Xoffset, ordered);

    ctx.deferred_emits.emplace_back([&code, &ctx, inst, Xaddr = *Xaddr, Rvalue = *Rvalue, ordered, fallback, end] {
        code.l(*fallback);
        if constexpr (bitsize == 128) {
            code.MOV(Xscratch0, Xaddr);
            code.MOV(Q0.B16(), Rvalue.B16());
        } else {
            code.MOV(Xscratch0, Xaddr);
            code.MOV(Xscratch1, Rvalue.toX());
        }
        if (ordered) {
            code.DMB(oaknut::BarrierOp::ISH);
        }
        EmitRelocation(code, ctx, WrappedWriteMemoryLinkTarget(bitsize));
        if (ordered) {
            code.DMB(oaknut::BarrierOp::ISH);
        }
        ctx.conf.emit_check_memory_abort(code, ctx, inst, *end);
        code.B(*end);
    });

    code.l(*end);
}

std::optional<DoNotFastmemMarker> ShouldFastmem(EmitContext& ctx, IR::Inst* inst) {
    if (!ctx.conf.fastmem_pointer || !ctx.fastmem.SupportsFastmem()) {
        return std::nullopt;
    }

    const auto marker = std::make_tuple(ctx.block.Location(), inst->GetName());
    if (ctx.fastmem.ShouldFastmem(marker)) {
        return marker;
    }
    return std::nullopt;
}

inline bool ShouldExt32(EmitContext& ctx) {
    return ctx.conf.fastmem_address_space_bits == 32 && ctx.conf.silently_mirror_fastmem;
}

// May use Xscratch0 as scratch register
// Address to read/write = [ret0 + ret1], ret0 is always Xfastmem and ret1 is either Xaddr or Xscratch0
// Trashes NZCV
template<size_t bitsize>
std::pair<oaknut::XReg, oaknut::XReg> FastmemEmitVAddrLookup(oaknut::CodeGenerator& code, EmitContext& ctx, oaknut::XReg Xaddr, const SharedLabel& fallback) {
    if (ctx.conf.fastmem_address_space_bits == 64 || ShouldExt32(ctx)) {
        return std::make_pair(Xfastmem, Xaddr);
    }

    if (ctx.conf.silently_mirror_fastmem) {
        code.UBFX(Xscratch0, Xaddr, 0, ctx.conf.fastmem_address_space_bits);
        return std::make_pair(Xfastmem, Xscratch0);
    }

    code.LSR(Xscratch0, Xaddr, ctx.conf.fastmem_address_space_bits);
    code.CBNZ(Xscratch0, *fallback);
    return std::make_pair(Xfastmem, Xaddr);
}

// The access at a host pointer (guest_pointers.h)
template<size_t bitsize, bool load, bool vec>
CodePtr EmitPointerAccess(oaknut::CodeGenerator& code, int value_idx, oaknut::XReg Xpointer, s32 offset, bool sign = false) {
    const CodePtr fastmem_location = code.xptr<CodePtr>();
    static_assert(bitsize != 128 || vec);
    {
        constexpr u32 size = bitsize == 128 ? 4 : bitsize == 64 ? 3 : bitsize == 32 ? 2 : bitsize == 16 ? 1 : 0;
        // LDR/STR (immediate) with a scaled unsigned or an unscaled signed offset
        u32 instruction = 0x3800'0000 | (size == 4 ? 1u << 23 : size << 30) | (vec ? 1u << 26 : 0) | (load ? 1u << 22 : 0) | (static_cast<u32>(Xpointer.index()) << 5) | static_cast<u32>(value_idx);
        if (offset >= 0 && offset % static_cast<s32>(bitsize / 8) == 0) {
            instruction |= (1u << 24) | (static_cast<u32>(offset) >> size << 10);
        } else {
            instruction |= (static_cast<u32>(offset) & 0x1FF) << 12;
        }
        // LDRSB, LDRSH to a W register
        instruction |= sign ? 1u << 23 : 0;
        code.dw(instruction);
    }
    return fastmem_location;
}

// Behind a fault: the address of the access to Xscratch0
static void EmitGuestAddress(oaknut::CodeGenerator& code, EmitContext& ctx, const IR::Inst* access, oaknut::XReg Xaddr, const s32* pointer_offset) {
    if (!pointer_offset) {
        code.MOV(Xscratch0, Xaddr);
        return;
    }
    code.MOV(Wscratch1, static_cast<u32>(*pointer_offset));
    if (ctx.guest_pointers.IsPointer(access->GetArg(1).GetInst())) {
        code.SUB(Xscratch0, Xaddr, Xfastmem);
        code.ADD(Wscratch0, Wscratch0, Wscratch1);
    } else {
        code.ADD(Wscratch0, Xaddr.toW(), Wscratch1);
    }
}

// A whole vector with calls for its doublewords. emit_address leaves the address in Xscratch0; it may change Xscratch1.
template<typename EmitAddress>
static void EmitCallsReadVector(oaknut::CodeGenerator& code, EmitContext& ctx, oaknut::QReg Qvalue, EmitAddress emit_address) {
    emit_address();
    EmitRelocation(code, ctx, WrappedReadMemoryLinkTarget(64));
    code.FMOV(Qvalue.toD(), Xscratch0);
    emit_address();
    code.ADD(Wscratch0, Wscratch0, 8);
    EmitRelocation(code, ctx, WrappedReadMemoryLinkTarget(64));
    code.INS(Qvalue.Delem()[1], Xscratch0);
}

template<typename EmitAddress>
static void EmitCallsWriteVector(oaknut::CodeGenerator& code, EmitContext& ctx, oaknut::QReg Qvalue, EmitAddress emit_address) {
    emit_address();
    code.FMOV(Xscratch1, Qvalue.toD());
    EmitRelocation(code, ctx, WrappedWriteMemoryLinkTarget(64));
    emit_address();
    code.ADD(Wscratch0, Wscratch0, 8);
    code.UMOV(Xscratch1, Qvalue.Delem()[1]);
    EmitRelocation(code, ctx, WrappedWriteMemoryLinkTarget(64));
}

// The pointer for an access of UseGuestPointers whose address operand is in Xaddr
static oaknut::XReg EmitPointerOf(oaknut::CodeGenerator& code, EmitContext& ctx, const IR::Inst* access, oaknut::XReg Xaddr) {
    if (ctx.guest_pointers.IsPointer(access->GetArg(1).GetInst()) || Xaddr.index() == host_stack_pointer) {
        return Xaddr;
    }
    // SP, but its value is not in its own register now
    code.ADD(Xscratch0, Xfastmem, Xaddr.toW(), UXTW);
    return Xscratch0;
}

template<size_t bitsize>
void FastmemEmitReadMemory(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst, DoNotFastmemMarker marker) {
    auto args = ctx.reg_alloc.GetArgumentInfo(inst);
    auto Xaddr = ctx.reg_alloc.ReadX(args[1]);
    auto Rvalue = [&] {
        if constexpr (bitsize == 128) {
            return ctx.reg_alloc.WriteQ(inst);
        } else {
            return ctx.reg_alloc.WriteReg<std::max<std::size_t>(bitsize, 32)>(inst);
        }
    }();
    const bool ordered = IsOrdered(args[2].GetImmediateAccType());
    // FPSR stays live: the access itself does not touch it and the wrapped trampolines preserve it
    if (!ctx.conf.PlainFastmem()) {
        ctx.reg_alloc.SpillFlags();
    }
    RegAlloc::Realize(Xaddr, Rvalue);

    SharedLabel fallback = GenSharedLabel(), end = GenSharedLabel();

    const auto [Xbase, Xoffset] = FastmemEmitVAddrLookup<bitsize>(code, ctx, Xaddr, fallback);
    const s32* const pointer_offset = ctx.guest_pointers.OffsetOf(inst);
    const bool sign = ctx.SignedRead(inst);
    const auto fastmem_location = pointer_offset ? EmitPointerAccess<bitsize, true, false>(code, Rvalue->index(), EmitPointerOf(code, ctx, inst, Xaddr), *pointer_offset, sign)
                                                 : EmitMemoryLdr<bitsize>(code, Rvalue->index(), Xbase, Xoffset, ordered, ShouldExt32(ctx), sign);

    ctx.deferred_emits.emplace_back([&code, &ctx, inst, marker, pointer_offset, Xaddr = *Xaddr, Rvalue = *Rvalue, ordered, sign, fallback, end, fastmem_location] {
        ctx.ebi.fastmem_patch_info.emplace_back(
            fastmem_location - ctx.ebi.entry_point,
            FastmemPatchInfo{
                .marker = marker,
                .fc = FakeCall{
                    .call_pc = mcl::bit_cast<u64>(code.xptr<void*>()),
                },
                .recompile = ctx.conf.recompile_on_fastmem_failure,
            });

        code.l(*fallback);
        EmitGuestAddress(code, ctx, inst, Xaddr, pointer_offset);
        EmitRelocation(code, ctx, WrappedReadMemoryLinkTarget(bitsize));
        if (ordered) {
            code.DMB(oaknut::BarrierOp::ISH);
        }
        if constexpr (bitsize == 128) {
            code.MOV(Rvalue.B16(), Q0.B16());
        } else if (bitsize <= 16 && sign) {
            code.SBFX(Rvalue.toW(), Wscratch0, 0, bitsize);
        } else {
            code.MOV(Rvalue.toX(), Xscratch0);
        }
        ctx.conf.emit_check_memory_abort(code, ctx, inst, *end);
        code.B(*end);
    });

    code.l(*end);
}

template<size_t bitsize>
void FastmemEmitReadMemoryVec(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst, DoNotFastmemMarker marker) {
    auto args = ctx.reg_alloc.GetArgumentInfo(inst);
    auto Xaddr = ctx.reg_alloc.ReadX(args[1]);
    auto Rvalue = ctx.reg_alloc.WriteVec<bitsize>(inst);
    // FPSR stays live: the access itself does not touch it and the wrapped trampolines preserve it
    if (!ctx.conf.PlainFastmem()) {
        ctx.reg_alloc.SpillFlags();
    }
    RegAlloc::Realize(Xaddr, Rvalue);

    SharedLabel fallback = GenSharedLabel(), end = GenSharedLabel();

    const auto [Xbase, Xoffset] = FastmemEmitVAddrLookup<bitsize>(code, ctx, Xaddr, fallback);
    const s32* const pointer_offset = ctx.guest_pointers.OffsetOf(inst);
    const auto fastmem_location = pointer_offset ? EmitPointerAccess<bitsize, true, true>(code, Rvalue->index(), EmitPointerOf(code, ctx, inst, Xaddr), *pointer_offset)
                                                 : EmitMemoryLdrVec<bitsize>(code, Rvalue->index(), Xbase, Xoffset, ShouldExt32(ctx));

    ctx.deferred_emits.emplace_back([&code, &ctx, inst, marker, pointer_offset, Xaddr = *Xaddr, Rvalue = *Rvalue, fallback, end, fastmem_location] {
        ctx.ebi.fastmem_patch_info.emplace_back(
            fastmem_location - ctx.ebi.entry_point,
            FastmemPatchInfo{
                .marker = marker,
                .fc = FakeCall{
                    .call_pc = mcl::bit_cast<u64>(code.xptr<void*>()),
                },
                .recompile = ctx.conf.recompile_on_fastmem_failure,
            });

        code.l(*fallback);
        if constexpr (bitsize == 128) {
            EmitCallsReadVector(code, ctx, Rvalue, [&] { EmitGuestAddress(code, ctx, inst, Xaddr, pointer_offset); });
        } else {
            EmitGuestAddress(code, ctx, inst, Xaddr, pointer_offset);
            EmitRelocation(code, ctx, WrappedReadMemoryLinkTarget(bitsize));
            if constexpr (bitsize == 32) {
                code.FMOV(Rvalue, Wscratch0);
            } else {
                code.FMOV(Rvalue, Xscratch0);
            }
        }
        ctx.conf.emit_check_memory_abort(code, ctx, inst, *end);
        code.B(*end);
    });

    code.l(*end);
}

template<size_t bitsize>
void FastmemEmitWriteMemory(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst, DoNotFastmemMarker marker) {
    auto args = ctx.reg_alloc.GetArgumentInfo(inst);
    auto Xaddr = ctx.reg_alloc.ReadX(args[1]);
    auto Rvalue = [&] {
        if constexpr (bitsize == 128) {
            return ctx.reg_alloc.ReadQ(args[2]);
        } else {
            return ctx.reg_alloc.ReadReg<std::max<std::size_t>(bitsize, 32)>(args[2]);
        }
    }();
    const bool ordered = IsOrdered(args[3].GetImmediateAccType());
    // FPSR stays live: the access itself does not touch it and the wrapped trampolines preserve it
    if (!ctx.conf.PlainFastmem()) {
        ctx.reg_alloc.SpillFlags();
    }
    ctx.reg_alloc.MayUseZeroRegister(ctx.conf.PlainFastmem());
    RegAlloc::Realize(Xaddr, Rvalue);
    ctx.reg_alloc.MayUseZeroRegister(false);

    SharedLabel fallback = GenSharedLabel(), end = GenSharedLabel();

    const auto [Xbase, Xoffset] = FastmemEmitVAddrLookup<bitsize>(code, ctx, Xaddr, fallback);
    const s32* const pointer_offset = ctx.guest_pointers.OffsetOf(inst);
    const auto fastmem_location = pointer_offset ? EmitPointerAccess<bitsize, false, false>(code, Rvalue->index(), EmitPointerOf(code, ctx, inst, Xaddr), *pointer_offset)
                                                 : EmitMemoryStr<bitsize>(code, Rvalue->index(), Xbase, Xoffset, ordered, ShouldExt32(ctx));

    ctx.deferred_emits.emplace_back([&code, &ctx, inst, marker, pointer_offset, Xaddr = *Xaddr, Rvalue = *Rvalue, ordered, fallback, end, fastmem_location] {
        ctx.ebi.fastmem_patch_info.emplace_back(
            fastmem_location - ctx.ebi.entry_point,
            FastmemPatchInfo{
                .marker = marker,
                .fc = FakeCall{
                    .call_pc = mcl::bit_cast<u64>(code.xptr<void*>()),
                },
                .recompile = ctx.conf.recompile_on_fastmem_failure,
            });

        code.l(*fallback);
        if constexpr (bitsize == 128) {
            EmitGuestAddress(code, ctx, inst, Xaddr, pointer_offset);
            code.MOV(Q0.B16(), Rvalue.B16());
        } else {
            EmitGuestAddress(code, ctx, inst, Xaddr, pointer_offset);
            code.MOV(Xscratch1, Rvalue.toX());
        }
        if (ordered) {
            code.DMB(oaknut::BarrierOp::ISH);
        }
        EmitRelocation(code, ctx, WrappedWriteMemoryLinkTarget(bitsize));
        if (ordered) {
            code.DMB(oaknut::BarrierOp::ISH);
        }
        ctx.conf.emit_check_memory_abort(code, ctx, inst, *end);
        code.B(*end);
    });

    code.l(*end);
}

template<size_t bitsize>
void FastmemEmitWriteMemoryVec(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst, DoNotFastmemMarker marker) {
    auto args = ctx.reg_alloc.GetArgumentInfo(inst);
    auto Xaddr = ctx.reg_alloc.ReadX(args[1]);
    auto Rvalue = ctx.reg_alloc.ReadVec<bitsize>(args[2]);
    // FPSR stays live: the access itself does not touch it and the wrapped trampolines preserve it
    if (!ctx.conf.PlainFastmem()) {
        ctx.reg_alloc.SpillFlags();
    }
    RegAlloc::Realize(Xaddr, Rvalue);

    SharedLabel fallback = GenSharedLabel(), end = GenSharedLabel();

    const auto [Xbase, Xoffset] = FastmemEmitVAddrLookup<bitsize>(code, ctx, Xaddr, fallback);
    const s32* const pointer_offset = ctx.guest_pointers.OffsetOf(inst);
    const auto fastmem_location = pointer_offset ? EmitPointerAccess<bitsize, false, true>(code, Rvalue->index(), EmitPointerOf(code, ctx, inst, Xaddr), *pointer_offset)
                                                 : EmitMemoryStrVec<bitsize>(code, Rvalue->index(), Xbase, Xoffset, ShouldExt32(ctx));

    ctx.deferred_emits.emplace_back([&code, &ctx, inst, marker, pointer_offset, Xaddr = *Xaddr, Rvalue = *Rvalue, fallback, end, fastmem_location] {
        ctx.ebi.fastmem_patch_info.emplace_back(
            fastmem_location - ctx.ebi.entry_point,
            FastmemPatchInfo{
                .marker = marker,
                .fc = FakeCall{
                    .call_pc = mcl::bit_cast<u64>(code.xptr<void*>()),
                },
                .recompile = ctx.conf.recompile_on_fastmem_failure,
            });

        code.l(*fallback);
        if constexpr (bitsize == 128) {
            EmitCallsWriteVector(code, ctx, Rvalue, [&] { EmitGuestAddress(code, ctx, inst, Xaddr, pointer_offset); });
        } else {
            EmitGuestAddress(code, ctx, inst, Xaddr, pointer_offset);
            if constexpr (bitsize == 32) {
                code.FMOV(Wscratch1, Rvalue);
            } else {
                code.FMOV(Xscratch1, Rvalue);
            }
            EmitRelocation(code, ctx, WrappedWriteMemoryLinkTarget(bitsize));
        }
        ctx.conf.emit_check_memory_abort(code, ctx, inst, *end);
        code.B(*end);
    });

    code.l(*end);
}

}  // namespace

// one_by_one: emits the accesses as calls, for when the instruction faults
template<typename OneByOne>
static void EmitPair(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* first, IR::Inst* second, u32 instruction, oaknut::XReg Xpointer, int first_reg, int second_reg, OneByOne one_by_one) {
    const s32* const first_offset = ctx.guest_pointers.OffsetOf(first);
    const s32* const second_offset = ctx.guest_pointers.OffsetOf(second);
    const s32 low = std::min(*first_offset, *second_offset);
    const s32 size = std::max(*first_offset, *second_offset) - low;
    if (*second_offset < *first_offset) {
        std::swap(first_reg, second_reg);
    }

    SharedLabel end = GenSharedLabel();
    const CodePtr fastmem_location = code.xptr<CodePtr>();
    code.dw(instruction | ((static_cast<u32>(low / size) & 0x7F) << 15) | (static_cast<u32>(second_reg) << 10) | (static_cast<u32>(Xpointer.index()) << 5) | static_cast<u32>(first_reg));

    ctx.deferred_emits.emplace_back([&code, &ctx, first, first_offset, second_offset, one_by_one, end, fastmem_location] {
        ctx.ebi.fastmem_patch_info.emplace_back(
            fastmem_location - ctx.ebi.entry_point,
            FastmemPatchInfo{
                .marker = std::make_tuple(ctx.block.Location(), first->GetName()),
                .fc = FakeCall{
                    .call_pc = mcl::bit_cast<u64>(code.xptr<void*>()),
                },
                .recompile = ctx.conf.recompile_on_fastmem_failure,
            });
        one_by_one(first_offset, second_offset);
        code.B(*end);
    });

    code.l(*end);
}

template<size_t bitsize, bool vec>
static void EmitLoadPair(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* first, IR::Inst* second, u32 instruction) {
    auto args = ctx.reg_alloc.GetArgumentInfo(first);
    auto second_args = ctx.reg_alloc.GetArgumentInfo(second);
    auto Xpointer = ctx.reg_alloc.ReadX(args[1]);
    const auto result = [&](IR::Inst* inst) {
        if constexpr (vec) {
            return ctx.reg_alloc.WriteVec<bitsize>(inst);
        } else {
            return ctx.reg_alloc.WriteReg<bitsize>(inst);
        }
    };
    auto Rfirst = result(first);
    auto Rsecond = result(second);
    RegAlloc::Realize(Xpointer, Rfirst, Rsecond);

    EmitPair(code, ctx, first, second, instruction, EmitPointerOf(code, ctx, first, Xpointer), Rfirst->index(), Rsecond->index(), [&code, &ctx, first, Xpointer = *Xpointer, Rfirst = *Rfirst, Rsecond = *Rsecond](const s32* first_offset, const s32* second_offset) {
        const auto load = [&](auto Rvalue, const s32* offset) {
            if constexpr (bitsize == 128) {
                EmitCallsReadVector(code, ctx, Rvalue, [&] { EmitGuestAddress(code, ctx, first, Xpointer, offset); });
                return;
            } else {
            EmitGuestAddress(code, ctx, first, Xpointer, offset);
            EmitRelocation(code, ctx, WrappedReadMemoryLinkTarget(bitsize));
            if constexpr (vec && bitsize == 32) {
                code.FMOV(Rvalue, Wscratch0);
            } else if constexpr (vec) {
                code.FMOV(Rvalue, Xscratch0);
            } else {
                code.MOV(Rvalue.toX(), Xscratch0);
            }
            }
        };
        load(Rfirst, first_offset);
        load(Rsecond, second_offset);
    });
}

template<size_t bitsize, bool vec>
static void EmitStorePair(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* first, IR::Inst* second, u32 instruction) {
    auto args = ctx.reg_alloc.GetArgumentInfo(first);
    auto second_args = ctx.reg_alloc.GetArgumentInfo(second);
    auto Xpointer = ctx.reg_alloc.ReadX(args[1]);
    const auto value = [&](Argument& arg) {
        if constexpr (vec) {
            return ctx.reg_alloc.ReadVec<bitsize>(arg);
        } else {
            return ctx.reg_alloc.ReadReg<bitsize>(arg);
        }
    };
    auto Rfirst = value(args[2]);
    auto Rsecond = value(second_args[2]);
    ctx.reg_alloc.MayUseZeroRegister(ctx.conf.PlainFastmem());
    RegAlloc::Realize(Xpointer, Rfirst, Rsecond);
    ctx.reg_alloc.MayUseZeroRegister(false);

    EmitPair(code, ctx, first, second, instruction, EmitPointerOf(code, ctx, first, Xpointer), Rfirst->index(), Rsecond->index(), [&code, &ctx, first, Xpointer = *Xpointer, Rfirst = *Rfirst, Rsecond = *Rsecond](const s32* first_offset, const s32* second_offset) {
        const auto store = [&](auto Rvalue, const s32* offset) {
            if constexpr (bitsize == 128) {
                EmitCallsWriteVector(code, ctx, Rvalue, [&] { EmitGuestAddress(code, ctx, first, Xpointer, offset); });
                return;
            } else {
            EmitGuestAddress(code, ctx, first, Xpointer, offset);
            if constexpr (vec && bitsize == 32) {
                code.FMOV(Wscratch1, Rvalue);
            } else if constexpr (vec) {
                code.FMOV(Xscratch1, Rvalue);
            } else {
                code.MOV(Xscratch1, Rvalue.toX());
            }
            EmitRelocation(code, ctx, WrappedWriteMemoryLinkTarget(bitsize));
            }
        };
        store(Rfirst, first_offset);
        store(Rsecond, second_offset);
    });
}

bool EmitMemoryPair(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* first, IR::Inst* second) {
    // LDP and STP with a signed offset
    switch (first->GetOpcode()) {
    case IR::Opcode::A32ReadMemory32:
    case IR::Opcode::A32ReadMemory64: {
        const bool is64 = first->GetOpcode() == IR::Opcode::A32ReadMemory64;
        const bool vec = ctx.OnlyToExtendedRegisters(first);
        if (vec != ctx.OnlyToExtendedRegisters(second)) {
            return false;
        }
        if (vec) {
            is64 ? EmitLoadPair<64, true>(code, ctx, first, second, 0x6D40'0000) : EmitLoadPair<32, true>(code, ctx, first, second, 0x2D40'0000);
        } else {
            is64 ? EmitLoadPair<64, false>(code, ctx, first, second, 0xA940'0000) : EmitLoadPair<32, false>(code, ctx, first, second, 0x2940'0000);
        }
        return true;
    }
    case IR::Opcode::A32ReadMemory128:
        EmitLoadPair<128, true>(code, ctx, first, second, 0xAD40'0000);
        return true;
    case IR::Opcode::A32WriteMemory128:
        EmitStorePair<128, true>(code, ctx, first, second, 0xAD00'0000);
        return true;
    case IR::Opcode::A32WriteMemory32:
    case IR::Opcode::A32WriteMemory64: {
        const bool is64 = first->GetOpcode() == IR::Opcode::A32WriteMemory64;
        const bool vec = ctx.reg_alloc.IsInFpr(first->GetArg(2));
        if (vec != ctx.reg_alloc.IsInFpr(second->GetArg(2))) {
            return false;
        }
        if (vec) {
            is64 ? EmitStorePair<64, true>(code, ctx, first, second, 0x6D00'0000) : EmitStorePair<32, true>(code, ctx, first, second, 0x2D00'0000);
        } else {
            is64 ? EmitStorePair<64, false>(code, ctx, first, second, 0xA900'0000) : EmitStorePair<32, false>(code, ctx, first, second, 0x2900'0000);
        }
        return true;
    }
    default:
        return false;
    }
}

template<size_t bitsize>
void EmitReadMemory(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    if constexpr (bitsize == 128) {
        if (const auto marker = ShouldFastmem(ctx, inst)) {
            FastmemEmitReadMemoryVec<128>(code, ctx, inst, *marker);
        } else {
            auto args = ctx.reg_alloc.GetArgumentInfo(inst);
            auto Xaddr = ctx.reg_alloc.ReadX(args[1]);
            auto Qvalue = ctx.reg_alloc.WriteQ(inst);
            ctx.reg_alloc.SpillFlags();
            RegAlloc::Realize(Xaddr, Qvalue);
            EmitCallsReadVector(code, ctx, Qvalue, [&] { code.MOV(Xscratch0, Xaddr); });
        }
    } else if (const auto marker = ShouldFastmem(ctx, inst)) {
        if constexpr (bitsize == 32 || bitsize == 64) {
            if (ctx.OnlyToExtendedRegisters(inst) && !IsOrdered(inst->GetArg(2).GetAccType())) {
                FastmemEmitReadMemoryVec<bitsize>(code, ctx, inst, *marker);
                return;
            }
        }
        FastmemEmitReadMemory<bitsize>(code, ctx, inst, *marker);
    } else if (ctx.conf.page_table_pointer != 0) {
        InlinePageTableEmitReadMemory<bitsize>(code, ctx, inst);
    } else {
        CallbackOnlyEmitReadMemory<bitsize>(code, ctx, inst);
    }
}

// The exclusive accesses do in code what VersionedMonitor does: same reservation, same counters, so the calls behind a fault (an address
// that is not mapped or not aligned) and other processors that make calls fit in. None of it touches the flags.
static constexpr size_t reservation_number = offsetof(VersionedMonitor::Reservation, number);
static constexpr size_t reservation_value = offsetof(VersionedMonitor::Reservation, value);
static_assert(offsetof(VersionedMonitor::Reservation, address) == 0 && reservation_number == 8);

static bool ExclusiveInCode(const EmitContext& ctx) {
    return ctx.conf.PlainFastmem() && ctx.conf.fastmem_address_space_bits == 32;
}

// Xcounter: the counter of the granule. Changes Xscratch1.
static void EmitExclusiveCounter(oaknut::CodeGenerator& code, EmitContext& ctx, oaknut::XReg Xcounter, oaknut::XReg Xaddr) {
    code.LDR(Xcounter, Xstate, ctx.conf.state_exclusive_counters_offset);
    code.AND(Xscratch1, Xaddr, VersionedMonitor::counter_address_mask);
    code.ADD(Xcounter, Xcounter, Xscratch1, LSL, VersionedMonitor::counter_address_shift);
}

static void AddExclusivePatchInfo(oaknut::CodeGenerator& code, EmitContext& ctx, DoNotFastmemMarker marker, CodePtr access) {
    ctx.ebi.fastmem_patch_info.emplace_back(
        access - ctx.ebi.entry_point,
        FastmemPatchInfo{
            .marker = marker,
            .fc = FakeCall{
                .call_pc = mcl::bit_cast<u64>(code.xptr<void*>()),
            },
            .recompile = ctx.conf.recompile_on_fastmem_failure,
        });
}

static bool KernelSendsEvents() {
#if defined(__linux__)
    static const bool sends = (getauxval(AT_HWCAP) & HWCAP_EVTSTRM) != 0;
    return sends;
#else
    return false;
#endif
}

static const IR::Inst* Behind(const IR::Value& value, std::initializer_list<IR::Opcode> skipped) {
    const IR::Inst* inst = value.IsImmediate() ? nullptr : value.GetInst();
    while (inst && std::find(skipped.begin(), skipped.end(), inst->GetOpcode()) != skipped.end()) {
        inst = inst->GetArg(0).IsImmediate() ? nullptr : inst->GetArg(0).GetInst();
    }
    return inst;
}

std::optional<WaitedLoad> FindWaitedLoad(EmitContext& ctx) {
    if (!ExclusiveInCode(ctx) || !KernelSendsEvents()) {
        return std::nullopt;
    }
    const IR::Inst* load = nullptr;
    std::array<const IR::Inst*, guest_register_count> holds{};  // what the registers get in the end
    u32 read = 0, written = 0;
    for (const IR::Inst& inst : ctx.block) {
        switch (inst.GetOpcode()) {
        case IR::Opcode::A32GetRegister:
            read |= 1u << static_cast<u32>(inst.GetArg(0).GetA32RegRef());
            break;
        case IR::Opcode::A32SetRegister:
            written |= 1u << static_cast<u32>(inst.GetArg(0).GetA32RegRef());
            if (const size_t reg = static_cast<size_t>(inst.GetArg(0).GetA32RegRef()); reg < holds.size()) {
                holds[reg] = Behind(inst.GetArg(1), {IR::Opcode::Identity, IR::Opcode::ZeroExtendByteToWord, IR::Opcode::ZeroExtendHalfToWord});
            }
            break;
        case IR::Opcode::A32SetCpsrNZCV:
        case IR::Opcode::A32SetCpsrNZ:
        case IR::Opcode::A32SetCpsrNZC:
        case IR::Opcode::A32SetCheckBit:  // a comparison with zero that went into the branch
            break;
        case IR::Opcode::A32ExclusiveReadMemory32:
        case IR::Opcode::A32ReadMemory8:
        case IR::Opcode::A32ReadMemory16:
        case IR::Opcode::A32ReadMemory32:
            if (load) {
                return std::nullopt;
            }
            load = &inst;
            break;
        default:
            if (inst.IsMemoryReadOrWrite() || inst.MayHaveSideEffects() || inst.ReadsFromCPSR()) {
                return std::nullopt;
            }
            break;
        }
    }
    // (a register that comes in and is changed: the next round is another one)
    if (!load || (read & written) != 0) {
        return std::nullopt;
    }
    WaitedLoad waited{.load = load};
    if (load->GetOpcode() == IR::Opcode::A32ExclusiveReadMemory32) {
        return waited;
    }
    const IR::Inst* address = Behind(load->GetArg(1), {IR::Opcode::Identity});
    if (address && address->GetOpcode() == IR::Opcode::Add32 && address->GetArg(1).IsImmediate() && address->GetArg(2).IsImmediate()) {
        waited.offset = address->GetArg(1).GetU32() + (address->GetArg(2).GetU1() ? 1 : 0);
        address = Behind(address->GetArg(0), {IR::Opcode::Identity});
    }
    const auto value = std::find(holds.begin(), holds.end(), load);
    if (!address || address->GetOpcode() != IR::Opcode::A32GetRegister || waited.offset > 0xFFF || value == holds.end()) {
        return std::nullopt;
    }
    waited.address_register = static_cast<int>(address->GetArg(0).GetA32RegRef());
    waited.value_register = static_cast<int>(value - holds.begin());
    return waited.address_register < guest_register_count ? std::optional{waited} : std::nullopt;
}

void EmitWaitForChange(oaknut::CodeGenerator& code, EmitContext& ctx, const WaitedLoad& waited) {
    const auto marker = ShouldFastmem(ctx, const_cast<IR::Inst*>(waited.load));
    if (!marker) {
        return;
    }
    const size_t reservation = ctx.conf.state_exclusive_offset;
    SharedLabel again = GenSharedLabel();
    oaknut::WReg Wknown = Wscratch1;
    if (waited.address_register < 0) {
        code.LDR(Wscratch0, Xstate, reservation);
        code.LDR(Wscratch1, Xstate, reservation + reservation_value);
    } else {
        code.ADD(Wscratch0, oaknut::WReg{HostRegisterOfGuest(waited.address_register)}, waited.offset);
        Wknown = oaknut::WReg{HostRegisterOfGuest(waited.value_register)};
    }
    // an exclusive load has to be aligned, a plain one of the guest does not
    const auto opcode = waited.load->GetOpcode();
    if (opcode == IR::Opcode::A32ReadMemory32) {
        code.TBNZ(Wscratch0, 1, *again);
    }
    if (opcode == IR::Opcode::A32ReadMemory32 || opcode == IR::Opcode::A32ReadMemory16) {
        code.TBNZ(Wscratch0, 0, *again);
    }
    code.ADD(Xscratch0, Xfastmem, Xscratch0);
    const auto access = code.xptr<CodePtr>();
    // from here on a store of anybody to the memory is an event
    if (opcode == IR::Opcode::A32ReadMemory8) {
        code.LDAXRB(Wscratch0, Xscratch0);
    } else if (opcode == IR::Opcode::A32ReadMemory16) {
        code.LDAXRH(Wscratch0, Xscratch0);
    } else {
        code.LDAXR(Wscratch0, Xscratch0);
    }
    code.EOR(Wscratch0, Wscratch0, Wknown);
    code.CBNZ(Wscratch0, *again);
    code.WFE();
    AddExclusivePatchInfo(code, ctx, *marker, access);
    code.l(*again);
}

template<size_t bitsize>
void EmitExclusiveReadMemory(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    auto args = ctx.reg_alloc.GetArgumentInfo(inst);
    auto Xaddr = ctx.reg_alloc.ReadX(args[1]);
    auto Rvalue = ctx.reg_alloc.WriteReg<std::max<std::size_t>(bitsize, 32)>(inst);
    const bool ordered = IsOrdered(args[2].GetImmediateAccType());
    RegAlloc::Realize(Xaddr, Rvalue);

    const auto emit_call = [&code, &ctx, Xaddr = *Xaddr, Rvalue = *Rvalue] {
        code.MOV(Wscratch0, Xaddr.toW());
        EmitRelocation(code, ctx, ExclusiveReadMemoryLinkTarget(bitsize));
        code.MOV(Rvalue.toX(), Xscratch0);
    };

    const auto marker = ExclusiveInCode(ctx) ? ShouldFastmem(ctx, inst) : std::nullopt;
    if (!marker) {
        emit_call();
    } else {
        const size_t reservation = ctx.conf.state_exclusive_offset;
        SharedLabel end = GenSharedLabel();

        // The counter comes before the value: a store in between leaves an old number here and the exclusive store fails.
        EmitExclusiveCounter(code, ctx, Xscratch0, Xaddr);
        code.LDAR(Xscratch0, Xscratch0);
        code.MOV(Wscratch1, Xaddr->toW());
        code.STP(Xscratch1, Xscratch0, Xstate, reservation);
        const auto access = EmitMemoryLdr<bitsize>(code, Rvalue->index(), Xfastmem, Xaddr, false, true);
        code.STR(Rvalue->toX(), Xstate, reservation + reservation_value);

        ctx.deferred_emits.emplace_back([&code, &ctx, marker = *marker, access, end, emit_call] {
            AddExclusivePatchInfo(code, ctx, marker, access);
            emit_call();
            code.B(*end);
        });
        code.l(*end);
    }
    if (ordered) {
        code.DMB(oaknut::BarrierOp::ISH);
    }
}

template<size_t bitsize>
void EmitWriteMemory(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    if constexpr (bitsize == 128) {
        if (const auto marker = ShouldFastmem(ctx, inst)) {
            FastmemEmitWriteMemoryVec<128>(code, ctx, inst, *marker);
        } else {
            auto args = ctx.reg_alloc.GetArgumentInfo(inst);
            auto Xaddr = ctx.reg_alloc.ReadX(args[1]);
            auto Qvalue = ctx.reg_alloc.ReadQ(args[2]);
            ctx.reg_alloc.SpillFlags();
            RegAlloc::Realize(Xaddr, Qvalue);
            EmitCallsWriteVector(code, ctx, Qvalue, [&] { code.MOV(Xscratch0, Xaddr); });
        }
    } else if (const auto marker = ShouldFastmem(ctx, inst)) {
        if constexpr (bitsize == 32 || bitsize == 64) {
            if (ctx.reg_alloc.IsInFpr(inst->GetArg(2)) && !IsOrdered(inst->GetArg(3).GetAccType())) {
                FastmemEmitWriteMemoryVec<bitsize>(code, ctx, inst, *marker);
                return;
            }
        }
        FastmemEmitWriteMemory<bitsize>(code, ctx, inst, *marker);
    } else if (ctx.conf.page_table_pointer != 0) {
        InlinePageTableEmitWriteMemory<bitsize>(code, ctx, inst);
    } else {
        CallbackOnlyEmitWriteMemory<bitsize>(code, ctx, inst);
    }
}

template<size_t bitsize>
static void EmitLoadExclusive(oaknut::CodeGenerator& code, oaknut::XReg Xvalue, oaknut::XReg Xpointer) {
    switch (bitsize) {
    case 8:
        code.LDXRB(Xvalue.toW(), Xpointer);
        break;
    case 16:
        code.LDXRH(Xvalue.toW(), Xpointer);
        break;
    case 32:
        code.LDXR(Xvalue.toW(), Xpointer);
        break;
    case 64:
        code.LDXR(Xvalue, Xpointer);
        break;
    }
}

template<size_t bitsize>
static void EmitStoreExclusive(oaknut::CodeGenerator& code, oaknut::WReg Wfailed, oaknut::XReg Xvalue, oaknut::XReg Xpointer) {
    switch (bitsize) {
    case 8:
        code.STXRB(Wfailed, Xvalue.toW(), Xpointer);
        break;
    case 16:
        code.STXRH(Wfailed, Xvalue.toW(), Xpointer);
        break;
    case 32:
        code.STXR(Wfailed, Xvalue.toW(), Xpointer);
        break;
    case 64:
        code.STXR(Wfailed, Xvalue, Xpointer);
        break;
    }
}

template<size_t bitsize>
void EmitExclusiveWriteMemory(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    auto args = ctx.reg_alloc.GetArgumentInfo(inst);
    auto Xaddr = ctx.reg_alloc.ReadX(args[1]);
    auto Rvalue = ctx.reg_alloc.ReadReg<std::max<std::size_t>(bitsize, 32)>(args[2]);
    auto Xresult = ctx.reg_alloc.WriteX(inst);
    const bool ordered = IsOrdered(args[3].GetImmediateAccType());
    RegAlloc::Realize(Xaddr, Rvalue, Xresult);

    const auto emit_call = [&code, &ctx, Xaddr = *Xaddr, Rvalue = *Rvalue, Xresult = *Xresult] {
        code.MOV(Wscratch0, Xaddr.toW());
        code.MOV(Xscratch1, Rvalue.toX());
        EmitRelocation(code, ctx, ExclusiveWriteMemoryLinkTarget(bitsize));
        code.MOV(Xresult, Xscratch0);
        code.DMB(oaknut::BarrierOp::ISH); // as below
    };

    if (ordered) {
        code.DMB(oaknut::BarrierOp::ISH);
    }
    const auto marker = ExclusiveInCode(ctx) ? ShouldFastmem(ctx, inst) : std::nullopt;
    if (!marker) {
        emit_call();
    } else {
        const size_t reservation = ctx.conf.state_exclusive_offset;
        SharedLabel failed = GenSharedLabel(), unchanged = GenSharedLabel(), end = GenSharedLabel();
        constexpr oaknut::XReg Xnumber = oaknut::util::X30;
        const oaknut::WReg Wresult = Xresult->toW();

        // our reservation, for this address
        code.LDP(Xscratch0, Xnumber, Xstate, reservation);
        code.EOR(Wscratch0, Wscratch0, Xaddr->toW());
        code.CBNZ(Wscratch0, *failed);
        code.TBZ(Xnumber, 0, *failed);

        // the counter still has its number: take the granule
        EmitExclusiveCounter(code, ctx, Xscratch0, Xaddr);
        oaknut::Label take;
        code.l(take);
        code.LDAXR(Xscratch1, Xscratch0);
        code.EOR(Xscratch1, Xscratch1, Xnumber);
        code.CBNZ(Xscratch1, *failed);
        code.ADD(Xscratch1, Xnumber, 1);
        code.STXR(Wresult, Xscratch1, Xscratch0);
        code.CBNZ(Wresult, take);

        // Only ordinary stores can come in between now, and memory has to hold the loaded value still
        code.LDR(Xnumber, Xstate, reservation + reservation_value);
        code.ADD(Xscratch1, Xfastmem, Xaddr->toW(), UXTW);
        oaknut::Label store;
        code.l(store);
        const auto load_access = code.xptr<CodePtr>();
        EmitLoadExclusive<bitsize>(code, Xresult, Xscratch1);
        code.EOR(Xresult, Xresult, Xnumber);
        code.CBNZ(Xresult, *unchanged);
        const auto store_access = code.xptr<CodePtr>();
        EmitStoreExclusive<bitsize>(code, Wresult, Rvalue->toX(), Xscratch1);
        code.CBNZ(Wresult, store);

        // Everything behind an exclusive store sees it done, without a barrier of the program: "one more waits" (STREX), then "is it ready" (LDR).
        // The console never showed the old value there (204,800 tries); here both sides read it, nobody woke the other and Soul Sacrifice loaded for ever.
        code.DMB(oaknut::BarrierOp::ISH);
        // the next number, the granule is free, the reservation is used up; the result is 0 already
        code.LDR(Xnumber, Xstate, reservation + reservation_number);
        code.ADD(Xnumber, Xnumber, 2);
        code.STR(Xnumber, Xscratch0);
        code.STR(XZR, Xstate, reservation + reservation_number);

        ctx.deferred_emits.emplace_back([&code, &ctx, marker = *marker, load_access, store_access, reservation, failed, unchanged, end, Xnumber, Xresult = *Xresult, emit_call] {
            code.l(*unchanged);
            // nothing was written: the other reservations stay good
            code.LDR(Xnumber, Xstate, reservation + reservation_number);
            code.STLR(Xnumber, Xscratch0);
            code.l(*failed);
            code.STR(XZR, Xstate, reservation + reservation_number);
            code.MOV(Xresult.toW(), 1);
            code.B(*end);

            // a fault: free the granule and make the whole store again as a call, the reservation is still there
            AddExclusivePatchInfo(code, ctx, marker, load_access);
            AddExclusivePatchInfo(code, ctx, marker, store_access);
            code.LDR(Xnumber, Xstate, reservation + reservation_number);
            code.STLR(Xnumber, Xscratch0);
            emit_call();
            code.B(*end);
        });
        code.l(*end);
    }
    if (ordered) {
        code.DMB(oaknut::BarrierOp::ISH);
    }
}

template void EmitReadMemory<8>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst);
template void EmitReadMemory<16>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst);
template void EmitReadMemory<32>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst);
template void EmitReadMemory<64>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst);
template void EmitReadMemory<128>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst);
template void EmitExclusiveReadMemory<8>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst);
template void EmitExclusiveReadMemory<16>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst);
template void EmitExclusiveReadMemory<32>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst);
template void EmitExclusiveReadMemory<64>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst);
template void EmitWriteMemory<8>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst);
template void EmitWriteMemory<16>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst);
template void EmitWriteMemory<32>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst);
template void EmitWriteMemory<64>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst);
template void EmitWriteMemory<128>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst);
template void EmitExclusiveWriteMemory<8>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst);
template void EmitExclusiveWriteMemory<16>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst);
template void EmitExclusiveWriteMemory<32>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst);
template void EmitExclusiveWriteMemory<64>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst);

}  // namespace Dynarmic::Backend::Arm64
