/* This file is part of the dynarmic project.
 * Copyright (c) 2022 MerryMage
 * SPDX-License-Identifier: 0BSD
 */

#pragma once

#include <array>
#include <functional>
#include <optional>
#include <span>
#include <memory>
#include <utility>
#include <vector>

#include <mcl/assert.hpp>
#include <mcl/stdint.hpp>
#include <mcl/type_traits/is_instance_of_template.hpp>
#include <oaknut/oaknut.hpp>

#include "dynarmic/backend/arm64/guest_registers.h"
#include "dynarmic/backend/arm64/stack_layout.h"
#include "dynarmic/ir/cond.h"
#include "dynarmic/ir/microinstruction.h"
#include "dynarmic/ir/value.h"

namespace Dynarmic::Backend::Arm64 {

class FpsrManager;
class RegAlloc;

struct HostLoc final {
    enum class Kind {
        Gpr,
        Fpr,
        Flags,
        Spill,
    } kind;
    int index;
};

enum RWType {
    Void,
    Read,
    Write,
    ReadWrite,
};

struct Argument final {
public:
    using copyable_reference = std::reference_wrapper<Argument>;

    IR::Type GetType() const;
    bool IsVoid() const { return GetType() == IR::Type::Void; }
    bool IsImmediate() const;

    bool GetImmediateU1() const;
    u8 GetImmediateU8() const;
    u16 GetImmediateU16() const;
    u32 GetImmediateU32() const;
    u64 GetImmediateU64() const;
    IR::Cond GetImmediateCond() const;
    IR::AccType GetImmediateAccType() const;

    // Only valid if not immediate
    HostLoc::Kind CurrentLocationKind() const;
    bool IsInGpr() const { return !IsImmediate() && CurrentLocationKind() == HostLoc::Kind::Gpr; }
    bool IsInFpr() const { return !IsImmediate() && CurrentLocationKind() == HostLoc::Kind::Fpr; }
    bool IsInFlags() const { return !IsImmediate() && CurrentLocationKind() == HostLoc::Kind::Flags; }

private:
    friend class RegAlloc;
    explicit Argument(RegAlloc& reg_alloc)
            : reg_alloc{reg_alloc} {}

    bool allocated = false;
    RegAlloc& reg_alloc;
    IR::Value value;
};

struct FlagsTag final {
private:
    template<typename>
    friend struct RAReg;

    explicit FlagsTag(int) {}
    int index() const { return 0; }
};

template<typename T>
struct RAReg final {
public:
    static constexpr HostLoc::Kind kind = !std::is_same_v<FlagsTag, T>
                                            ? std::is_base_of_v<oaknut::VReg, T>
                                                ? HostLoc::Kind::Fpr
                                                : HostLoc::Kind::Gpr
                                            : HostLoc::Kind::Flags;

    operator T() const { return reg.value(); }

    operator oaknut::WRegWsp() const
    requires(std::is_same_v<T, oaknut::WReg>)
    {
        return reg.value();
    }

    operator oaknut::XRegSp() const
    requires(std::is_same_v<T, oaknut::XReg>)
    {
        return reg.value();
    }

    T operator*() const { return reg.value(); }
    const T* operator->() const { return &reg.value(); }

    ~RAReg();
    RAReg(RAReg&& other)
            : reg_alloc{other.reg_alloc}
            , rw{std::exchange(other.rw, RWType::Void)}
            , read_value{std::exchange(other.read_value, {})}
            , write_value{std::exchange(other.write_value, nullptr)}
            , reg{std::exchange(other.reg, std::nullopt)} {
    }
    RAReg& operator=(RAReg&&) = delete;

private:
    friend class RegAlloc;
    explicit RAReg(RegAlloc& reg_alloc, RWType rw, const IR::Value& read_value, const IR::Inst* write_value);

    RAReg(const RAReg&) = delete;
    RAReg& operator=(const RAReg&) = delete;

    void Realize();

    RegAlloc& reg_alloc;
    RWType rw;
    IR::Value read_value;
    const IR::Inst* write_value;
    std::optional<T> reg;
};

// The values one place holds: nearly always one, rarely more than a few
class ValueList final {
public:
    bool empty() const { return count == 0; }
    size_t size() const { return count; }
    const IR::Inst* const* begin() const { return count <= few.size() ? few.data() : many->data(); }
    const IR::Inst* const* end() const { return begin() + count; }

    void clear() {
        count = 0;
        many.reset();
    }
    void push_back(const IR::Inst* value) {
        if (count < few.size()) {
            few[count++] = value;
            return;
        }
        if (count == few.size()) {
            many = std::make_unique<std::vector<const IR::Inst*>>(few.begin(), few.end());
        }
        many->push_back(value);
        count++;
    }
    void append(const ValueList& other) {
        for (const IR::Inst* const value : other) {
            push_back(value);
        }
    }

private:
    size_t count = 0;
    std::array<const IR::Inst*, 3> few{};
    std::unique_ptr<std::vector<const IR::Inst*>> many;  // all of them, once they do not fit into `few`
};

struct HostLocInfo final {
    ValueList values;
    size_t locked = 0;
    bool realized = false;
    size_t uses_this_inst = 0;
    size_t accumulated_uses = 0;
    size_t expected_uses = 0;

    bool Contains(const IR::Inst*) const;
    void SetupScratchLocation();
    void SetupLocation(const IR::Inst*);
    bool IsCompletelyEmpty() const;
    bool MaybeAllocatable() const;
    bool IsOneRemainingUse() const;
    void UpdateUses();
};

class RegAlloc final {
public:
    using ArgumentInfo = std::array<Argument, IR::max_arg_count>;

    explicit RegAlloc(oaknut::CodeGenerator& code, FpsrManager& fpsr_manager, std::span<const int> gpr_order, std::span<const int> fpr_order)
            : code{code}, fpsr_manager{fpsr_manager}, gpr_order{gpr_order}, fpr_order{fpr_order} {}

    ArgumentInfo GetArgumentInfo(IR::Inst* inst);
    bool WasValueDefined(IR::Inst* inst) const;

    auto ReadX(Argument& arg) { return RAReg<oaknut::XReg>{*this, RWType::Read, arg.value, nullptr}; }
    auto ReadW(Argument& arg) { return RAReg<oaknut::WReg>{*this, RWType::Read, arg.value, nullptr}; }

    auto ReadQ(Argument& arg) { return RAReg<oaknut::QReg>{*this, RWType::Read, arg.value, nullptr}; }
    auto ReadD(Argument& arg) { return RAReg<oaknut::DReg>{*this, RWType::Read, arg.value, nullptr}; }
    auto ReadS(Argument& arg) { return RAReg<oaknut::SReg>{*this, RWType::Read, arg.value, nullptr}; }
    auto ReadH(Argument& arg) { return RAReg<oaknut::HReg>{*this, RWType::Read, arg.value, nullptr}; }
    auto ReadB(Argument& arg) { return RAReg<oaknut::BReg>{*this, RWType::Read, arg.value, nullptr}; }

    template<size_t size>
    auto ReadReg(Argument& arg) {
        if constexpr (size == 64) {
            return ReadX(arg);
        } else if constexpr (size == 32) {
            return ReadW(arg);
        } else {
            ASSERT_FALSE("Invalid size to ReadReg {}", size);
        }
    }

    template<size_t size>
    auto ReadVec(Argument& arg) {
        if constexpr (size == 128) {
            return ReadQ(arg);
        } else if constexpr (size == 64) {
            return ReadD(arg);
        } else if constexpr (size == 32) {
            return ReadS(arg);
        } else if constexpr (size == 16) {
            return ReadH(arg);
        } else if constexpr (size == 8) {
            return ReadB(arg);
        } else {
            ASSERT_FALSE("Invalid size to ReadVec {}", size);
        }
    }

    auto WriteX(IR::Inst* inst) { return RAReg<oaknut::XReg>{*this, RWType::Write, {}, inst}; }
    auto WriteW(IR::Inst* inst) { return RAReg<oaknut::WReg>{*this, RWType::Write, {}, inst}; }

    auto WriteQ(IR::Inst* inst) { return RAReg<oaknut::QReg>{*this, RWType::Write, {}, inst}; }
    auto WriteD(IR::Inst* inst) { return RAReg<oaknut::DReg>{*this, RWType::Write, {}, inst}; }
    auto WriteS(IR::Inst* inst) { return RAReg<oaknut::SReg>{*this, RWType::Write, {}, inst}; }
    auto WriteH(IR::Inst* inst) { return RAReg<oaknut::HReg>{*this, RWType::Write, {}, inst}; }
    auto WriteB(IR::Inst* inst) { return RAReg<oaknut::BReg>{*this, RWType::Write, {}, inst}; }

    auto WriteFlags(IR::Inst* inst) { return RAReg<FlagsTag>{*this, RWType::Write, {}, inst}; }

    template<size_t size>
    auto WriteReg(IR::Inst* inst) {
        if constexpr (size == 64) {
            return WriteX(inst);
        } else if constexpr (size == 32) {
            return WriteW(inst);
        } else {
            ASSERT_FALSE("Invalid size to WriteReg {}", size);
        }
    }

    template<size_t size>
    auto WriteVec(IR::Inst* inst) {
        if constexpr (size == 128) {
            return WriteQ(inst);
        } else if constexpr (size == 64) {
            return WriteD(inst);
        } else if constexpr (size == 32) {
            return WriteS(inst);
        } else if constexpr (size == 16) {
            return WriteH(inst);
        } else if constexpr (size == 8) {
            return WriteB(inst);
        } else {
            ASSERT_FALSE("Invalid size to WriteVec {}", size);
        }
    }

    auto ReadWriteX(Argument& arg, const IR::Inst* inst) { return RAReg<oaknut::XReg>{*this, RWType::ReadWrite, arg.value, inst}; }
    auto ReadWriteW(Argument& arg, const IR::Inst* inst) { return RAReg<oaknut::WReg>{*this, RWType::ReadWrite, arg.value, inst}; }

    auto ReadWriteQ(Argument& arg, const IR::Inst* inst) { return RAReg<oaknut::QReg>{*this, RWType::ReadWrite, arg.value, inst}; }
    auto ReadWriteD(Argument& arg, const IR::Inst* inst) { return RAReg<oaknut::DReg>{*this, RWType::ReadWrite, arg.value, inst}; }
    auto ReadWriteS(Argument& arg, const IR::Inst* inst) { return RAReg<oaknut::SReg>{*this, RWType::ReadWrite, arg.value, inst}; }
    auto ReadWriteH(Argument& arg, const IR::Inst* inst) { return RAReg<oaknut::HReg>{*this, RWType::ReadWrite, arg.value, inst}; }
    auto ReadWriteB(Argument& arg, const IR::Inst* inst) { return RAReg<oaknut::BReg>{*this, RWType::ReadWrite, arg.value, inst}; }

    template<size_t size>
    auto ReadWriteReg(Argument& arg, const IR::Inst* inst) {
        if constexpr (size == 64) {
            return ReadWriteX(arg, inst);
        } else if constexpr (size == 32) {
            return ReadWriteW(arg, inst);
        } else {
            ASSERT_FALSE("Invalid size to ReadWriteReg {}", size);
        }
    }

    template<size_t size>
    auto ReadWriteVec(Argument& arg, const IR::Inst* inst) {
        if constexpr (size == 128) {
            return ReadWriteQ(arg, inst);
        } else if constexpr (size == 64) {
            return ReadWriteD(arg, inst);
        } else if constexpr (size == 32) {
            return ReadWriteS(arg, inst);
        } else if constexpr (size == 16) {
            return ReadWriteH(arg, inst);
        } else if constexpr (size == 8) {
            return ReadWriteB(arg, inst);
        } else {
            ASSERT_FALSE("Invalid size to ReadWriteVec {}", size);
        }
    }

    // Guest registers (guest_registers.h). The values listed for their host registers are always what the guest register holds now, except for
    // a result that was put there ahead of the A32SetRegister behind it (SetResultHint).
    void DefineAsGuestRegister(IR::Inst* inst, size_t guest_reg);
    void SetGuestRegister(size_t guest_reg, Argument& arg);
    // The instruction about to be emitted computes what will be the next value of this guest register, and nothing looks at the register before.
    // may_reuse_operand: its code reads all operands before it writes the result.
    void SetResultHint(const IR::Inst* inst, int host_reg, bool may_reuse_operand) {
        hints = {{{inst, host_reg, may_reuse_operand}, {}}};
    }
    // The same for the second result of the code about to be emitted
    void SetSecondResultHint(const IR::Inst* inst, int host_reg) { hints[1] = {inst, host_reg, false}; }
    void MayNotReuseOperand() { hints[0].may_reuse_operand = false; }
    // The next operands may be the zero register (their code must not take register 31 for SP)
    void MayUseZeroRegister(bool allowed) { zero_register_allowed = allowed; }

    // The same for the vectors of the guest. A value listed for a host register is what its lower 32, 64 or all 128 bits hold (LowBits), so
    // S0, S4.. and D0, D2.. are there as they are.
    void DefineAsGuestVector(IR::Inst* inst, size_t guest_q);
    void SetGuestVector(size_t guest_q, Argument& arg);
    void SetGuestVectorLane(size_t guest_q, size_t lane_bits, size_t lane, Argument& arg);
    // The same from any lane of a vector
    void CopyLaneToGuest(size_t guest_q, size_t lane_bits, size_t lane, Argument& vector, size_t from_lane);
    void SetVectorResultHint(const IR::Inst* inst, int host_reg, bool may_reuse_operand) { vector_hints = {{{inst, host_reg, may_reuse_operand}, {}}}; }
    void SetSecondVectorResultHint(const IR::Inst* inst, int host_reg) { vector_hints[1] = {inst, host_reg, false}; }
    // Whether nobody looks at the upper half of a vector
    std::function<bool(const IR::Inst*)> only_lower_half;

    // guest_registers.h. Whoever writes the host register of SP has to make it a pointer again.
    void SetStackPointerIsPointer() { sp_is_pointer = true; }
    bool StackPointerIsPointer() const { return sp_is_pointer; }
    void StackPointerIsRightAgain() { sp_written = false; }
    void FinishInstruction() {
        if (std::exchange(sp_written, false) && sp_is_pointer) {
            EmitMakeStackPointer(code);
        }
    }

    // The call may change the registers of the guest
    void PrepareForGuestStateCall();

    bool IsInFpr(const IR::Value& value) const { return !value.IsImmediate() && ValueLocation(value.GetInst())->kind == HostLoc::Kind::Fpr; }

    void PrepareForCall(std::optional<Argument::copyable_reference> arg0 = {}, std::optional<Argument::copyable_reference> arg1 = {}, std::optional<Argument::copyable_reference> arg2 = {}, std::optional<Argument::copyable_reference> arg3 = {});

    void DefineAsExisting(IR::Inst* inst, Argument& arg);
    // Nobody needs the value after the instruction that has got these arguments
    bool IsLastUse(const Argument& arg);
    // The operand ends in the guest register that the result goes to: a destructive instruction needs no copy
    bool BecomesResult(const Argument& arg, const IR::Inst* result) const;
    void DefineAsRegister(IR::Inst* inst, oaknut::Reg reg);

    void ReadWriteFlags(Argument& read, IR::Inst* write);
    // Everybody who changes the flags of the host comes by here or defines a value in them
    void SpillFlags();
    // Called before; gets the register that has them if there is one
    std::function<void(std::optional<oaknut::WReg>)> before_flags_change;
    // The value is in the flags of the host already. False if they hold another value.
    bool DefineInFlags(IR::Inst* inst);
    void SpillAll();

    template<typename... Ts>
    static void Realize(Ts&... rs) {
        static_assert((mcl::is_instance_of_template<RAReg, Ts>() && ...));
        (rs.Realize(), ...);
    }

    void UpdateAllUses();
    void AssertAllUnlocked() const;
    void AssertNoMoreUses() const;

    void EmitVerboseDebuggingOutput();

private:
    friend struct Argument;
    template<typename>
    friend struct RAReg;

    template<HostLoc::Kind kind>
    int GenerateImmediate(const IR::Value& value);
    template<HostLoc::Kind kind>
    int RealizeReadImpl(const IR::Value& value);
    template<HostLoc::Kind kind>
    int RealizeWriteImpl(const IR::Inst* value);
    template<HostLoc::Kind kind>
    int RealizeReadWriteImpl(const IR::Value& read_value, const IR::Inst* write_value);

    int AllocateRegister(const std::array<HostLocInfo, 32>& regs, std::span<const int> order) const;
    int AllocateResultGpr(const IR::Inst* value);
    int AllocateResultFpr(const IR::Inst* value);
    size_t LowBits(const IR::Inst* value) const;
    void VacateGuestVector(int index, size_t first_bit);
    void GuestVectorChanges(int index);
    void SpillGpr(int index);
    void VacateGuestRegister(int index);
    void SpillFpr(int index);
    int FindFreeSpill() const;

    void LoadCopyInto(const IR::Value& value, oaknut::XReg reg);
    void LoadCopyInto(const IR::Value& value, oaknut::QReg reg);

    const HostLocInfo& InfoAt(size_t place) const;
    std::optional<size_t> PlaceOf(const IR::Inst* value) const;
    std::optional<HostLoc> ValueLocation(const IR::Inst* value) const;
    bool IsSomewhere(const IR::Inst* value) const;
    HostLocInfo& ValueInfo(HostLoc host_loc);
    HostLocInfo& ValueInfo(const IR::Inst* value);

    oaknut::CodeGenerator& code;
    FpsrManager& fpsr_manager;
    std::span<const int> gpr_order;
    std::span<const int> fpr_order;

    std::array<HostLocInfo, 32> gprs;
    std::array<HostLocInfo, 32> fprs;
    HostLocInfo flags;
    std::array<HostLocInfo, SpillCount> spills;
    size_t spills_used = 0;  // those from here on were never used
    auto SpillsEnd() { return spills.begin() + spills_used; }
    auto SpillsEnd() const { return spills.begin() + spills_used; }

    // A guest register that was set to the value of another one and is still the same: its host register, or -1
    std::array<int, 32> copy_of = [] { std::array<int, 32> none; none.fill(-1); return none; }();
    // Guest registers that hold a known constant
    std::array<std::optional<u32>, 32> constant_in;
    void GuestRegisterChanges(int index);
    std::array<int, 32> vector_copy_of = [] { std::array<int, 32> none; none.fill(-1); return none; }();
    void EmitConstant(int host_reg, u64 value);
    void EmitVectorConstant(int index, u64 value);

    bool sp_is_pointer = false, sp_written = false, zero_register_allowed = false;

    struct Hint {
        const IR::Inst* inst = nullptr;
        int reg = 0;
        bool may_reuse_operand = false;
    };
    std::array<Hint, 2> hints;
    bool IsNextInGuestVector(const IR::Inst* value, int index) const;
    std::array<Hint, 2> vector_hints;

    mutable size_t next_victim = 0;
};

template<typename T>
RAReg<T>::RAReg(RegAlloc& reg_alloc, RWType rw, const IR::Value& read_value, const IR::Inst* write_value)
        : reg_alloc{reg_alloc}, rw{rw}, read_value{read_value}, write_value{write_value} {
    if (rw != RWType::Write && !read_value.IsImmediate()) {
        reg_alloc.ValueInfo(read_value.GetInst()).locked++;
    }
}

template<typename T>
RAReg<T>::~RAReg() {
    if (rw != RWType::Write && !read_value.IsImmediate()) {
        reg_alloc.ValueInfo(read_value.GetInst()).locked--;
    }
    if (reg) {
        reg_alloc.ValueInfo(HostLoc{kind, reg->index()}).realized = false;
    }
}

template<typename T>
void RAReg<T>::Realize() {
    switch (rw) {
    case RWType::Read:
        reg = T{reg_alloc.RealizeReadImpl<kind>(read_value)};
        break;
    case RWType::Write:
        reg = T{reg_alloc.RealizeWriteImpl<kind>(write_value)};
        break;
    case RWType::ReadWrite:
        reg = T{reg_alloc.RealizeReadWriteImpl<kind>(read_value, write_value)};
        break;
    default:
        ASSERT_FALSE("Invalid RWType");
    }
}

}  // namespace Dynarmic::Backend::Arm64
