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

#include <ngs/modules/atrac9.h>
#include <ngs/modules/envelope.h>
#include <ngs/param_lock.h>
#include <ngs/scheduler.h>
#include <ngs/state.h>
#include <ngs/system.h>

#include <kernel/state.h>
#include <kernel/thread/thread_state.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <util/log.h>
#include <util/vector_utils.h>

namespace ngs {

bool VoiceScheduler::deque_voice(Voice *voice) {
    const std::lock_guard<std::recursive_mutex> guard(mutex);

    return vector_utils::erase_first(queue, voice);
}

void VoiceScheduler::deque_insert(const MemState &mem, Voice *voice) {
    const std::lock_guard<std::recursive_mutex> guard(mutex);
    int32_t lowest_dest_pos = queue.size();

    // Check its dependencies position
    for (auto &patches : voice->patches) {
        for (const auto patch : patches) {
            if (!patch) {
                continue;
            }

            Voice *dest = patch.get(mem)->dest.get(mem);
            if (!dest) {
                continue;
            }
            const int32_t pos = get_position(dest);

            if (pos == -1) {
                continue;
            }

            lowest_dest_pos = std::min<int32_t>(lowest_dest_pos, pos);
        }
    }

    queue.insert(queue.begin() + lowest_dest_pos, voice);
}

bool VoiceScheduler::requeue_voice(const MemState &mem, Voice *voice) {
    if (!voice)
        return false;

    const std::lock_guard<std::recursive_mutex> guard(mutex);
    if (std::ranges::contains(queue, voice))
        return false;

    deque_insert(mem, voice);
    return true;
}

bool VoiceScheduler::play(const MemState &mem, Voice *voice) {
    if (voice->state != VOICE_STATE_AVAILABLE)
        return false;

    // Transition
    voice->transition(mem, VOICE_STATE_ACTIVE);

    for (size_t i = 0; i < voice->rack->modules.size(); i++)
        if (voice->rack->modules[i])
            voice->rack->modules[i]->on_key_on(mem, voice->datas[i]);

    // Should Enqueue
    if (!voice->is_paused)
        deque_insert(mem, voice);

    return true;
}

bool VoiceScheduler::pause(const MemState &mem, Voice *voice) {
    if (!voice->is_paused) {
        voice->is_paused = true;

        // Remove from the list
        if (voice->state == VOICE_STATE_ACTIVE || voice->state == VOICE_STATE_FINALIZING)
            deque_voice(voice);
        return true;
    }

    return false;
}

bool VoiceScheduler::resume(const MemState &mem, Voice *voice) {
    if (!voice->is_paused) {
        return false;
    }

    voice->is_paused = false;

    if (voice->state == VOICE_STATE_ACTIVE || voice->state == VOICE_STATE_FINALIZING)
        deque_insert(mem, voice);

    return true;
}

bool VoiceScheduler::stop(const MemState &mem, Voice *voice) {
    if (voice->state != VOICE_STATE_ACTIVE && voice->state != VOICE_STATE_FINALIZING)
        return false;

    voice->transition(mem, VOICE_STATE_AVAILABLE);
    if (!voice->is_paused)
        deque_voice(voice);

    voice->is_paused = false;

    return true;
}

bool VoiceScheduler::off(const MemState &mem, Voice *voice) {
    if (voice->state != VOICE_STATE_ACTIVE)
        return false;

    voice->transition(mem, VOICE_STATE_FINALIZING);

    return true;
}

namespace {
struct UpdateScratch {
    std::vector<ngs::Voice *> queue_copy;
    std::vector<ngs::Voice *> members;
    std::vector<ngs::Voice *> implicit_sources;
    std::vector<uint32_t> incoming_count;
    std::vector<uint8_t> has_outgoing;
    std::vector<std::pair<ngs::Voice *, uint32_t>> candidates;
    bool in_use = false;
};

struct UpdateScratchScope {
    UpdateScratch fallback;
    UpdateScratch &scratch;

    static UpdateScratch &acquire(UpdateScratch &fb) {
        thread_local UpdateScratch tls;
        if (!tls.in_use) {
            tls.in_use = true;
            return tls;
        }
        fb.in_use = true;
        return fb;
    }

    UpdateScratchScope()
        : scratch(acquire(fallback)) {}

    ~UpdateScratchScope() {
        scratch.queue_copy.clear();
        scratch.members.clear();
        scratch.implicit_sources.clear();
        scratch.incoming_count.clear();
        scratch.has_outgoing.clear();
        scratch.candidates.clear();
        scratch.in_use = false;
    }
};
} // namespace

void VoiceScheduler::update(KernelState &kern, const MemState &mem, const SceUID thread_id) {
    std::unique_lock<std::recursive_mutex> scheduler_lock(mutex);
    // sceNgsSystemLock held by another guest thread: wait until it is released
    // so parameter writes made under the lock are never observed half done.
    param_lock_wait_for_update(system_param_lock(this), scheduler_lock, condvar, thread_id, [] { guest_sched_release_for_block(); });
    update_thread_id = thread_id;
    is_updating = true;
    set_callback_kind(UpdateCallbackKind::None);
    set_abort_update_after_callback(false);

    UpdateScratchScope scratch_scope;
    UpdateScratch &scratch = scratch_scope.scratch;

    // make a copy of the queue, this way we have no issue if it is modified in a callback
    auto &queue_copy = scratch.queue_copy;
    queue_copy = queue;

    // Do a first routine to clear inputs from previous update session
    for (ngs::Voice *voice : queue_copy) {
        voice->inputs.reset_inputs();
    }

    // the voices of this update sorted by address: membership tests and per-voice counters by binary search (the old code scanned the
    // queue per patch and built hash maps every update)
    auto &members = scratch.members;
    members = queue_copy;
    std::ranges::sort(members);
    members.erase(std::unique(members.begin(), members.end()), members.end());
    const auto member_index = [&members](const ngs::Voice *voice) -> size_t {
        const auto it = std::ranges::lower_bound(members, voice);
        return (it != members.end() && *it == voice) ? static_cast<size_t>(it - members.begin()) : members.size();
    };

    ngs::Voice *implicit_master = nullptr;
    if (use_implicit_master_routing) {
        ngs::Voice *master = nullptr;
        bool several_masters = false;
        for (ngs::Voice *voice : queue_copy) {
            if (voice->rack->vdef && voice->rack->vdef->type == BussType::BUSS_MASTER) {
                if (master)
                    several_masters = true;
                master = voice;
            }
        }

        if (master && !several_masters) {
            bool master_has_explicit_source = false;
            for (ngs::Voice *voice : queue_copy) {
                if (voice == master)
                    continue;
                for (const auto &patches : voice->patches) {
                    for (const auto &patch_ptr : patches) {
                        if (!patch_ptr)
                            continue;
                        const Patch *patch = patch_ptr.get(mem);
                        if (patch && patch->is_active() && patch->dest.get(mem) == master)
                            master_has_explicit_source = true;
                    }
                }
            }

            if (!master_has_explicit_source)
                implicit_master = master;
        }
    }

    // Games mute voices by disconnecting them so only fed dead-end submixes fall back to the master
    auto &implicit_sources = scratch.implicit_sources;
    implicit_sources.clear();
    if (implicit_master) {
        // per member voice (index in `members`): patches that end at it, and whether it feeds anything audible
        auto &incoming_count = scratch.incoming_count;
        auto &has_outgoing = scratch.has_outgoing;
        incoming_count.assign(members.size(), 0);
        has_outgoing.assign(members.size(), 0);

        for (ngs::Voice *voice : queue_copy) {
            const size_t voice_index = member_index(voice);
            for (const auto &patches : voice->patches) {
                for (const auto &patch_ptr : patches) {
                    if (!patch_ptr)
                        continue;
                    const Patch *patch = patch_ptr.get(mem);
                    if (!patch || !patch->is_active())
                        continue;
                    ngs::Voice *dest = patch->dest.get(mem);
                    if (!dest)
                        continue;

                    // an all-zero volume matrix carries nothing, so it does not count as "routed"
                    const bool carries_audio = patch->volume_matrix[0][0] != 0.0f
                        || patch->volume_matrix[0][1] != 0.0f
                        || patch->volume_matrix[1][0] != 0.0f
                        || patch->volume_matrix[1][1] != 0.0f;
                    if (carries_audio)
                        has_outgoing[voice_index] = 1;

                    // only the counts of voices of this update are ever read
                    const size_t dest_index = member_index(dest);
                    if (dest_index < members.size())
                        incoming_count[dest_index]++;
                }
            }
        }

        auto &candidates = scratch.candidates;
        candidates.clear();
        for (ngs::Voice *voice : queue_copy) {
            const size_t voice_index = member_index(voice);
            if (voice == implicit_master || has_outgoing[voice_index])
                continue;
            if (incoming_count[voice_index] == 0)
                continue;
            candidates.emplace_back(voice, incoming_count[voice_index]);
        }

        std::ranges::stable_sort(candidates, [](const auto &a, const auto &b) { return a.second > b.second; });

        constexpr size_t sanity_cap = 8;
        if (candidates.size() > sanity_cap)
            candidates.resize(sanity_cap);
        for (const auto &candidate : candidates)
            implicit_sources.push_back(candidate.first);
    }

    if (implicit_master) {
        // the master must run after the voices that implicitly feed it
        if (vector_utils::erase_first(queue_copy, implicit_master))
            queue_copy.push_back(implicit_master);
    }

    for (ngs::Voice *voice : queue_copy) {
        // Modify the state, in peace....
        std::unique_lock<std::mutex> voice_lock(*voice->voice_mutex);
        // A prior voice's guest callback may have paused or stopped this voice
        // after queue_copy was taken. Respect the current state before processing.
        if (voice->is_paused || (voice->state != VOICE_STATE_ACTIVE && voice->state != VOICE_STATE_FINALIZING))
            continue;
        memset(voice->products, 0, sizeof(voice->products));

        bool finished = false;
        bool finish_without_release = false;
        uint32_t finished_module = 0;

        if (voice->state == VOICE_STATE_FINALIZING) {
            bool has_release_envelope = false;
            for (size_t i = 0; i < voice->rack->modules.size(); ++i) {
                const auto &module = voice->rack->modules[i];
                if (!module || module->module_id() != 0x5CE3)
                    continue;
                auto &data = voice->datas[i];
                if (data.is_bypassed || data.needs_reinit)
                    continue;
                const auto *params = data.get_parameters<SceNgsEnvelopeParams>(mem);
                has_release_envelope |= params && params->desc.id == SCE_NGS_ENVELOPE_PARAMS_STRUCT_ID
                    && params->uNumPoints != 0;
            }
            // A looping source cannot finish itself after key-off. Without an
            // effective envelope, complete on the updater before decoding any
            // more audio, retaining the deferred guest callback boundary.
            if (!has_release_envelope) {
                finished = true;
                finish_without_release = true;
                for (const auto &module : voice->rack->modules) {
                    if (module) {
                        finished_module = module->module_id();
                        break;
                    }
                }
            }
        }

        for (size_t i = 0; !finish_without_release && i < voice->rack->modules.size(); i++) {
            if (voice->rack->modules[i]) {
                // Voices rebuilt by a save-state load stay silent until the game
                // re-creates their module state; running them would decode from
                // inconsistent host state.
                if (voice->datas[i].needs_reinit)
                    continue;
                bool module_finished = false;
                {
                    CallbackContextScope callback_context(*this, UpdateCallbackKind::ModuleProcess);
                    module_finished = voice->rack->modules[i]->process(kern, mem, thread_id, voice->datas[i], scheduler_lock, voice_lock);
                    if (abort_update_after_callback())
                        scheduler_lock.lock();
                }
                if (abort_update_after_callback())
                    break;
                if (module_finished) {
                    finished = true;
                    finished_module = voice->rack->modules[i]->module_id();
                }
            }
        }
        if (abort_update_after_callback()) {
            // A module callback released a Rack. The module process returned
            // without touching its destroyed Voice/ModuleData; detach the
            // unlocked voice lock and stop before examining any queue copies.
            consume_update_abort_after_callback();
            voice_lock.release();
            break;
        }
        if (finished) {
            voice->is_keyed_off = true;
            voice->transition(mem, VOICE_STATE_FINALIZING);
            voice->is_keyed_off = false;
            stop(mem, voice);
            if (voice->finished_callback) {
                CallbackContextScope callback_context(*this, UpdateCallbackKind::VoiceFinished);
                voice_lock.unlock();
                scheduler_lock.unlock();
                voice->invoke_callback(kern, mem, thread_id, voice->finished_callback, voice->finished_callback_user_data, finished_module);
                scheduler_lock.lock();
                if (consume_update_abort_after_callback()) {
                    // The callback may have synchronously released this Rack.
                    // Detach the now-unlocked unique_lock without touching its
                    // destroyed mutex, and stop before routing or using any
                    // pointers retained by queue_copy/implicit_sources.
                    voice_lock.release();
                    break;
                }
                voice_lock.lock();
            }
        }

        const bool can_route_to_master = implicit_master && std::ranges::contains(implicit_sources, voice);

        for (size_t i = 0; i < voice->rack->vdef->output_count; i++) {
            if (voice->products[i].data) {
                const bool delivered = deliver_data_sorted(mem, members, voice, static_cast<uint8_t>(i), voice->products[i]);

                if (!delivered && can_route_to_master && i == 0)
                    deliver_data_to_master(mem, implicit_master, voice, voice->products[i]);
            }
        }

        voice->frame_count++;
    }

    while (!operations_pending.empty()) {
        const OperationPending op = operations_pending.front();
        operations_pending.pop();

        switch (op.type) {
        case PendingType::ReleaseRack:
            {
            const Address released_handle = Ptr<void>(op.release_data.rack, mem).address();
            const Address release_callback = op.release_data.callback;
            const Ptr<void> release_user_data = op.release_data.state->rack_user_data(released_handle);
            release_rack(*op.release_data.state, mem, op.system, op.release_data.rack);
            // run callback (we know it is defined)
            CallbackContextScope callback_context(*this, UpdateCallbackKind::RackReleaseCompletion);
            invoke_rack_release_callback(kern, mem, thread_id, release_callback, released_handle, release_user_data);
            break;
            }
        }
    }

    update_thread_id = 0;
    is_updating = false;
    set_callback_kind(UpdateCallbackKind::None);
    set_abort_update_after_callback(false);
    condvar.notify_all();
}

int32_t VoiceScheduler::get_position(Voice *v) {
    // we assume the scheduler lock is being held when calling this function
    return vector_utils::find_index(queue, v);
}

bool VoiceScheduler::resort_to_respect_dependencies(const MemState &mem, Voice *source) {
    // this function is called by patch, which already acquired the scheduler mutex

    // Get my position
    int32_t position = get_position(source);

    if (position == -1) {
        return false;
    }

    // Check all dependencies, could be optimized- @sunho suggested dfs topological sort
    for (size_t i = 0; i < source->patches.size(); i++) {
        for (const auto &patch : source->patches[i]) {
            if (!patch || !patch.get(mem)->is_active()) {
                continue;
            }

            Voice *dest = patch.get(mem)->dest.get(mem);
            if (!dest) {
                continue;
            }
            const int32_t dest_pos = get_position(dest);

            if (dest_pos == -1) {
                // Maybe not scheduled yet. Continue
                continue;
            }

            if (dest_pos < position) {
                // Switch to the end. Resort dependencies for this one that just got sorted too.
                std::rotate(queue.begin() + dest_pos, queue.begin() + dest_pos + 1, queue.end());
                resort_to_respect_dependencies(mem, dest);
                position = get_position(source);
            }
        }
    }

    return true;
}

Ptr<Patch> VoiceScheduler::patch(const MemState &mem, SceNgsPatchSetupInfo *info) {
    const std::lock_guard<std::recursive_mutex> guard(mutex);
    // First, check if these two voices are scheduled yet
    Voice *source = info->source.get(mem);
    Voice *dest = info->dest.get(mem);

    Ptr<Patch> patch = source->patch(mem, info->source_output_index, info->source_output_subindex, info->dest_input_index, info->source, info->dest);

    if (!patch) {
        return patch;
    }

    const int32_t source_pos = get_position(source);
    const int32_t dest_pos = get_position(dest);

    if (source_pos == -1 || dest_pos == -1) {
        // Later
        return patch;
    }

    resort_to_respect_dependencies(mem, source);
    return patch;
}
} // namespace ngs
