#!/usr/bin/env python3
# EmuCoreV project / Copyright (C) 2026 EmuCoreV team
# SPDX-License-Identifier: GPL-2.0-or-later
"""The deadlock breaker sets event flags only when no guest thread runs: a long load with idle workers is not a deadlock."""
from pathlib import Path
import os
import subprocess

root = Path(__file__).resolve().parents[4]
core = root / 'app/src/main/cpp/emucorev/ECV/ECV'
source = (core / 'kernel/src/sync_primitives.cpp').read_text(encoding='utf-8')
start = source.index('int KernelState::try_break_frame_sync_deadlock(')
function = source[start:source.index('\n}\n', start) + 3]
display = (core / 'display/src/display.cpp').read_text(encoding='utf-8')
assert 'if (!full_wedge) {' in display, 'the breaker needs an idle renderer AND no guest thread that wakes'
assert 'full_wedge = renderer_idle_vblanks > BREAK_STALL_VBLANKS && guest_idle_vblanks > BREAK_STALL_VBLANKS;' in display
out = root / 'app/build/deadlock-breaker-probe'
out.mkdir(parents=True, exist_ok=True)
(out / 'probe.cpp').write_text(r'''
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <map>
#include <memory>
#include <mutex>
#include <vector>
using SceUID = int; using SceUInt32 = uint32_t;
constexpr uint32_t SCE_EVENT_WAITOR = 1;
#define LOG_ERROR(...) ((void)0)
enum class ThreadStatus { running, waiting, dormant, suspended };
struct Thread { ThreadStatus status; };
struct Waiter { struct { uint32_t wait_mode, pattern; } entry; int priority; };
struct Waiters { std::vector<Waiter> list; bool empty() const { return list.empty(); } template <typename F> void for_each(F f) const { for (const auto &w : list) f(w); } };
struct Event { uint32_t flags; Waiters waiters; std::mutex own; std::unique_lock<std::mutex> lock() { return std::unique_lock(own); } };
struct KernelState {
    std::mutex mutex;
    std::map<SceUID, std::shared_ptr<Thread>> threads;
    std::map<SceUID, std::shared_ptr<Event>> eventflags;
    std::vector<std::pair<SceUID, uint32_t>> set;
    int try_break_frame_sync_deadlock(std::vector<SceUID> &already_nudged);
};
static void eventflag_set(KernelState &kernel, const char *, SceUID, SceUID uid, uint32_t bits) { kernel.set.emplace_back(uid, bits); }
''' + function + r'''
int main() {
    int failed = 0;
    const auto run = [&](const char *name, std::vector<ThreadStatus> threads, uint32_t flags, int expected) {
        KernelState kernel; SceUID id = 1;
        for (const ThreadStatus status : threads) kernel.threads[id++] = std::make_shared<Thread>(Thread{ status });
        auto event = std::make_shared<Event>(); event->flags = flags; event->waiters.list = { { { 0, 6 }, 100 }, { { SCE_EVENT_WAITOR, 8 }, 90 } }; kernel.eventflags[50] = event;
        std::vector<SceUID> nudged; const int got = kernel.try_break_frame_sync_deadlock(nudged);
        const bool good = got == expected && static_cast<int>(kernel.set.size()) == expected && (!expected || kernel.set[0] == std::pair<SceUID, uint32_t>(50, 8));
        printf("%s %s\n", good ? "PASS" : "FAIL", name); failed += !good;
        if (expected && kernel.try_break_frame_sync_deadlock(nudged) != 0) { printf("FAIL a flag is set once per stall\n"); failed++; }
    };
    using S = ThreadStatus;
    run("everybody waits: the flag of the most urgent waiter is set", { S::waiting, S::waiting, S::dormant }, 0, 1);
    run("one thread still loads: nothing is touched", { S::waiting, S::running, S::waiting }, 0, 0);
    run("a waiter that can go on by itself: nothing is touched", { S::waiting, S::waiting }, 8, 0);
    return failed != 0;
}
''', encoding='utf-8')
compiler = Path('C:/msys64/ucrt64/bin/g++.exe')
env = os.environ.copy()
env['PATH'] = str(compiler.parent) + ';' + env.get('PATH', '')
subprocess.run([str(compiler), '-std=c++20', '-O0', str(out / 'probe.cpp'), '-o', str(out / 'probe.exe')], check=True, env=env)
run = subprocess.run([str(out / 'probe.exe')], capture_output=True, text=True, env=env, timeout=20)
print(run.stdout + run.stderr, end='')
raise SystemExit(run.returncode)
