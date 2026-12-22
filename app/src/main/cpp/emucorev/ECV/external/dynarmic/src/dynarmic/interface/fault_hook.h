// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
#pragma once

#include <atomic>

namespace Dynarmic {

/// Asked first about every SIGSEGV / SIGBUS. True: the access is allowed now, the faulting instruction runs again as it is.
/// Without it a store to a page the embedder write-protects on purpose turns into a memory callback for the rest of the
/// session (recompile_on_fastmem_failure), which is meant for addresses that are not plain memory.
/// Runs in the signal handler: `info` is a siginfo_t*, `context` a ucontext_t*.
using FaultHook = bool (*)(int sig, void* info, void* context) noexcept;

inline std::atomic<FaultHook> fault_hook{nullptr};

}  // namespace Dynarmic
