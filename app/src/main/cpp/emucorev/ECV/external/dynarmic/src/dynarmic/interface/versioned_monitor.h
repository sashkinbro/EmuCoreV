// EmuCoreV project / Copyright (C) 2026 EmuCoreV team
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <type_traits>
#include <vector>

namespace Dynarmic {

// The global monitor of the guest's exclusive loads and stores, without a lock that all processors share.
//
// Every granule of guest memory maps to a counter: even = free, odd = an exclusive store is being made. An exclusive
// load remembers the counter, an exclusive store succeeds only while the counter is still the same and moves it on.
// So a store fails after any other successful exclusive store to that granule, even when the value was put back in the
// meantime (ABA), exactly as the reservation of the hardware is lost; stores that are not exclusive are found by the
// comparison with the loaded value that the caller does in `op`. Two granules that share a counter can only make a
// store fail that would have succeeded, which the architecture allows, and only when the other store has succeeded:
// some processor always makes progress.
//
// The reservation of a processor is touched by its own thread only. Clear and ClearProcessor are for processors that
// are not running.
class VersionedMonitor {
public:
    using VAddr = std::uint64_t;

    explicit VersionedMonitor(size_t processor_count)
            : reservations(processor_count), counters(std::make_unique<Counter[]>(counter_count)) {}

    size_t GetProcessorCount() const {
        return reservations.size();
    }

    /// Marks [address, address+size) as exclusive to the processor and loads the value.
    template<typename T, typename Function>
    T ReadAndMark(size_t processor_id, VAddr address, Function op) {
        static_assert(std::is_trivially_copyable_v<T> && sizeof(T) <= sizeof(Value));
        Reservation& own = reservations[processor_id];
        // Before the value: a store in between leaves an old number here and the exclusive store fails. With an odd number
        // (a store is being made right now) it fails as well.
        own.number = CounterOf(address).load(std::memory_order_acquire);
        own.address = address;
        const T value = op();
        std::memcpy(own.value.data(), &value, sizeof(T));
        return value;
    }

    /// Runs the store when the processor still has its reservation, and ends the reservation. `op` gets the loaded value
    /// and returns whether it stored.
    template<typename T, typename Function>
    bool DoExclusiveOperation(size_t processor_id, VAddr address, Function op) {
        static_assert(std::is_trivially_copyable_v<T> && sizeof(T) <= sizeof(Value));
        Reservation& own = reservations[processor_id];
        const bool same_address = own.address == address;
        own.address = invalid_address;
        if (!same_address || (own.number & 1))
            return false;

        std::atomic<std::uint64_t>& counter = CounterOf(address);
        std::uint64_t number = own.number;
        if (!counter.compare_exchange_strong(number, number + 1, std::memory_order_acq_rel, std::memory_order_relaxed))
            return false;

        T saved_value;
        std::memcpy(&saved_value, own.value.data(), sizeof(T));
        const bool stored = op(saved_value);
        // nothing was written: the other reservations stay good
        counter.store(own.number + (stored ? 2 : 0), std::memory_order_release);
        return stored;
    }

    /// Unmark everything.
    void Clear() {
        for (Reservation& reservation : reservations)
            reservation.address = invalid_address;
    }

    /// Unmark processor id
    void ClearProcessor(size_t processor_id) {
        reservations[processor_id].address = invalid_address;
    }

private:
    using Value = std::array<std::uint64_t, 2>;

    static constexpr VAddr invalid_address = 0xDEAD'DEAD'DEAD'DEADull;
    static constexpr size_t counter_count = 1024;

    // a cache line each: processors that work on different things do not disturb each other
    struct alignas(64) Reservation {
        VAddr address = invalid_address;
        std::uint64_t number = 0;
        Value value{};
    };
    struct alignas(64) Counter {
        std::atomic<std::uint64_t> number{0};
    };

    std::atomic<std::uint64_t>& CounterOf(VAddr address) {
        // 16 bytes: the largest exclusive access
        const std::uint64_t granule = address >> 4;
        return counters[(granule ^ (granule >> 10)) % counter_count].number;
    }

    std::vector<Reservation> reservations;
    std::unique_ptr<Counter[]> counters;
};

}  // namespace Dynarmic
