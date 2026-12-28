#!/usr/bin/env python3
# EmuCoreV project
# Copyright (C) 2026 EmuCoreV team
#
# This program is free software; you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation; either version 2 of the License, or
# (at your option) any later version.
"""Nothing the guest reads behind an exclusive store may be older than that store.

Two threads: "one more waits" (STREX) then "is it ready" (LDR), and "ready" (STREX) then "does one wait" (LDR). A Vita never showed the old
value on both sides (204,800 tries of STREX;LDR, against 43,591 of STR;LDR). Without a barrier an ARM64 phone may: nobody woke the other and
Soul Sacrifice stood at "Now Loading" for ever. The fault is rare, so the code that is emitted is checked, not a run.
"""
import re
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2] / "main/cpp/emucorev/ECV"
EMITTER = ROOT / "external/dynarmic/src/dynarmic/backend/arm64/emit_arm64_memory.cpp"
ATOMICS = ROOT / "ECV/modules/SceLibKernel/guest_atomics.h"
BARRIER = "code.DMB(oaknut::BarrierOp::ISH);"


def body(text, start):
    """The braces that open first behind start."""
    at = text.index(start)
    begin = text.index("{", at)
    depth = 0
    for i in range(begin, len(text)):
        depth += {"{": 1, "}": -1}.get(text[i], 0)
        if depth == 0:
            return text[begin:i + 1]
    raise AssertionError("no end of " + start)


def inline_store_is_ordered(function):
    """The barrier is the first thing behind the loop of the exclusive store."""
    behind = function[function.index("EmitStoreExclusive<bitsize>("):]
    behind = behind[behind.index("code.CBNZ(Wresult, store);") + len("code.CBNZ(Wresult, store);"):]
    first = re.search(r"code\.\w+\([^;]*;", re.sub(r"//[^\n]*", "", behind))
    return first is not None and first.group(0) == BARRIER


def called_store_is_ordered(function):
    call = body(function, "emit_call = ")
    return BARRIER in call[call.index("ExclusiveWriteMemoryLinkTarget"):]


def atomic_is_ordered(text):
    rmw = body(text, "inline Rmw<U> rmw(")
    loop = rmw.index("__atomic_compare_exchange_n")
    return loop < rmw.find("__atomic_thread_fence(__ATOMIC_SEQ_CST);") < rmw.index("return {", loop)


class ExclusiveStoreOrder(unittest.TestCase):
    def setUp(self):
        self.function = body(EMITTER.read_text(encoding="utf-8"), "void EmitExclusiveWriteMemory(")
        self.atomics = ATOMICS.read_text(encoding="utf-8")

    def test_inline_store(self):
        self.assertTrue(inline_store_is_ordered(self.function))

    def test_called_store(self):
        self.assertTrue(called_store_is_ordered(self.function))

    def test_kernel_atomics(self):
        self.assertTrue(atomic_is_ordered(self.atomics))

    def test_the_checks_see_a_missing_barrier(self):
        bare = self.function.replace(BARRIER, "")
        self.assertFalse(inline_store_is_ordered(bare))
        self.assertFalse(called_store_is_ordered(bare))
        self.assertFalse(atomic_is_ordered(self.atomics.replace("__atomic_thread_fence(__ATOMIC_SEQ_CST);", "")))


if __name__ == "__main__":
    sys.exit(0 if unittest.main(exit=False).result.wasSuccessful() else 1)
