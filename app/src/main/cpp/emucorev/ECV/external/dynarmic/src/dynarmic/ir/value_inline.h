/*
 * EmuCoreV project
 * Copyright (C) 2026 EmuCoreV team
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

// What every pass asks every instruction, thousands of times per block of the guest: too small to be calls. Included by microinstruction.h.

#include <mcl/assert.hpp>

#include "dynarmic/ir/opcodes.h"
#include "dynarmic/ir/type.h"

namespace Dynarmic::IR {

inline Value::Value(Inst* value)
        : type(Type::Opaque) {
    inner.inst = value;
}

inline bool Value::IsIdentity() const {
    if (type == Type::Opaque)
        return inner.inst->GetOpcode() == Opcode::Identity;
    return false;
}

inline bool Value::IsImmediate() const {
    // (a loop: a function that calls itself is never put into its callers)
    Value value = *this;
    while (value.IsIdentity())
        value = value.inner.inst->GetArg(0);
    return value.type != Type::Opaque;
}

inline bool Value::IsEmpty() const {
    return type == Type::Void;
}

inline Type Value::GetType() const {
    Value value = *this;
    while (value.IsIdentity())
        value = value.inner.inst->GetArg(0);
    return value.type == Type::Opaque ? GetTypeOf(value.inner.inst->GetOpcode()) : value.type;
}

inline Inst* Value::GetInst() const {
    ASSERT(type == Type::Opaque);
    return inner.inst;
}

inline Inst* Value::GetInstRecursive() const {
    ASSERT(type == Type::Opaque);
    if (IsIdentity())
        return inner.inst->GetArg(0).GetInstRecursive();
    return inner.inst;
}

inline Type Inst::GetType() const {
    if (op == Opcode::Identity)
        return args[0].GetType();
    return GetTypeOf(op);
}

inline size_t Inst::NumArgs() const {
    return GetNumArgsOf(op);
}

inline Value Inst::GetArg(size_t index) const {
#if DYNARMIC_CHECKS
    ASSERT_MSG(index < GetNumArgsOf(op), "Inst::GetArg: index {} >= number of arguments of {} ({})", index, op, GetNumArgsOf(op));
    ASSERT_MSG(!args[index].IsEmpty() || GetArgTypeOf(op, index) == IR::Type::Opaque, "Inst::GetArg: index {} is empty", index, args[index].GetType());
#endif

    return args[index];
}

}  // namespace Dynarmic::IR
