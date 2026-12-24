/* This file is part of the dynarmic project.
 * Copyright (c) 2021 MerryMage
 * SPDX-License-Identifier: 0BSD
 */

#include <algorithm>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

#include <boost/icl/interval_set.hpp>
#include <mcl/assert.hpp>
#include <mcl/scope_exit.hpp>
#include <mcl/stdint.hpp>

#include "dynarmic/backend/arm64/a32_address_space.h"
#include "dynarmic/backend/arm64/a32_core.h"
#include "dynarmic/backend/arm64/a32_jitstate.h"
#include "dynarmic/common/atomic.h"
#include "dynarmic/frontend/A32/a32_location_descriptor.h"
#include "dynarmic/interface/A32/a32.h"
#include "dynarmic/interface/A32/code_share.h"
#include "dynarmic/interface/exclusive_monitor.h"

namespace Dynarmic::A32 {

using namespace Backend::Arm64;

struct CodeShare::Impl {
    mutable std::mutex mutex;
    std::shared_ptr<A32AddressSpace> space;
    size_t threads = 0;
    bool foresees = false;  // somebody translates ahead
    Experience experience;
    std::vector<Place> foreseen;

    std::shared_ptr<A32AddressSpace> Space(UserConfig conf) {
        std::scoped_lock lock{mutex};
        if (!space || space->Retired()) {
            LearnFromSpace();
            conf.flags_end_with_functions &= !experience.flags_outlive_functions;
            space = std::make_shared<A32AddressSpace>(conf);
            if (foresees) {
                space->Expect(SortedEntries());
            }
        }
        return space;
    }

    std::shared_ptr<A32AddressSpace> SpaceIfAny() const {
        std::scoped_lock lock{mutex};
        return space;
    }

    void Add(Experience&& more) {
        experience.entries.insert(experience.entries.end(), more.entries.begin(), more.entries.end());
        experience.flags_outlive_functions |= more.flags_outlive_functions;
    }

    void LearnFromSpace() {
        if (space) {
            Add(space->Learned());
        }
    }

    std::shared_ptr<const std::vector<Place>> SortedEntries() const {
        auto result = std::make_shared<std::vector<Place>>(experience.entries);
        result->insert(result->end(), foreseen.begin(), foreseen.end());
        const auto key = [](const Place& place) { return std::pair{A32::LocationDescriptor{IR::LocationDescriptor{place.location}}.PC(), place.location}; };
        std::sort(result->begin(), result->end(), [&](const Place& a, const Place& b) { return key(a) < key(b); });
        result->erase(std::unique(result->begin(), result->end(), [](const Place& a, const Place& b) { return a.location == b.location && a.code == b.code; }), result->end());
        return result;
    }
};

CodeShare::CodeShare()
        : impl(std::make_unique<Impl>()) {}

CodeShare::~CodeShare() = default;

bool CodeShare::TranslateAhead(const UserConfig& conf) {
    const auto space = impl->SpaceIfAny();
    return space && space->TranslateAhead(conf);
}

CodeShare::Experience CodeShare::Learned() const {
    std::scoped_lock lock{impl->mutex};
    Experience result = impl->experience;
    if (impl->space) {
        Experience more = impl->space->Learned();
        result.entries.insert(result.entries.end(), more.entries.begin(), more.entries.end());
        result.flags_outlive_functions |= more.flags_outlive_functions;
        result.code_size = more.code_size;
    }
    return result;
}

void CodeShare::Remember(Experience experience) {
    std::scoped_lock lock{impl->mutex};
    impl->foresees = true;
    impl->Add(std::move(experience));
    if (impl->space) {
        impl->space->Expect(impl->SortedEntries());
    }
}

void CodeShare::Foresee(std::vector<Place> places) {
    std::scoped_lock lock{impl->mutex};
    impl->foreseen.insert(impl->foreseen.end(), places.begin(), places.end());
    if (impl->foresees && impl->space) {
        impl->space->Expect(impl->SortedEntries());
    }
}

struct Jit::Impl final {
    Impl(Jit* jit_interface, A32::UserConfig conf_)
            : jit_interface(jit_interface)
            , conf(std::move(conf_))
            , share(conf.code_share ? conf.code_share : std::make_shared<CodeShare>()) {
        {
            std::scoped_lock lock{share->impl->mutex};
            share->impl->threads++;
        }
        EnterSpace();
    }

    ~Impl() {
        space->Leave(thread);
        std::scoped_lock lock{share->impl->mutex};
        if (--share->impl->threads == 0) {
            // Nobody will say from now on what changes in the memory of the guest
            share->impl->LearnFromSpace();
            share->impl->space.reset();
        }
    }

    HaltReason Run() {
        return Execute(&A32Core::Run);
    }

    HaltReason Step() {
        return Execute(&A32Core::Step);
    }

    void ClearCache() {
        if (const auto current = share->impl->SpaceIfAny()) {
            current->Retire();
        }
    }

    void InvalidateCacheRange(std::uint32_t start_address, std::size_t length) {
        if (length == 0) {
            return;
        }
        // Blocks of a retired space lead nowhere any more
        if (const auto current = share->impl->SpaceIfAny()) {
            boost::icl::interval_set<u32> ranges;
            ranges.add(boost::icl::discrete_interval<u32>::closed(start_address, static_cast<u32>(start_address + length - 1)));
            current->InvalidateCacheRanges(ranges);
        }
    }

    void Reset() {
        current_state = {};
        ConnectState();
    }

    void HaltExecution(HaltReason hr) {
        Atomic::Or(&halt_reason, static_cast<u32>(hr));
        Atomic::Barrier();
    }

    void ClearHalt(HaltReason hr) {
        Atomic::And(&halt_reason, ~static_cast<u32>(hr));
        Atomic::Barrier();
    }

    std::array<std::uint32_t, 16>& Regs() {
        return current_state.regs;
    }

    const std::array<std::uint32_t, 16>& Regs() const {
        return current_state.regs;
    }

    std::array<std::uint32_t, 64>& ExtRegs() {
        return current_state.ext_regs;
    }

    const std::array<std::uint32_t, 64>& ExtRegs() const {
        return current_state.ext_regs;
    }

    std::uint32_t Cpsr() const {
        return current_state.Cpsr();
    }

    void SetCpsr(std::uint32_t value) {
        current_state.SetCpsr(value);
    }

    std::uint32_t Fpscr() const {
        return current_state.Fpscr();
    }

    void SetFpscr(std::uint32_t value) {
        current_state.SetFpscr(value);
    }

    void ClearExclusiveState() {
        current_state.exclusive.number = 0;
    }

    void DumpDisassembly() const {
        ASSERT_FALSE("Unimplemented");
    }

private:
    HaltReason Execute(HaltReason (*how)(A32AddressSpace&, A32JitState&, ThreadCode&, volatile u32*)) {
        ASSERT(!jit_interface->is_executing);
        jit_interface->is_executing = true;
        SCOPE_EXIT {
            jit_interface->is_executing = false;
        };

        while (true) {
            if (space->Retired()) {
                space->Leave(thread);
                EnterSpace();
            }
            const HaltReason hr = how(*space, current_state, thread, &halt_reason);
            if (hr != HaltReason{} || !space->Retired()) {
                return hr;
            }
        }
    }

    void EnterSpace() {
        space = share->impl->Space(conf);
        thread = space->NewThreadCode();
        space->Join(thread);
        ConnectState();
    }

    void ConnectState() {
        current_state.exclusive_counters = conf.global_monitor ? conf.global_monitor->Counters() : nullptr;
        current_state.callbacks = conf.callbacks;
        current_state.conf = &conf;
        current_state.coprocessor_data = conf.coprocessor_data;
        current_state.thread_code = &thread;
        current_state.fast_dispatch_table = thread.FastDispatchTable();
        for (size_t mode = 0; mode < current_state.code_tables.size(); mode++) {
            current_state.code_tables[mode] = space->CodeTableOf(mode);
        }
        current_state.return_stack = thread.ReturnStackBase();
    }

    Jit* jit_interface;
    const A32::UserConfig conf;
    const std::shared_ptr<CodeShare> share;
    A32JitState current_state{};
    std::shared_ptr<A32AddressSpace> space;
    ThreadCode thread;

    volatile u32 halt_reason = 0;
};

Jit::Jit(UserConfig conf)
        : impl(std::make_unique<Impl>(this, conf)) {}

Jit::~Jit() = default;

HaltReason Jit::Run() {
    return impl->Run();
}

HaltReason Jit::Step() {
    return impl->Step();
}

void Jit::ClearCache() {
    impl->ClearCache();
}

void Jit::InvalidateCacheRange(std::uint32_t start_address, std::size_t length) {
    impl->InvalidateCacheRange(start_address, length);
}

void Jit::Reset() {
    impl->Reset();
}

void Jit::HaltExecution(HaltReason hr) {
    impl->HaltExecution(hr);
}

void Jit::ClearHalt(HaltReason hr) {
    impl->ClearHalt(hr);
}

std::array<std::uint32_t, 16>& Jit::Regs() {
    return impl->Regs();
}

const std::array<std::uint32_t, 16>& Jit::Regs() const {
    return impl->Regs();
}

std::array<std::uint32_t, 64>& Jit::ExtRegs() {
    return impl->ExtRegs();
}

const std::array<std::uint32_t, 64>& Jit::ExtRegs() const {
    return impl->ExtRegs();
}

std::uint32_t Jit::Cpsr() const {
    return impl->Cpsr();
}

void Jit::SetCpsr(std::uint32_t value) {
    impl->SetCpsr(value);
}

std::uint32_t Jit::Fpscr() const {
    return impl->Fpscr();
}

void Jit::SetFpscr(std::uint32_t value) {
    impl->SetFpscr(value);
}

void Jit::ClearExclusiveState() {
    impl->ClearExclusiveState();
}

void Jit::DumpDisassembly() const {
    impl->DumpDisassembly();
}

}  // namespace Dynarmic::A32
