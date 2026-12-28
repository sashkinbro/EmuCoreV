// Vita3K emulator project
// Copyright (C) 2026 Vita3K team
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

#include <mem/functions.h>
#include <mem/guest_layout.h>
#include <mem/own_memory_file.h>
#include <mem/state.h>

#include <util/align.h>
#include <util/log.h>

#if ECV_ORACLE
#include <android/log.h>
#include <chrono>
#include <pthread.h>
#include <ecv_gpu_trace.h>
#include <ecv_hle_trace.h>
#include <thread>
#endif

#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstring>
#include <mutex>
#include <shared_mutex>
#include <utility>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#else
#include <csignal>
#include <dlfcn.h>
#include <fcntl.h>
#include <setjmp.h>
#include <sys/mman.h>
#include <unistd.h>
#include <unwind.h>
#ifdef __linux__
#include <sys/prctl.h>
#include <sys/uio.h>
#endif
#endif

constexpr uint32_t STANDARD_PAGE_SIZE = KiB(4);
constexpr size_t TOTAL_MEM_SIZE = GiB(4);
// In front of and behind it, see UserConfig::fastmem_has_guards of the JIT
constexpr size_t MEM_GUARD_SIZE = MiB(16);
constexpr bool LOG_PROTECT = false;
#ifdef NDEBUG
constexpr bool PAGE_NAME_TRACKING = false;
#else
constexpr bool PAGE_NAME_TRACKING = true;
#endif

// TODO: support multiple handlers
static AccessViolationHandler access_violation_handler;
// the guest memory state the crash log names guest addresses against (debug crash log only)
static MemState *g_mem_state_for_crash = nullptr;
static void register_access_violation_handler(const AccessViolationHandler &handler);

static Address alloc_inner(MemState &state, uint32_t start_page, uint32_t page_count, const char *name, const bool force);
static void delete_memory(uint8_t *memory);

#ifdef _WIN32
static std::string get_error_msg() {
    return std::system_category().message(GetLastError());
}
#else
static std::string get_error_msg() {
    return strerror(errno);
}
#endif

#ifndef _WIN32
// The 4 GiB of the guest, aligned to 4 GiB and with MEM_GUARD_SIZE of untouchable memory on both sides: the JIT keeps host pointers into
// it and lets the memory instructions add the offsets. Null if there is no room.
static uint8_t *reserve_memory(uintptr_t preferred_base) {
    constexpr size_t wanted = TOTAL_MEM_SIZE + 2 * MEM_GUARD_SIZE;
    const auto reserve = [](uintptr_t hint, size_t size) -> uintptr_t {
        void *const memory = mmap(reinterpret_cast<void *>(hint), size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        return memory == MAP_FAILED ? 0 : reinterpret_cast<uintptr_t>(memory);
    };

    // The address is only a hint, the kernel may choose another one
    uintptr_t start = reserve(preferred_base - MEM_GUARD_SIZE, wanted);
    if (start == 0)
        return nullptr;
    if ((start + MEM_GUARD_SIZE) % TOTAL_MEM_SIZE != 0) {
        munmap(reinterpret_cast<void *>(start), wanted);
        // enough to find an aligned place in it, the rest goes back
        start = reserve(0, wanted + TOTAL_MEM_SIZE);
        if (start == 0)
            return nullptr;
        const uintptr_t base = (start + MEM_GUARD_SIZE + TOTAL_MEM_SIZE - 1) / TOTAL_MEM_SIZE * TOTAL_MEM_SIZE;
        const uintptr_t first = base - MEM_GUARD_SIZE, behind = first + wanted, end = start + wanted + TOTAL_MEM_SIZE;
        if (first != start)
            munmap(reinterpret_cast<void *>(start), first - start);
        if (behind != end)
            munmap(reinterpret_cast<void *>(behind), end - behind);
        start = first;
    }
    return reinterpret_cast<uint8_t *>(start + MEM_GUARD_SIZE);
}
#endif

bool init(MemState &state, const bool use_page_table) {
#ifdef _WIN32
    SYSTEM_INFO system_info = {};
    GetSystemInfo(&system_info);
    state.host_page_size = system_info.dwPageSize;
#else
    state.host_page_size = static_cast<int>(sysconf(_SC_PAGESIZE));
#endif

    assert(state.host_page_size >= 4096); // Limit imposed by Unicorn.

    constexpr uintptr_t preferred_base = 1ULL << 34;
    void *preferred_address = reinterpret_cast<void *>(preferred_base);

#ifdef _WIN32
    state.memory = Memory(static_cast<uint8_t *>(VirtualAlloc(preferred_address, TOTAL_MEM_SIZE, MEM_RESERVE, PAGE_NOACCESS)), delete_memory);
    if (!state.memory) {
        // fallback
        state.memory = Memory(static_cast<uint8_t *>(VirtualAlloc(nullptr, TOTAL_MEM_SIZE, MEM_RESERVE, PAGE_NOACCESS)), delete_memory);

        if (!state.memory) {
            LOG_CRITICAL("VirtualAlloc failed: {}", get_error_msg());
            return false;
        }
    }
#else
    state.memory = Memory(reserve_memory(preferred_base), delete_memory);
    if (!state.memory) {
        LOG_CRITICAL("mmap failed {}", get_error_msg());
        return false;
    }
#endif
    state.constant_ranges.clear();

    const size_t table_length = TOTAL_MEM_SIZE / STANDARD_PAGE_SIZE;
    state.alloc_table = AllocPageTable(new AllocMemPage[table_length]);
    memset(state.alloc_table.get(), 0, sizeof(AllocMemPage) * table_length);

    state.allocator.set_maximum(table_length);

    const auto handler = [&state](uint8_t *addr, bool write) noexcept {
        return handle_access_violation(state, addr, write);
    };
    register_access_violation_handler(handler);
    g_mem_state_for_crash = &state;

    const Address null_address = alloc_inner(state, 0, state.host_page_size / STANDARD_PAGE_SIZE, "null", true);
    assert(null_address == 0);
#ifdef _WIN32
    DWORD old_protect = 0;
    const BOOL ret = VirtualProtect(state.memory.get(), state.host_page_size, PAGE_NOACCESS, &old_protect);
    LOG_CRITICAL_IF(!ret, "VirtualAlloc failed: {}", get_error_msg());
#else
    const int ret = mprotect(state.memory.get(), state.host_page_size, PROT_NONE);
    LOG_CRITICAL_IF(ret == -1, "mprotect failed: {}", get_error_msg());
#endif

    state.use_page_table = use_page_table;
    if (use_page_table) {
        state.page_table = PageTable(new PagePtr[TOTAL_MEM_SIZE / KiB(4)]);
        // we use an absolute offset (it is faster), so each entry is the same
        std::fill_n(state.page_table.get(), TOTAL_MEM_SIZE / KiB(4), state.memory.get());
    }

    return true;
}

static void delete_memory(uint8_t *memory) {
    if (memory != nullptr) {
#ifdef _WIN32
        const BOOL ret = VirtualFree(memory, 0, MEM_RELEASE);
        assert(ret);
#else
        munmap(memory - MEM_GUARD_SIZE, TOTAL_MEM_SIZE + 2 * MEM_GUARD_SIZE);
#endif
    }
}

void add_constant_range(MemState &state, Address start, uint32_t size) {
    const std::lock_guard<std::shared_mutex> lock(state.constant_ranges_mutex);
    state.constant_ranges[start] = start + size;
}

void remove_constant_range(MemState &state, Address start) {
    const std::lock_guard<std::shared_mutex> lock(state.constant_ranges_mutex);
    state.constant_ranges.erase(start);
}

void clear_constant_ranges(MemState &state) {
    const std::lock_guard<std::shared_mutex> lock(state.constant_ranges_mutex);
    state.constant_ranges.clear();
}

bool is_constant(const MemState &state, Address addr) {
    const std::shared_lock<std::shared_mutex> lock(state.constant_ranges_mutex);
    const auto behind = state.constant_ranges.upper_bound(addr);
    return behind != state.constant_ranges.begin() && addr < std::prev(behind)->second;
}

bool is_valid_addr(const MemState &state, Address addr) {
    // Page 0 is reserved in the allocator (so nothing is ever placed at NULL) but never mapped on
    // the host: a near-null guest pointer such as 0x2C must not pass as valid.
    if (addr < STANDARD_PAGE_SIZE)
        return false;
    const uint32_t page_num = addr / STANDARD_PAGE_SIZE;
    return state.allocator.free_slot_count(page_num, page_num + 1) == 0;
}

// re-check under the allocator's writer lock
bool is_valid_addr_synced(MemState &state, Address addr) {
    if (is_valid_addr(state, addr))
        return true;
    const std::lock_guard<std::mutex> lock(state.generation_mutex);
    return is_valid_addr(state, addr);
}

bool is_valid_addr_range(const MemState &state, Address start, Address end) {
    if (start < STANDARD_PAGE_SIZE)
        return false;
    const uint32_t start_page = start / STANDARD_PAGE_SIZE;
    const uint32_t end_page = (uint64_t{ end } + STANDARD_PAGE_SIZE - 1) / STANDARD_PAGE_SIZE;
    return state.allocator.free_slot_count(start_page, end_page) == 0;
}

// Host address of a guest byte and the length of the run from it that is contiguous on the host (with a page table, guest ranges
// mapped for the GPU live in their own host buffer: their linear-arena pages are inaccessible).
static inline uint8_t *debug_host_run(const MemState &state, Address addr, uint32_t size, uint32_t &run) {
    if (!state.use_page_table) {
        run = size;
        return state.memory.get() + addr;
    }
    uint8_t *const base = state.page_table[addr / KiB(4)];
    run = std::min<uint32_t>(size, static_cast<uint32_t>(KiB(4) - (addr & 0xFFFu)));
    while (run < size && state.page_table[(addr + run) / KiB(4)] == base)
        run = std::min<uint32_t>(size, run + static_cast<uint32_t>(KiB(4)));
    return base + addr;
}

#ifdef __linux__
// Copies host bytes with the kernel's copy_from_user through a non-blocking pipe (see debug_safe_copy_guest).
static bool debug_pipe_copy(uint8_t *dst, const uint8_t *src, uint32_t run) {
    thread_local int fds[2] = { -1, -1 };
    if (fds[0] < 0 && pipe2(fds, O_NONBLOCK | O_CLOEXEC) != 0) {
        fds[0] = fds[1] = -1;
        return false;
    }
    constexpr uint32_t chunk = 4096;
    uint32_t off = 0;
    while (off < run) {
        const uint32_t n = std::min<uint32_t>(chunk, run - off);
        if (write(fds[1], src + off, n) != static_cast<ssize_t>(n))
            return false;
        if (read(fds[0], dst + off, n) != static_cast<ssize_t>(n))
            return false;
        off += n;
    }
    return true;
}
#endif

bool debug_safe_copy_guest(const MemState &state, Address addr, void *dst, uint32_t size) {
    if (!state.memory || !dst || !size || addr < state.host_page_size || addr + size < addr)
        return false;
#if defined(_WIN32) && defined(_MSC_VER)
    __try {
        uint32_t done = 0;
        while (done < size) {
            uint32_t run = 0;
            const uint8_t *src = debug_host_run(state, addr + done, size - done, run);
            memcpy(static_cast<uint8_t *>(dst) + done, src, run);
            done += run;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
#else
    // The reserved null page is allocated in the guest bitmap but PROT_NONE on
    // the host. Allocation alone also does not prove a watched page is readable.
    const uint64_t end = uint64_t{addr} + size;
    const auto first_page = addr / STANDARD_PAGE_SIZE;
    const auto end_page = static_cast<uint32_t>((end + STANDARD_PAGE_SIZE - 1) / STANDARD_PAGE_SIZE);
    if (state.allocator.free_slot_count(first_page, end_page) != 0)
        return false;
    uint32_t done = 0;
    while (done < size) {
        uint32_t run = 0;
        uint8_t *src = debug_host_run(state, addr + done, size - done, run);
#ifdef __linux__
        // Read our own process through the kernel so an inaccessible or concurrently
        // protected page fails without re-entering the emulator's signal handler.
        iovec local{ static_cast<uint8_t *>(dst) + done, run };
        iovec remote{ src, run };
        if (process_vm_readv(getpid(), &local, 1, &remote, 1, 0) != static_cast<ssize_t>(run)) {
            // process_vm_readv pins the pages (get_user_pages), which a dma-buf / AHardwareBuffer mapping (native-buffer
            // zero copy) refuses even though the process reads it fine. A pipe write copies through the ordinary user
            // fault path: an inaccessible page still ends in EFAULT, never in a signal.
            if (!debug_pipe_copy(static_cast<uint8_t *>(dst) + done, src, run))
                return false;
        }
#else
        memcpy(static_cast<uint8_t *>(dst) + done, src, run);
#endif
        done += run;
    }
    return true;
#endif
}

bool debug_safe_write_guest(MemState &state, Address addr, const void *src, uint32_t size) {
    if (!addr || addr + size < addr)
        return false;
#if defined(_WIN32) && defined(_MSC_VER)
    __try {
        uint32_t done = 0;
        while (done < size) {
            uint32_t run = 0;
            uint8_t *to = debug_host_run(state, addr + done, size - done, run);
            memcpy(to, static_cast<const uint8_t *>(src) + done, run);
            done += run;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
#else
    if (!is_valid_addr_range(state, addr, addr + size))
        return false;
    uint32_t done = 0;
    while (done < size) {
        uint32_t run = 0;
        uint8_t *to = debug_host_run(state, addr + done, size - done, run);
        memcpy(to, static_cast<const uint8_t *>(src) + done, run);
        done += run;
    }
    return true;
#endif
}

// The pages are taken from the allocator already: makes them accessible and empty.
static Address commit_pages(MemState &state, uint32_t page_num, uint32_t page_count, const char *name) {
    const uint32_t size = page_count * STANDARD_PAGE_SIZE;
    const Address addr = page_num * STANDARD_PAGE_SIZE;

    const Address commit_start = align_down(addr, state.host_page_size);
    const Address commit_end = align(addr + size, state.host_page_size);
    const uint32_t commit_size = commit_end - commit_start;
    uint8_t *const commit_ptr = &state.memory[commit_start];

    // Make memory chunk available to access
#ifdef _WIN32
    const void *const ret = VirtualAlloc(commit_ptr, commit_size, MEM_COMMIT, PAGE_READWRITE);
    LOG_CRITICAL_IF(!ret, "VirtualAlloc failed: {}", get_error_msg());
#else
    const int ret = mprotect(commit_ptr, commit_size, PROT_READ | PROT_WRITE);
    LOG_CRITICAL_IF(ret == -1, "mprotect failed: {}", get_error_msg());
#endif
#ifdef _WIN32
    std::memset(&state.memory[addr], 0, size);
#else
    // Whole pages of a big block are left to the system: it gives them empty when they are touched the first time,
    // parts of a heap the game never uses take no memory of the device.
    const Address inner_start = align(addr, state.host_page_size);
    const Address inner_end = align_down(addr + size, state.host_page_size);
    if (size >= KiB(64) && madvise(&state.memory[inner_start], inner_end - inner_start, MADV_DONTNEED) == 0) {
        std::memset(&state.memory[addr], 0, inner_start - addr);
        std::memset(&state.memory[inner_end], 0, addr + size - inner_end);
    } else {
        std::memset(&state.memory[addr], 0, size);
    }
#endif

    AllocMemPage &page = state.alloc_table[page_num];
    assert(!page.allocated);
    page.allocated = 1;
    page.size = page_count;

    if (PAGE_NAME_TRACKING) {
        state.page_name_map.emplace(page_num, name);
    }

    return addr;
}

// at least one page, so that every block has an address of its own
static uint32_t pages_of(uint32_t size) {
    return std::max<uint32_t>(size / STANDARD_PAGE_SIZE + (size % STANDARD_PAGE_SIZE != 0), 1);
}

static Address alloc_inner(MemState &state, uint32_t start_page, uint32_t page_count, const char *name, const bool force) {
    const int page_num = force ? (state.allocator.allocate_at(start_page, page_count) < 0 ? -1 : static_cast<int>(start_page))
                               : state.allocator.allocate_from(start_page, page_count, false);
    return page_num < 0 ? 0 : commit_pages(state, page_num, page_count, name);
}

Address alloc_aligned(MemState &state, uint32_t size, const char *name, unsigned int alignment, Address start_addr) {
    const std::lock_guard<std::mutex> lock(state.generation_mutex);
    const uint32_t page_count = pages_of(size);
    const int page_num = state.allocator.allocate_aligned(start_addr / STANDARD_PAGE_SIZE, UINT32_MAX, page_count, std::max<uint32_t>(alignment / STANDARD_PAGE_SIZE, 1));
    return page_num < 0 ? 0 : commit_pages(state, page_num, page_count, name);
}

Address alloc_program(MemState &state, uint32_t size, const char *name, uint32_t alignment, bool at_end) {
    const std::lock_guard<std::mutex> lock(state.generation_mutex);
    const uint32_t page_count = pages_of(size);
    alignment = std::max(alignment, guest_layout::alignment_of(page_count * STANDARD_PAGE_SIZE));
    const int page_num = state.allocator.allocate_aligned(guest_layout::program_start / STANDARD_PAGE_SIZE, UINT32_MAX, page_count, alignment / STANDARD_PAGE_SIZE, at_end);
    return page_num < 0 ? 0 : commit_pages(state, page_num, page_count, name);
}

Address split_first_page(MemState &state, Address address) {
    const std::lock_guard<std::mutex> lock(state.generation_mutex);
    const uint32_t first = address / STANDARD_PAGE_SIZE;
    AllocMemPage &whole = state.alloc_table[first];
    assert(whole.allocated && whole.size > 1);
    AllocMemPage &rest = state.alloc_table[first + 1];
    assert(!rest.allocated);
    rest.allocated = 1;
    rest.size = whole.size - 1;
    whole.size = 1;
    if (PAGE_NAME_TRACKING)
        state.page_name_map.emplace(first + 1, state.page_name_map.find(first)->second);
    return address + STANDARD_PAGE_SIZE;
}

static void align_to_page(MemState &state, Address &addr, Address &size) {
    const Address end = align(addr + size, STANDARD_PAGE_SIZE);
    addr = align_down(addr, STANDARD_PAGE_SIZE);
    size = end - addr;
}

static bool apply_host_protect(uint8_t *target, size_t size, const MemPerm perm, size_t host_page_size) {
    uint8_t *aligned_start = reinterpret_cast<uint8_t *>(
        align_down(reinterpret_cast<uintptr_t>(target), host_page_size));
    uint8_t *aligned_end = reinterpret_cast<uint8_t *>(align(reinterpret_cast<uintptr_t>(target + size), host_page_size));
    size_t aligned_size = aligned_end - aligned_start;

#ifdef _WIN32
    DWORD old_protect = 0;
    const BOOL ret = VirtualProtect(aligned_start, aligned_size, (perm == MemPerm::None) ? PAGE_NOACCESS : ((perm == MemPerm::ReadOnly) ? PAGE_READONLY : PAGE_READWRITE), &old_protect);
    LOG_CRITICAL_IF(!ret, "VirtualProtect failed: {}", get_error_msg());
    return ret != 0;
#else
#if ECV_ORACLE
    const auto oracle_t0 = std::chrono::steady_clock::now();
#endif
    const int ret = mprotect(aligned_start, aligned_size, (perm == MemPerm::None) ? PROT_NONE : ((perm == MemPerm::ReadOnly) ? PROT_READ : (PROT_READ | PROT_WRITE)));
#if ECV_ORACLE
    {
        const auto oracle_ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - oracle_t0).count();
        if (oracle_ms >= 10) {
            char oracle_name[32] = "";
            pthread_getname_np(pthread_self(), oracle_name, sizeof(oracle_name));
            __android_log_print(ANDROID_LOG_WARN, "GPUTRACE", "slow mprotect %lld ms thread=%s size=%zu perm=%d", static_cast<long long>(oracle_ms),
                oracle_name, aligned_size, static_cast<int>(perm));
        }
    }
#endif
    LOG_CRITICAL_IF(ret == -1, "mprotect failed: {}", get_error_msg());
    return ret != -1;
#endif
}

static void release_external_shadow_pages(uint8_t *target, size_t size, size_t host_page_size) {
    constexpr bool release_shadow_pages_when_mapped = true;
    if (!release_shadow_pages_when_mapped)
        return;
#ifndef _WIN32
    // Windows deliberately excluded here
    uint8_t *inner_start = reinterpret_cast<uint8_t *>(align(reinterpret_cast<uintptr_t>(target), host_page_size));
    uint8_t *inner_end = reinterpret_cast<uint8_t *>(align_down(reinterpret_cast<uintptr_t>(target + size), host_page_size));
    if (inner_end <= inner_start)
        return;

    const size_t inner_size = static_cast<size_t>(inner_end - inner_start);
    if (madvise(inner_start, inner_size, MADV_DONTNEED) == -1) {
        LOG_WARN_ONCE("madvise(MADV_DONTNEED) failed releasing externally mapped pages: {}", get_error_msg());
        return;
    }

#else
    (void)target;
    (void)size;
    (void)host_page_size;
#endif
}

void unprotect_inner(MemState &state, Address addr, uint32_t size) {
    if (LOG_PROTECT) {
        fmt::print("Unprotect: {} {}\n", log_hex(addr), size);
    }
    uint8_t *addr_ptr = state.use_page_table ? state.page_table[addr / KiB(4)] : state.memory.get();
    apply_host_protect(&addr_ptr[addr], size, MemPerm::ReadWrite, state.host_page_size);
}

void protect_inner(MemState &state, Address addr, uint32_t size, const MemPerm perm) {
    uint8_t *addr_ptr = state.use_page_table ? state.page_table[addr / KiB(4)] : state.memory.get();
    apply_host_protect(&addr_ptr[addr], size, perm, state.host_page_size);
}

// The first closed piece that can reach into a range beginning at addr
static auto first_closed(MemState &state, const Address addr) {
    return state.closed_pages.lower_bound(addr >= max_closed_size ? addr - max_closed_size + 1 : 0);
}

// Sets the protection of a range except where pages are closed
static void protect_open_pages(MemState &state, Address addr, const uint32_t size, const MemPerm perm) {
    const uint64_t end = static_cast<uint64_t>(addr) + size;
    if (!state.closed_pages.empty()) {
        for (auto it = first_closed(state, addr); it != state.closed_pages.end() && it->first < end; ++it) {
            const uint64_t closed_end = static_cast<uint64_t>(it->first) + it->second.size;
            if (closed_end <= addr)
                continue;
            if (it->first > addr)
                protect_inner(state, addr, it->first - addr, perm);
            if (closed_end >= end)
                return;
            addr = static_cast<Address>(closed_end);
        }
    }
    protect_inner(state, addr, static_cast<uint32_t>(end - addr), perm);
}

void close_pages(MemState &state, const Address addr, const uint32_t size, ProtectCallback touched, std::weak_ptr<void> owner) {
    assert(size > 0 && size <= max_closed_size && addr % state.host_page_size == 0 && size % state.host_page_size == 0);
    const std::lock_guard<std::mutex> lock(state.protect_mutex);
    state.closed_pages.emplace(addr, ClosedPages{ size, std::move(touched), std::move(owner) });
    protect_inner(state, addr, size, MemPerm::None);
}

// Under the lock
static bool is_closed(MemState &state, const Address vaddr) {
    if (state.closed_pages.empty())
        return false;
    for (auto it = first_closed(state, vaddr); it != state.closed_pages.end() && it->first <= vaddr; ++it) {
        if (static_cast<uint64_t>(it->first) + it->second.size > vaddr)
            return true;
    }
    return false;
}

// Under the lock. Opens every closed piece that holds vaddr; false: there is none.
static bool open_closed_pages(MemState &state, const Address vaddr, const bool write) {
    if (state.closed_pages.empty())
        return false;
    Address begin = vaddr;
    uint64_t end = vaddr;
    for (auto it = first_closed(state, vaddr); it != state.closed_pages.end() && it->first <= vaddr;) {
        if (static_cast<uint64_t>(it->first) + it->second.size <= vaddr) {
            ++it;
            continue;
        }
        begin = std::min(begin, it->first);
        end = std::max(end, static_cast<uint64_t>(it->first) + it->second.size);
        if (!it->second.owner.expired())
            it->second.touched(vaddr, write);
        it = state.closed_pages.erase(it);
    }
    if (end == vaddr)
        return false;
    // what the segments allow there
    Address open_from = begin;
    const auto up_to = [&](const uint64_t to, const MemPerm perm) {
        if (to > open_from) {
            protect_open_pages(state, open_from, static_cast<uint32_t>(to - open_from), perm);
            open_from = static_cast<Address>(to);
        }
    };
    // the tree is in reverse order: from the last segment that begins at or before `begin` upwards
    auto segment = state.protect_tree.lower_bound(begin);
    if (segment == state.protect_tree.end() && !state.protect_tree.empty())
        --segment;
    while (segment != state.protect_tree.end() && segment->first < end) {
        const uint64_t segment_end = static_cast<uint64_t>(segment->first) + segment->second.size;
        if (segment_end > open_from) {
            up_to(std::max<uint64_t>(segment->first, open_from), MemPerm::ReadWrite);
            up_to(std::min(segment_end, end), segment->second.perm);
        }
        if (segment == state.protect_tree.begin())
            break;
        --segment;
    }
    up_to(end, MemPerm::ReadWrite);
    return true;
}

std::string (*g_fault_context_provider)() = nullptr;

void set_fault_context_provider(std::string (*provider)()) {
    g_fault_context_provider = provider;
}

static inline uint8_t *guest_host_ptr(const MemState &mem, Address addr) {
    return mem.use_page_table ? mem.page_table[addr / KiB(4)] + addr : mem.memory.get() + addr;
}

static inline bool guest_range_contiguous(const MemState &mem, Address addr, uint32_t size) {
    if (!mem.use_page_table || size <= 1)
        return true;
    const uint8_t *const base = mem.page_table[addr / KiB(4)];
    for (Address page = (addr | 0xFFFu) + 1; page < addr + size; page += KiB(4)) {
        if (mem.page_table[page / KiB(4)] != base)
            return false;
    }
    return true;
}

void memcpy_to_guest(MemState &mem, Address dst, const void *src, uint32_t size) {
    if (!dst || size == 0)
        return;
    if (guest_range_contiguous(mem, dst, size)) {
        memcpy(guest_host_ptr(mem, dst), src, size);
        return;
    }
    const std::shared_lock<std::shared_mutex> transition_lock(mem.external_transition_mutex);
    const uint8_t *s = static_cast<const uint8_t *>(src);
    uint32_t off = 0;
    while (off < size) {
        const Address cur = dst + off;
        const uint32_t chunk = std::min<uint32_t>(size - off, static_cast<uint32_t>(KiB(4) - (cur & 0xFFFu)));
        memcpy(guest_host_ptr(mem, cur), s + off, chunk);
        off += chunk;
    }
}

void memcpy_from_guest(MemState &mem, void *dst, Address src, uint32_t size) {
    if (!src || size == 0)
        return;
    if (guest_range_contiguous(mem, src, size)) {
        memcpy(dst, guest_host_ptr(mem, src), size);
        return;
    }
    const std::shared_lock<std::shared_mutex> transition_lock(mem.external_transition_mutex);
    uint8_t *d = static_cast<uint8_t *>(dst);
    uint32_t off = 0;
    while (off < size) {
        const Address cur = src + off;
        const uint32_t chunk = std::min<uint32_t>(size - off, static_cast<uint32_t>(KiB(4) - (cur & 0xFFFu)));
        memcpy(d + off, guest_host_ptr(mem, cur), chunk);
        off += chunk;
    }
}

bool handle_access_violation(MemState &state, uint8_t *addr, bool write) noexcept {
    const uintptr_t memory_addr = reinterpret_cast<uintptr_t>(state.memory.get());
    const uintptr_t fault_addr = reinterpret_cast<uintptr_t>(addr);

    Address vaddr = 0;
#if ECV_ORACLE
    ecv::oracle::gpu::dbg_stall_once(ecv::oracle::gpu::DBG_STALL_FAULT_NOLOCK, "fault(no lock)");
#endif
    std::unique_lock<std::mutex> lock(state.protect_mutex);
#if ECV_ORACLE
    ecv::oracle::gpu::dbg_stall_once(ecv::oracle::gpu::DBG_STALL_FAULT, "fault(locked)");
#endif
    if (fault_addr < memory_addr || fault_addr >= memory_addr + TOTAL_MEM_SIZE) {
        if (state.use_page_table) {
            // this may come from an external mapping
            uint64_t addr_val = std::bit_cast<uint64_t>(addr);
            auto it = state.external_mapping.lower_bound(addr_val);
            if (it != state.external_mapping.end() && addr_val < it->first + it->second.size) {
                vaddr = static_cast<Address>(addr_val - it->first + it->second.address);
            } else {
                return false;
            }
        } else {
            return false;
        }
    } else {
        vaddr = static_cast<Address>(fault_addr - memory_addr);
    }

    if (!is_valid_addr(state, vaddr)) {
        return false;
    }
    if (LOG_PROTECT) {
        fmt::print("Access: {}\n", log_hex(vaddr));
    }

    // never allow accesses to the null guard page - letting them through silently corrupts low memory
    if (vaddr < 0x1000) {
        return false;
    }

    // newer bytes may be missing again by the time the first ones have come
    while (state.before_open && is_closed(state, vaddr) && !(*state.before_open)(vaddr, false)) {
        const auto fetch = state.before_open;
        lock.unlock();
        const bool there = (*fetch)(vaddr, true);
        lock.lock();
        // another thread that touched it has opened it meanwhile
        if (!is_closed(state, vaddr))
            return true;
        if (!there)
            break;
    }

    // a write of pages that somebody watches faults again and is told below
    if (open_closed_pages(state, vaddr, write))
        return true;

    // HACK: keep going recovery for faults with no covering protect_tree entry
    const auto unhandled_but_valid = [&]() {
        apply_host_protect(reinterpret_cast<uint8_t *>(align_down(fault_addr, state.host_page_size)),
            state.host_page_size, MemPerm::ReadWrite, state.host_page_size);
        LOG_CRITICAL_ONCE("Unhandled {} to protected-but-valid region. vaddr=0x{:X} host=0x{:X}{}",
            write ? "write" : "read", vaddr, fault_addr,
            g_fault_context_provider ? g_fault_context_provider() : std::string());
    };

    auto it = state.protect_tree.lower_bound(vaddr);
    if (it == state.protect_tree.end()) {
        unhandled_but_valid();
        return true;
    }

    ProtectSegmentInfo &info = it->second;
    if (vaddr < it->first || vaddr >= it->first + info.size) {
        unhandled_but_valid();
        return true;
    }

    // Two threads touched the same closed page and the other one has opened it. Watchers of writes are not concerned.
    if (!write && info.perm != MemPerm::None) {
        const Address page = align_down(vaddr, state.host_page_size);
        protect_open_pages(state, page, state.host_page_size, info.perm);
        return true;
    }

    for (auto &block : info.blocks) {
        if (block.has_owner && block.owner.expired())
            continue;
        block.callback(vaddr, write);
    }

    protect_open_pages(state, it->first, info.size, MemPerm::ReadWrite);
    state.protect_tree.erase(it);

    return true;
}

void notify_external_write(MemState &state, Address addr, uint32_t size) {
    if (size == 0)
        return;
    const std::unique_lock<std::mutex> lock(state.protect_mutex);
    const uint64_t end = static_cast<uint64_t>(addr) + size;
    // the tree is ordered by descending address: start at the last segment beginning inside the range and walk down
    auto it = state.protect_tree.lower_bound(static_cast<Address>(end - 1));
    while (it != state.protect_tree.end() && static_cast<uint64_t>(it->first) + it->second.size > addr) {
        // what a CPU write fault on this segment does (handle_access_violation): every watcher is told, the segment opens; but it stays
        // as it is for those that go on watching
        const Address first = std::max(addr, it->first);
        std::erase_if(it->second.blocks, [first](ProtectBlockInfo &block) {
            if (block.has_owner && block.owner.expired())
                return true;
            if (block.own_write) {
                block.own_write();
                return false;
            }
            block.callback(first, true);
            return true;
        });
        if (!it->second.blocks.empty()) {
            ++it;
            continue;
        }
        protect_open_pages(state, it->first, it->second.size, MemPerm::ReadWrite);
        it = state.protect_tree.erase(it);
    }
}

Address host_to_guest(const MemState &state, const void *host) {
    if (host == nullptr)
        return 0;

    const uint64_t host_val = std::bit_cast<uint64_t>(host);
    const uint64_t memory_base = std::bit_cast<uint64_t>(state.memory.get());

    // Fast path: the pointer is inside the linear guest-RAM window. Covers most conversions and takes no lock
    if (host_val >= memory_base && host_val < memory_base + TOTAL_MEM_SIZE)
        return static_cast<Address>(host_val - memory_base);

    // Otherwise the pointer lives inside an external GPU mapping whose pages were pointed away
    if (state.use_page_table) {
        const std::lock_guard<std::mutex> ext_lock(state.external_mapping_mutex);
        auto it = state.external_mapping.lower_bound(host_val);
        if (it != state.external_mapping.end() && host_val < it->first + it->second.size)
            return it->second.address + static_cast<Address>(host_val - it->first);
    }

    // Fallback: linear (likely a bogus pointer?)
    return static_cast<Address>(host_val - memory_base);
}

bool add_protect(MemState &state, Address addr, const uint32_t size, const MemPerm perm, const ProtectCallback &callback, std::weak_ptr<void> owner,
    std::function<void()> own_write) {
#if ECV_ORACLE
    ecv::oracle::gpu::dbg_stall_once(ecv::oracle::gpu::DBG_STALL_PROTECT_NOLOCK, "add_protect(no lock)");
#endif
    const std::lock_guard<std::mutex> lock(state.protect_mutex);
    ProtectSegmentInfo protect(size, perm);
    align_to_page(state, addr, protect.size);

    ProtectBlockInfo block;
    block.size = size;
    block.callback = callback;
    block.has_owner = !owner.expired();
    block.owner = std::move(owner);
    block.own_write = std::move(own_write);

    protect.blocks.push_back(std::move(block));

    auto it = state.protect_tree.lower_bound(addr);
    if (it == state.protect_tree.end() || it->first + it->second.size <= addr) {
        if (it == state.protect_tree.begin())
            it = state.protect_tree.end();
        else
            --it;
    }

    while (it != state.protect_tree.end() && static_cast<uint64_t>(it->first) < static_cast<uint64_t>(addr) + protect.size) {
        const Address start = std::min(it->first, addr);
        protect.size = std::max(it->first + it->second.size, addr + protect.size) - start;
        addr = start;
        if (it->second.blocks.size() > protect.blocks.size())
            std::swap(protect.blocks, it->second.blocks);
        protect.blocks.reserve(protect.blocks.size() + it->second.blocks.size());
        for (auto &b : it->second.blocks)
            protect.blocks.push_back(std::move(b));
        protect.prune_threshold = std::max(protect.prune_threshold, it->second.prune_threshold);
        protect.perm = most_restrictive_perm(protect.perm, it->second.perm);

        if (it == state.protect_tree.begin()) {
            state.protect_tree.erase(it);
            break;
        }

        // protect tree is in reverse order, so decrease it
        state.protect_tree.erase(it--);
    }

    if (protect.blocks.size() >= protect.prune_threshold) {
        std::erase_if(protect.blocks, [](const ProtectBlockInfo &b) {
            return b.has_owner && b.owner.expired();
        });
        protect.prune_threshold = std::max<size_t>(64, protect.blocks.size() * 2);
    }

#if ECV_ORACLE
    {
        // debug A/B: emulate a ~75 ms mmap_lock stall of this call once per second
        static std::chrono::steady_clock::time_point oracle_next_stall{};
        const auto now = std::chrono::steady_clock::now();
        if (ecv::oracle::gpu::dbg(ecv::oracle::gpu::DBG_STALL_PROTECT) && now >= oracle_next_stall) {
            oracle_next_stall = now + std::chrono::milliseconds(1050);
            char oracle_name[32] = "";
            pthread_getname_np(pthread_self(), oracle_name, sizeof(oracle_name));
            __android_log_print(ANDROID_LOG_WARN, "GPUTRACE", "stall add_protect addr=0x%08X size=0x%X thread=%s", addr, protect.size, oracle_name);
            std::this_thread::sleep_for(std::chrono::milliseconds(75));
        }
    }
#endif
    protect_open_pages(state, addr, protect.size, protect.perm);

    state.protect_tree.emplace(addr, std::move(protect));
    return true;
}

#ifdef __linux__
// The kernel writes through this file into private pages of any protection, as a debugger does. -1: it does not here.
struct OwnMemorySystem {
    static int open() { return ::open("/proc/self/mem", O_RDWR | O_CLOEXEC); }
    static int dumpable() { return prctl(PR_GET_DUMPABLE, 0, 0, 0, 0); }
    static bool set_dumpable(const int value) { return prctl(PR_SET_DUMPABLE, value, 0, 0, 0) == 0; }
};

static int own_memory_file() {
    static const int file = [] {
#if ECV_ORACLE
        // the lab build may be profiled and owns the file anyway: take the way of a release build, or nobody sees when that one fails
        const int lab_dumpable = OwnMemorySystem::dumpable();
        OwnMemorySystem::set_dumpable(0);
        const int fd = open_own_memory(OwnMemorySystem{});
        OwnMemorySystem::set_dumpable(lab_dumpable);
#else
        const int fd = open_own_memory(OwnMemorySystem{});
#endif
        const size_t page_size = static_cast<size_t>(sysconf(_SC_PAGESIZE));
        void *const page = mmap(nullptr, page_size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        constexpr uint32_t value = 0x45435601;
        const bool works = fd >= 0 && page != MAP_FAILED
            && pwrite64(fd, &value, sizeof(value), static_cast<off64_t>(reinterpret_cast<uintptr_t>(page))) == sizeof(value)
            && mprotect(page, page_size, PROT_READ) == 0 && *static_cast<const volatile uint32_t *>(page) == value;
        if (page != MAP_FAILED)
            munmap(page, page_size);
        if (works)
            return fd;
        LOG_ERROR("Closed guest pages cannot be written here: every picture is copied to the guest at once, which is slow");
        if (fd >= 0)
            close(fd);
        return -1;
    }();
    return file;
}
#endif

bool can_write_closed_pages() {
#ifdef __linux__
    return own_memory_file() >= 0;
#else
    return false;
#endif
}

void write_closed_pages(MemState &state, Address addr, const uint8_t *src, uint32_t size) {
    uint8_t *const to = &state.memory[addr];
    uint32_t done = 0;
#ifdef __linux__
    while (done < size) {
        const ssize_t written = pwrite64(own_memory_file(), src + done, size - done, static_cast<off64_t>(reinterpret_cast<uintptr_t>(to + done)));
        if (written < 0 && errno == EINTR)
            continue;
        if (written <= 0)
            break;
        done += static_cast<uint32_t>(written);
    }
#endif
    if (done < size) {
        LOG_ERROR_ONCE("Closed guest pages at {} could not be written: {}", log_hex(addr), get_error_msg());
        uint8_t *const first = reinterpret_cast<uint8_t *>(align_down(reinterpret_cast<uintptr_t>(to + done), state.host_page_size));
        uint8_t *const last = reinterpret_cast<uint8_t *>(align(reinterpret_cast<uintptr_t>(to + size), state.host_page_size));
        apply_host_protect(first, static_cast<size_t>(last - first), MemPerm::ReadWrite, state.host_page_size);
        memcpy(to + done, src + done, size - done);
    }
}

void read_closed_pages(MemState &state, Address addr, uint8_t *dst, uint32_t size) {
    const uint8_t *const from = &state.memory[addr];
    uint32_t done = 0;
#ifdef __linux__
    while (done < size) {
        const ssize_t got = pread64(own_memory_file(), dst + done, size - done, static_cast<off64_t>(reinterpret_cast<uintptr_t>(from + done)));
        if (got < 0 && errno == EINTR)
            continue;
        if (got <= 0)
            break;
        done += static_cast<uint32_t>(got);
    }
#endif
    if (done < size) {
        LOG_ERROR_ONCE("Closed guest pages at {} could not be read: {}", log_hex(addr), get_error_msg());
        memset(dst + done, 0, size - done);
    }
}

bool is_protecting(MemState &state, Address addr, MemPerm *perm) {
    const std::lock_guard<std::mutex> lock(state.protect_mutex);
    auto ite = state.protect_tree.lower_bound(addr);

    for (auto it = first_closed(state, addr); it != state.closed_pages.end() && it->first <= addr; ++it) {
        if (addr - it->first < it->second.size) {
            if (perm)
                *perm = MemPerm::None;
            return true;
        }
    }

    if (ite != state.protect_tree.end() && addr < ite->first + ite->second.size) {
        if (perm)
            *perm = ite->second.perm;

        return true;
    }

    return false;
}

void pin_to_arena(const MemState &const_mem, Address addr, uint32_t size) {
    MemState &mem = const_cast<MemState &>(const_mem);
    if (!mem.use_page_table || size == 0)
        return;
    const std::unique_lock<std::shared_mutex> transition_lock(mem.external_transition_mutex);
    mem.arena_pins.add(addr, size);
    const uint32_t last_page = static_cast<uint32_t>((uint64_t{ addr } + size - 1) / KiB(4));
    for (uint32_t page = addr / KiB(4); page <= last_page; page++) {
        uint8_t *const entry = mem.page_table[page];
        if (!entry || entry == mem.memory.get())
            continue;
        // already mapped: the live bytes are in the mapped buffer, bring them back
        uint8_t *const arena = &mem.memory[static_cast<size_t>(page) * KiB(4)];
        if (apply_host_protect(arena, KiB(4), MemPerm::ReadWrite, mem.host_page_size))
            memcpy(arena, entry + static_cast<size_t>(page) * KiB(4), KiB(4));
        std::atomic_thread_fence(std::memory_order_release);
        mem.page_table[page] = mem.memory.get();
    }
}

void unpin_from_arena(const MemState &mem, Address addr, uint32_t size) {
    if (!mem.use_page_table)
        return;
    const_cast<MemState &>(mem).arena_pins.remove(addr, size);
}

void add_external_mapping(MemState &mem, Address addr, uint32_t size, uint8_t *addr_ptr) {
    assert((size & 4095) == 0);
    if (!mem.use_page_table)
        return;

    uint64_t addr_value = std::bit_cast<uint64_t>(addr_ptr);
    uint8_t *page_table_entry = addr_ptr - addr;
    uint8_t *original_address = &mem.memory[addr];

    const std::unique_lock<std::shared_mutex> transition_lock(mem.external_transition_mutex);

    memcpy(addr_ptr, original_address, size);

    int verify_pass = 0;
    for (; verify_pass < 4; verify_pass++) {
        int recopied = 0;
        for (uint32_t off = 0; off < size; off += KiB(4)) {
            if (memcmp(addr_ptr + off, original_address + off, KiB(4)) != 0) {
                memcpy(addr_ptr + off, original_address + off, KiB(4));
                recopied++;
            }
        }
        if (recopied == 0)
            break;
        LOG_WARN("add_external_mapping 0x{:X} size 0x{:X}: verify pass {} re-copied {} page(s) changed by a concurrent writer", addr, size, verify_pass, recopied);
    }

    std::atomic_thread_fence(std::memory_order_release);
    mem.arena_pins.for_each_unpinned_run(addr, size, [&](Address run, uint32_t run_size) {
        for (uint32_t block = 0; block < run_size / KiB(4); block++)
            mem.page_table[run / KiB(4) + block] = page_table_entry;
        apply_host_protect(&mem.memory[run], run_size, MemPerm::None, mem.host_page_size);
        release_external_shadow_pages(&mem.memory[run], run_size, mem.host_page_size);
    });

    const std::unique_lock<std::mutex> lock(mem.protect_mutex);
    const std::lock_guard<std::mutex> ext_lock(mem.external_mapping_mutex);
    mem.external_mapping[addr_value] = { addr, size };
}

void remove_external_mapping(MemState &mem, uint8_t *addr_ptr, uint32_t size) {
    uint64_t addr_value = std::bit_cast<uint64_t>(addr_ptr);
    MemExternalMapping mapping;
    if (mem.use_page_table) {
        const std::unique_lock<std::mutex> lock(mem.protect_mutex);
        const std::lock_guard<std::mutex> ext_lock(mem.external_mapping_mutex);
        auto it = mem.external_mapping.find(addr_value);
        if (it == mem.external_mapping.end()) {
            LOG_ERROR("[EXTMAP] remove MISS key=0x{:X} size=0x{:X}: entry already gone (was crashing via end() deref); {} live entries:", addr_value, size, mem.external_mapping.size());
            int shown = 0;
            for (const auto &kv : mem.external_mapping) {
                if (shown++ >= 16) {
                    LOG_ERROR("[EXTMAP]   ... ({} more)", mem.external_mapping.size() - 16);
                    break;
                }
                LOG_ERROR("[EXTMAP]   live key=0x{:X} guest=0x{:X} size=0x{:X}", kv.first, kv.second.address, kv.second.size);
            }
            return;
        }

        mapping = it->second;
        mem.external_mapping.erase(it);
    } else {
        mapping.address = static_cast<Address>(addr_ptr - mem.memory.get());
        mapping.size = size;
    }

    // remove all protections on this range
    unprotect_inner(mem, mapping.address, mapping.size);
    {
        const std::unique_lock<std::mutex> lock(mem.protect_mutex);
        std::erase_if(mem.closed_pages, [&](const auto &closed) {
            return closed.first < static_cast<uint64_t>(mapping.address) + mapping.size && static_cast<uint64_t>(closed.first) + closed.second.size > mapping.address;
        });
        auto prot_it = mem.protect_tree.lower_bound(mapping.address);
        if (prot_it == mem.protect_tree.end() || prot_it->first + prot_it->second.size <= mapping.address) {
            if (prot_it == mem.protect_tree.begin())
                prot_it = mem.protect_tree.end();
            else
                --prot_it;
        }

        while (prot_it != mem.protect_tree.end() && prot_it->first < mapping.address + mapping.size) {
            if (prot_it == mem.protect_tree.begin()) {
                mem.protect_tree.erase(prot_it);
                break;
            }

            mem.protect_tree.erase(prot_it--);
        }
    }

    if (mem.use_page_table) {
        const std::unique_lock<std::shared_mutex> transition_lock(mem.external_transition_mutex);

        uint8_t *arena = &mem.memory[mapping.address];
        // The guest can free this memblock while the unmap is still deferred
        if (apply_host_protect(arena, mapping.size, MemPerm::ReadWrite, mem.host_page_size)) {
            // pinned pages are authoritative in the arena: the mapped buffer holds stale bytes of them
            mem.arena_pins.for_each_unpinned_run(mapping.address, mapping.size, [&](Address run, uint32_t run_size) {
                memcpy(&mem.memory[run], addr_ptr + (run - mapping.address), run_size);
            });
            for (int verify_pass = 0; verify_pass < 4; verify_pass++) {
                int recopied = 0;
                for (uint32_t off = 0; off < mapping.size; off += KiB(4)) {
                    if (mem.arena_pins.contains((mapping.address + off) / KiB(4)))
                        continue;
                    if (memcmp(arena + off, addr_ptr + off, KiB(4)) != 0) {
                        memcpy(arena + off, addr_ptr + off, KiB(4));
                        recopied++;
                    }
                }
                if (recopied == 0)
                    break;
                LOG_WARN("remove_external_mapping 0x{:X} size 0x{:X}: verify pass {} re-copied {} page(s) changed by a concurrent writer", mapping.address, mapping.size, verify_pass, recopied);
            }
        } else {
            LOG_WARN("remove_external_mapping 0x{:X} size 0x{:X}: arena decommitted (guest freed it under a deferred unmap) — skipping copy-back", mapping.address, mapping.size);
        }

        std::atomic_thread_fence(std::memory_order_release);
        for (uint32_t block = 0; block < mapping.size / KiB(4); block++)
            mem.page_table[mapping.address / KiB(4) + block] = mem.memory.get();
    }
}

Address alloc(MemState &state, uint32_t size, const char *name, Address start_addr) {
    const std::lock_guard<std::mutex> lock(state.generation_mutex);
    if (start_addr == user_main_memory_start) {
        // what the emulator itself needs in guest memory never lies where the console has memory of the program
        const uint32_t page_count = pages_of(size);
        int page_num = state.allocator.allocate_aligned(start_addr / STANDARD_PAGE_SIZE, guest_layout::program_start / STANDARD_PAGE_SIZE, page_count, 1);
        if (page_num < 0)
            page_num = state.allocator.allocate_aligned(guest_layout::spare_start / STANDARD_PAGE_SIZE, UINT32_MAX, page_count, 1);
        return page_num < 0 ? 0 : commit_pages(state, page_num, page_count, name);
    }
    return alloc_inner(state, start_addr / STANDARD_PAGE_SIZE, pages_of(size), name, false);
}

Address alloc_at(MemState &state, Address address, uint32_t size, const char *name) {
    auto addr = try_alloc_at(state, address, size, name);
    LOG_CRITICAL_IF(addr == 0, "Failed to allocate at specific page. Memory address:{}, size:{}, name:{}", log_hex(address), log_hex(size), name);
    return addr;
}

Address try_alloc_at(MemState &state, Address address, uint32_t size, const char *name) {
    const std::lock_guard<std::mutex> lock(state.generation_mutex);
    const uint32_t wanted_page = address / STANDARD_PAGE_SIZE;
    size += address % STANDARD_PAGE_SIZE;
    const uint32_t page_count = align(size, STANDARD_PAGE_SIZE) / STANDARD_PAGE_SIZE;
    const Address addr = alloc_inner(state, wanted_page, page_count, name, true);
    return addr ? address : 0;
}

Block alloc_block(MemState &mem, uint32_t size, const char *name, Address start_addr) {
    const Address address = alloc(mem, size, name, start_addr);
    return Block(address, [&mem](Address stack) {
        free(mem, stack);
    });
}

void free(MemState &state, Address address) {
    const std::lock_guard<std::mutex> lock(state.generation_mutex);
    const uint32_t page_num = address / STANDARD_PAGE_SIZE;
    assert(page_num >= 0);

    if (state.alloc_table == nullptr) {
        LOG_CRITICAL("Freeing unallocated alloc_table");
        return;
    }

    AllocMemPage &page = state.alloc_table[page_num];
    if (!page.allocated) {
        // continuing would free page.size stale pages in the bitmap, wiping ranges that may since have been re-allocated
        LOG_CRITICAL("Freeing unallocated page at addr 0x{:X} (stale size {} pages) — ignored", address, static_cast<uint32_t>(page.size));
        return;
    }
    page.allocated = 0;

    state.arena_pins.erase_pages(page_num, page.size);
    state.allocator.free(page_num, page.size);
    if (PAGE_NAME_TRACKING) {
        state.page_name_map.erase(page_num);
    }

    assert(!state.use_page_table || state.page_table[address / KiB(4)] == state.memory.get());
    const Address region_start = page_num * STANDARD_PAGE_SIZE;
    const Address region_end = region_start + page.size * STANDARD_PAGE_SIZE;

    {
        const uint64_t epoch = state.release_epoch.fetch_add(1) + 1;
        const uint64_t last_granule = (static_cast<uint64_t>(region_end) - 1) >> MemState::release_granule_shift;
        for (uint64_t granule = region_start >> MemState::release_granule_shift; granule <= last_granule && granule < state.release_stamp.size(); granule++)
            state.release_stamp[granule].store(epoch);
    }

    if (!state.preserve_freed_pages) {
        Address host_page = align_down(region_start, state.host_page_size);
        Address batch_start = 0;
        uint32_t batch_size = 0;

        while (host_page < region_end) {
            Address host_page_end = host_page + state.host_page_size;
            uint32_t first_guest = host_page / STANDARD_PAGE_SIZE;
            uint32_t last_guest = host_page_end / STANDARD_PAGE_SIZE;

            if (state.allocator.free_slot_count(first_guest, last_guest) == (last_guest - first_guest)) {
                if (batch_size == 0)
                    batch_start = host_page;
                batch_size += state.host_page_size;
            } else if (batch_size > 0) {
                uint8_t *memory = &state.memory[batch_start];
#ifdef _WIN32
                const BOOL ret = VirtualFree(memory, batch_size, MEM_DECOMMIT);
                LOG_CRITICAL_IF(!ret, "VirtualFree failed: {}", get_error_msg());
#else
                int ret = mprotect(memory, batch_size, PROT_NONE);
                LOG_CRITICAL_IF(ret == -1, "mprotect failed: {}", get_error_msg());
                ret = madvise(memory, batch_size, MADV_DONTNEED);
                LOG_CRITICAL_IF(ret == -1, "madvise failed: {}", get_error_msg());
#endif
                batch_size = 0;
            }
            host_page = host_page_end;
        }

        if (batch_size > 0) {
            uint8_t *memory = &state.memory[batch_start];
#ifdef _WIN32
            const BOOL ret = VirtualFree(memory, batch_size, MEM_DECOMMIT);
            LOG_CRITICAL_IF(!ret, "VirtualFree failed: {}", get_error_msg());
#else
            int ret = mprotect(memory, batch_size, PROT_NONE);
            LOG_CRITICAL_IF(ret == -1, "mprotect failed: {}", get_error_msg());
            ret = madvise(memory, batch_size, MADV_DONTNEED);
            LOG_CRITICAL_IF(ret == -1, "madvise failed: {}", get_error_msg());
#endif
        }
    }
}

uint64_t release_epoch_now(const MemState &state) {
    return state.release_epoch.load();
}

bool released_since(const MemState &state, Address begin, Address end, uint64_t epoch) {
    if (end <= begin)
        return false;
    const uint64_t last_granule = (static_cast<uint64_t>(end) - 1) >> MemState::release_granule_shift;
    for (uint64_t granule = begin >> MemState::release_granule_shift; granule <= last_granule && granule < state.release_stamp.size(); granule++) {
        if (state.release_stamp[granule].load() > epoch)
            return true;
    }
    return false;
}

uint32_t mem_available(MemState &state) {
    return state.allocator.free_slot_count(0, state.allocator.max_offset) * STANDARD_PAGE_SIZE;
}

const char *mem_name(Address address, MemState &state) {
    if (PAGE_NAME_TRACKING) {
        return state.page_name_map.find(address / STANDARD_PAGE_SIZE)->second.c_str();
    }
    return "";
}

void deinit_mem(MemState &state) {
    const std::lock_guard<std::mutex> gen_lock(state.generation_mutex);

    {
        const std::lock_guard<std::mutex> prot_lock(state.protect_mutex);
        state.protect_tree.clear();
        state.closed_pages.clear();
    }

    state.memory.reset();
    state.alloc_table.reset();
    state.allocator.reset();
    state.page_name_map.clear();
    state.page_table.reset();
    state.external_mapping.clear();
    state.use_page_table = false;
    state.host_page_size = 0;
}

#ifdef _WIN32

static LONG WINAPI exception_handler(PEXCEPTION_POINTERS pExp) noexcept {
    if (pExp->ExceptionRecord->ExceptionCode == EXCEPTION_BREAKPOINT && IsDebuggerPresent()) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    const auto ptr = reinterpret_cast<uint8_t *>(pExp->ExceptionRecord->ExceptionInformation[1]);
    const bool is_writing = pExp->ExceptionRecord->ExceptionInformation[0] == 1;
    const bool is_executing = pExp->ExceptionRecord->ExceptionInformation[0] == 8;

    if (pExp->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && !is_executing) {
        if (access_violation_handler(ptr, is_writing)) {
            return EXCEPTION_CONTINUE_EXECUTION;
        }
    }

    return EXCEPTION_CONTINUE_SEARCH;
}

static void register_access_violation_handler(const AccessViolationHandler &handler) {
    access_violation_handler = handler;
    if (!AddVectoredExceptionHandler(1, exception_handler)) {
        LOG_CRITICAL("Failed to register an exception handler");
    }
}

// the zero-copy mapping self-test is Android only (AHardwareBuffer)
bool probe_host_page_traps(uint8_t *page, size_t page_size, bool &read_trap, bool &write_trap) {
    (void)page;
    (void)page_size;
    read_trap = write_trap = false;
    return false;
}

#else

static thread_local sigjmp_buf t_fault_probe_jmp;
static thread_local volatile bool t_fault_probe_active = false;
static thread_local void *volatile t_fault_probe_addr = nullptr;

static uintptr_t extract_fault_pc(ucontext_t *context) {
#if defined(__aarch64__)
#if defined(__APPLE__)
    return static_cast<uintptr_t>(context->uc_mcontext->__ss.__pc);
#else
    return static_cast<uintptr_t>(context->uc_mcontext.pc);
#endif
#elif defined(__x86_64__)
#if defined(__APPLE__)
    return static_cast<uintptr_t>(context->uc_mcontext->__ss.__rip);
#else
    return static_cast<uintptr_t>(context->uc_mcontext.gregs[REG_RIP]);
#endif
#else
    (void)context;
    return 0;
#endif
}

static uintptr_t extract_fault_lr(ucontext_t *context) {
#if defined(__aarch64__)
#if defined(__APPLE__)
    return static_cast<uintptr_t>(context->uc_mcontext->__ss.__lr);
#else
    return static_cast<uintptr_t>(context->uc_mcontext.regs[30]);
#endif
#else
    (void)context;
    return 0;
#endif
}

struct FaultAccess {
    bool executing = false;
    bool writing = false;
};

static FaultAccess decode_fault_access(const ucontext_t *context) {
    FaultAccess access;
#ifdef __aarch64__
#ifdef __APPLE__
    const uint32_t esr = context->uc_mcontext->__es.__esr;
#else
    uint64_t esr = 0;
    bool have_esr = false;
    const _aarch64_ctx *ctx = reinterpret_cast<const _aarch64_ctx *>(context->uc_mcontext.__reserved);
    while (ctx->magic != 0) {
        if (ctx->magic == ESR_MAGIC) {
            esr = reinterpret_cast<const esr_context *>(ctx)->esr;
            have_esr = true;
            break;
        }
        ctx = reinterpret_cast<const _aarch64_ctx *>(reinterpret_cast<const uint8_t *>(ctx) + ctx->size);
    }
#endif
    // https://developer.arm.com/documentation/ddi0595/2021-03/AArch64-Registers/ESR-EL1--Exception-Syndrome-Register--EL1-
#ifdef __APPLE__
    constexpr bool have_esr = true;
#endif
    const uint32_t exception_class = have_esr ? (static_cast<uint32_t>(esr) >> 26) : 0;
    access.executing = have_esr && ((exception_class == 0b100000) || (exception_class == 0b100001));
    const bool is_data_abort = (exception_class == 0b100100) || (exception_class == 0b100101);
    access.writing = is_data_abort && (esr & (1 << 6));
#else
#ifdef __APPLE__
    const uint64_t err = context->uc_mcontext->__es.__err;
#else
    const uint64_t err = context->uc_mcontext.gregs[REG_ERR];
#endif
    access.executing = err & 0x10;
    access.writing = err & 0x2;
#endif
    return access;
}

static bool open_protected_guest_page(int sig, const siginfo_t *info, const ucontext_t *context) {
    if (sig == SIGABRT || sig == SIGILL)
        return false;
    const FaultAccess access = decode_fault_access(context);
    // no handler yet: the signal handlers were installed by a start-up probe before the guest memory exists
    return !access.executing && access_violation_handler
        && access_violation_handler(reinterpret_cast<uint8_t *>(info->si_addr), access.writing);
}

bool resolve_guest_access_fault(int sig, void *info, void *context) noexcept {
    // a bus error is not about protection (an unaligned exclusive access): signal_handler reports it
    if (sig != SIGSEGV || t_fault_probe_active)
        return false;
    return open_protected_guest_page(sig, static_cast<const siginfo_t *>(info), static_cast<const ucontext_t *>(context));
}

static void signal_handler(int sig, siginfo_t *info, void *uct) noexcept {
    auto context = static_cast<ucontext_t *>(uct);

    if (t_fault_probe_active) {
        t_fault_probe_addr = info->si_addr;
        siglongjmp(t_fault_probe_jmp, sig);
    }

    static thread_local int handler_depth = 0;
    if (handler_depth >= 1) {
        signal(sig, SIG_DFL);
        return;
    }
    handler_depth++;
    struct DepthGuard {
        int &depth;
        ~DepthGuard() { --depth; }
    } depth_guard{ handler_depth };

#if defined(__ANDROID__) && !defined(NDEBUG)
    if (sig == SIGBUS) {
        const uintptr_t pc = extract_fault_pc(context);
        const uintptr_t lr = extract_fault_lr(context);
        const char *pc_module = "?";
        uintptr_t pc_offset = 0;
        Dl_info dl_pc{};
        if (pc != 0 && dladdr(reinterpret_cast<void *>(pc), &dl_pc) != 0 && dl_pc.dli_fname != nullptr) {
            pc_module = dl_pc.dli_fname;
            pc_offset = pc - reinterpret_cast<uintptr_t>(dl_pc.dli_fbase);
        }
        LOG_CRITICAL("[SIGBUS] si_code {} at address 0x{:X} - pc 0x{:X} = {}+0x{:X} lr 0x{:X} - reported BEFORE recovery; if the log ends here, recovery re-faulted",
            info->si_code, reinterpret_cast<uintptr_t>(info->si_addr), pc, pc_module, pc_offset, lr);
        logging::flush();
    }
#endif

    if (open_protected_guest_page(sig, info, context))
        return;

#if ECV_ORACLE && defined(__ANDROID__) && defined(NDEBUG)
    // measuring builds have no core log: where it was, as offsets into the library for llvm-symbolizer
    {
        const auto report = [](const char *what, const uintptr_t address) {
            Dl_info module{};
            const bool known = dladdr(reinterpret_cast<void *>(address), &module) != 0 && module.dli_fname;
            const char *const name = known ? strrchr(module.dli_fname, '/') : nullptr;
            __android_log_print(ANDROID_LOG_FATAL, "ECVCRASH", "%s 0x%zx %s", what, static_cast<size_t>(known ? address - reinterpret_cast<uintptr_t>(module.dli_fbase) : address),
                name ? name + 1 : "?");
        };
        __android_log_print(ANDROID_LOG_FATAL, "ECVCRASH", "signal %d code %d address %p guest base %p", sig, info->si_code, info->si_addr,
            g_mem_state_for_crash ? static_cast<const void *>(g_mem_state_for_crash->memory.get()) : nullptr);
        report("pc", extract_fault_pc(context));
        report("lr", extract_fault_lr(context));
        int frames = 0;
        _Unwind_Backtrace([](struct _Unwind_Context *frame, void *) -> _Unwind_Reason_Code {
            thread_local int left = 32;
            if (left-- <= 0)
                return _URC_END_OF_STACK;
            const uintptr_t pc = _Unwind_GetIP(frame);
            Dl_info module{};
            const bool known = dladdr(reinterpret_cast<void *>(pc), &module) != 0 && module.dli_fname;
            const char *const name = known ? strrchr(module.dli_fname, '/') : nullptr;
            __android_log_print(ANDROID_LOG_FATAL, "ECVCRASH", "frame 0x%zx %s", static_cast<size_t>(known ? pc - reinterpret_cast<uintptr_t>(module.dli_fbase) : pc), name ? name + 1 : "?");
            return _URC_NO_REASON;
        },
            &frames);
    }
#endif
#ifndef NDEBUG
    // Genuine crash so record it in our log and flush as users can rarely logcat.
    uintptr_t crash_pc = 0;
#if defined(__aarch64__)
#if defined(__APPLE__)
    crash_pc = static_cast<uintptr_t>(context->uc_mcontext->__ss.__pc);
#else
    crash_pc = static_cast<uintptr_t>(context->uc_mcontext.pc);
#endif
#elif defined(__x86_64__)
#if defined(__APPLE__)
    crash_pc = static_cast<uintptr_t>(context->uc_mcontext->__ss.__rip);
#else
    crash_pc = static_cast<uintptr_t>(context->uc_mcontext.gregs[REG_RIP]);
#endif
#endif

    uintptr_t crash_lr = 0;
#if defined(__aarch64__) && !defined(__APPLE__)
    crash_lr = static_cast<uintptr_t>(context->uc_mcontext.regs[30]);
#elif defined(__aarch64__)
    crash_lr = static_cast<uintptr_t>(context->uc_mcontext->__ss.__lr);
#endif

    auto describe = [](uintptr_t addr) -> std::string {
        if (addr == 0)
            return "null";
        Dl_info info{};
        if (dladdr(reinterpret_cast<void *>(addr), &info) == 0 || info.dli_fname == nullptr)
            return fmt::format("0x{:X} (unmapped)", addr);
        const uintptr_t off = addr - reinterpret_cast<uintptr_t>(info.dli_fbase);
        if (info.dli_sname != nullptr)
            return fmt::format("0x{:X} = {}+0x{:X} ({})", addr, info.dli_fname, off, info.dli_sname);
        return fmt::format("0x{:X} = {}+0x{:X}", addr, info.dli_fname, off);
    };

    LOG_CRITICAL("[CRASH] fatal signal {} (si_code {}) at address 0x{:X} - pc {} - lr {} - flushing log and aborting",
        sig, info->si_code, reinterpret_cast<uintptr_t>(info->si_addr), describe(crash_pc), describe(crash_lr));
    {
        // a fault inside the guest window is a guest access (JIT code or HLE): name the guest address and the guest context
        const uintptr_t fault = reinterpret_cast<uintptr_t>(info->si_addr);
        const uintptr_t base = reinterpret_cast<uintptr_t>(g_mem_state_for_crash ? g_mem_state_for_crash->memory.get() : nullptr);
        if (base != 0 && fault >= base && fault < base + TOTAL_MEM_SIZE)
            LOG_CRITICAL("[CRASH] guest address 0x{:X}{}", fault - base, g_fault_context_provider ? g_fault_context_provider() : std::string());
    }
#if ECV_ORACLE
    ecv::oracle::hle::crash_dump();
#endif
#ifndef _WIN32
    {
        struct Bt {
            uintptr_t pcs[28];
            int n = 0;
        } bt;
        _Unwind_Backtrace([](struct _Unwind_Context *uctx, void *arg) -> _Unwind_Reason_Code {
            Bt *b = static_cast<Bt *>(arg);
            const uintptr_t pc = _Unwind_GetIP(uctx);
            if (pc && b->n < 28)
                b->pcs[b->n++] = pc;
            return b->n >= 28 ? _URC_END_OF_STACK : _URC_NO_REASON;
        },
            &bt);
        for (int i = 0; i < bt.n; i++)
            LOG_CRITICAL("[CRASH] frame #{:02}: {}", i, describe(bt.pcs[i]));
    }
#endif
    logging::flush();
#endif
    signal(sig, SIG_DFL);
    raise(sig);
    return;
}

static void install_signal_handlers() {
    struct sigaction sa;
    sa.sa_flags = SA_SIGINFO;
    sigemptyset(&sa.sa_mask);
    sa.sa_sigaction = signal_handler;
    if (sigaction(SIGSEGV, &sa, NULL) == -1) {
        LOG_CRITICAL("Failed to register an exception handler");
    }
    // SIGBUS: on macOS a PROT_NONE access raises it instead of SIGSEGV.
    // on Android an ARM64 atomic against non-cacheable memory raises it.
    // Handle it on both so it is logged and not silent.
    if (sigaction(SIGBUS, &sa, NULL) == -1) {
        LOG_CRITICAL("Failed to register an exception handler to SIGBUS");
    }
    if (sigaction(SIGABRT, &sa, NULL) == -1) {
        LOG_CRITICAL("Failed to register an exception handler to SIGABRT");
    }
    if (sigaction(SIGILL, &sa, NULL) == -1) {
        LOG_CRITICAL("Failed to register an exception handler to SIGILL");
    }
    if (sigaction(SIGTRAP, &sa, NULL) == -1) {
        LOG_CRITICAL("Failed to register an exception handler to SIGTRAP");
    }
}

// Once per process: dynarmic installs its own handler in front of this one with the first JIT and passes on what is not
// a fastmem access. Installing again for a later session (LoadExec, another game in the same process) would drop
// dynarmic's handler, and a guest access to a bad address would end the process instead of taking the JIT's callback.
// The fault probes below may come first, before the guest memory exists (renderer start-up self-test); the signal handler
// jumps back to a probe before it would look for an access violation handler.
static void ensure_signal_handlers() {
    static std::once_flag installed;
    std::call_once(installed, install_signal_handlers);
}

static void register_access_violation_handler(const AccessViolationHandler &handler) {
    access_violation_handler = handler;
    ensure_signal_handlers();
}

bool probe_host_page_traps(uint8_t *page, size_t page_size, bool &read_trap, bool &write_trap) {
    read_trap = write_trap = false;
    if (page == nullptr || page_size < 2 || (reinterpret_cast<uintptr_t>(page) % static_cast<uintptr_t>(sysconf(_SC_PAGESIZE))) != 0)
        return false;
    ensure_signal_handlers();
    volatile uint8_t *const bytes = page;
    volatile uint8_t *const read_at = bytes + page_size / 2;
    volatile uint8_t *const write_at = bytes + page_size / 2 + 1;
    const uint8_t original = *write_at;

    // read trap: a read of a PROT_NONE page faults at exactly that address (surface read traps, guarded pages)
    if (mprotect(page, page_size, PROT_NONE) != 0)
        return false;
    t_fault_probe_addr = nullptr;
    t_fault_probe_active = true;
    int faulted = sigsetjmp(t_fault_probe_jmp, 1);
    if (faulted == 0)
        (void)*read_at;
    t_fault_probe_active = false;
    read_trap = faulted != 0 && t_fault_probe_addr == static_cast<void *>(const_cast<uint8_t *>(read_at));

    // write trap: a write to a read-only page faults at that address and does not land (texture/surface/buffer write traps)
    if (mprotect(page, page_size, PROT_READ) != 0) {
        mprotect(page, page_size, PROT_READ | PROT_WRITE);
        return false;
    }
    const bool readable = *read_at == *read_at; // read-only still reads without a fault
    t_fault_probe_addr = nullptr;
    t_fault_probe_active = true;
    faulted = sigsetjmp(t_fault_probe_jmp, 1);
    if (faulted == 0)
        *write_at = static_cast<uint8_t>(original ^ 0x5A);
    t_fault_probe_active = false;
    const bool faulted_here = faulted != 0 && t_fault_probe_addr == static_cast<void *>(const_cast<uint8_t *>(write_at));
    if (mprotect(page, page_size, PROT_READ | PROT_WRITE) != 0)
        return false;
    write_trap = readable && faulted_here && *write_at == original;
    // unprotected again: the write lands
    *write_at = static_cast<uint8_t>(original ^ 0x5A);
    const bool writable = *write_at == static_cast<uint8_t>(original ^ 0x5A);
    *write_at = original;
    write_trap = write_trap && writable;
    return true;
}

bool test_arm64_atomics_on(void *ptr) {
#if defined(__ANDROID__) && defined(__aarch64__)
    ensure_signal_handlers();
    volatile uint32_t *word = static_cast<volatile uint32_t *>(ptr);
    t_fault_probe_active = true;
    const int faulted = sigsetjmp(t_fault_probe_jmp, 1);
    if (faulted == 0) {
        __atomic_fetch_add(const_cast<uint32_t *>(word), 0u, __ATOMIC_SEQ_CST);
        uint32_t value, status;
        asm volatile(
            "1: ldaxr %w0, [%2]\n"
            "   stlxr %w1, %w0, [%2]\n"
            "   cbnz  %w1, 1b\n"
            : "=&r"(value), "=&r"(status)
            : "r"(word)
            : "memory");
    }
    t_fault_probe_active = false;
    if (faulted != 0)
        LOG_ERROR("ARM64 atomic probe faulted with signal {} on mapping at {}", faulted, ptr);
    return faulted == 0;
#else
    (void)ptr;
    return true;
#endif
}

#endif
