// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, write to the Free Software Foundation, Inc.,
// 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

#pragma once

// Lab builds only: the native call stacks of all threads of this process, for a hang where a thread sleeps inside the emulator.
// Each thread is asked with a signal and walks its own frame pointers (reads through process_vm_readv: a wrong pointer ends the walk).
#if ECV_ORACLE && defined(__ANDROID__) && defined(__aarch64__)

#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <dirent.h>
#include <dlfcn.h>
#include <mutex>
#include <semaphore.h>
#include <string>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

namespace lab {
namespace stacks_detail {
constexpr int DEPTH = 24;
inline uintptr_t frames[DEPTH];
inline volatile int depth = 0;
inline volatile int wanted = 0;
inline sem_t done;

inline void walk(int, siginfo_t *, void *context) {
    const int saved = errno;
    if (gettid() == wanted) {
        const auto &m = static_cast<ucontext_t *>(context)->uc_mcontext;
        int n = 0;
        frames[n++] = m.pc;
        frames[n++] = m.regs[30];
        uintptr_t fp = m.regs[29];
        while (n < DEPTH && fp && !(fp & 7)) {
            uintptr_t pair[2];
            iovec to{ pair, sizeof(pair) }, from{ reinterpret_cast<void *>(fp), sizeof(pair) };
            if (syscall(__NR_process_vm_readv, getpid(), &to, 1, &from, 1, 0) != static_cast<long>(sizeof(pair)) || !pair[1])
                break;
            frames[n++] = pair[1];
            if (pair[0] <= fp)
                break;
            fp = pair[0];
        }
        depth = n;
        wanted = 0;
        sem_post(&done);
    }
    errno = saved;
}
} // namespace stacks_detail

template <typename Line>
void native_stacks(Line &&line) {
    using namespace stacks_detail;
    static std::mutex one_at_a_time;
    const std::lock_guard guard(one_at_a_time);
    const int signal = SIGRTMIN + 9;
    static const bool ready = [&] {
        sem_init(&done, 0, 0);
        struct sigaction action{};
        action.sa_sigaction = walk;
        action.sa_flags = SA_SIGINFO | SA_RESTART | SA_ONSTACK;
        return sigaction(signal, &action, nullptr) == 0;
    }();
    DIR *tasks = ready ? opendir("/proc/self/task") : nullptr;
    if (!tasks)
        return;
    while (const dirent *entry = readdir(tasks)) {
        const int tid = std::atoi(entry->d_name);
        if (tid <= 0 || tid == gettid())
            continue;
        char name[32] = {};
        if (FILE *f = std::fopen(("/proc/self/task/" + std::string(entry->d_name) + "/comm").c_str(), "r")) {
            if (std::fgets(name, sizeof(name), f))
                name[std::char_traits<char>::length(name) - 1] = 0;
            std::fclose(f);
        }
        while (sem_trywait(&done) == 0) {
        }
        depth = 0;
        wanted = tid;
        if (syscall(__NR_tgkill, getpid(), tid, signal) != 0)
            continue;
        timespec until;
        clock_gettime(CLOCK_REALTIME, &until);
        until.tv_nsec += 100'000'000;
        if (until.tv_nsec >= 1'000'000'000) {
            until.tv_nsec -= 1'000'000'000;
            ++until.tv_sec;
        }
        std::string text = std::to_string(tid) + " " + name + ":";
        if (sem_timedwait(&done, &until) != 0) {
            line(text + " no answer");
            continue;
        }
        for (int i = 0; i < depth; i++) {
            Dl_info info{};
            char at[160];
            if (dladdr(reinterpret_cast<void *>(frames[i]), &info) && info.dli_fname) {
                const std::string file = info.dli_fname;
                std::snprintf(at, sizeof(at), " %.40s+%zx", file.substr(file.rfind('/') + 1).c_str(), static_cast<size_t>(frames[i] - reinterpret_cast<uintptr_t>(info.dli_fbase)));
            } else
                std::snprintf(at, sizeof(at), " %zx", static_cast<size_t>(frames[i]));
            text += at;
        }
        line(text);
    }
    closedir(tasks);
}
} // namespace lab

#endif
