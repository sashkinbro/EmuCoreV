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

#include <cpu/functions.h>
#include <kernel/state.h>

#include <ngs/dsp/mix.h>
#include <ngs/firmware_presets.h>
#include <ngs/modules/atrac9.h>
#include <ngs/modules/compressor.h>
#include <ngs/modules/envelope.h>
#include <ngs/modules/logical_state_io.h>
#include <ngs/modules/player.h>
#include <ngs/param_lock.h>
#include <ngs/state.h>
#include <ngs/system.h>
#include <ngs/update_admission.h>
#include <util/lock_and_find.h>
#include <util/log.h>

#include <util/vector_utils.h>

#include <cstring>
#include <limits>

namespace ngs {
namespace {
std::string rack_vector_mismatch_details(const RackVectorIntegrity &integrity, const Rack *rack) {
    // Both supported Android libc++ and host libstdc++ store vector begin,
    // end, and capacity as three pointer-sized words. Read only the object's
    // bytes here; never ask the potentially corrupted vector to compute size
    // or dereference its backing storage.
    if constexpr (sizeof(std::vector<Ptr<Voice>>) == 3 * sizeof(uintptr_t)) {
        std::array<uintptr_t, 3> actual{};
        std::array<uintptr_t, 3> expected{};
        std::memcpy(actual.data(), &rack->voices, sizeof(rack->voices));
        std::memcpy(expected.data(), integrity.vector_object.data(), sizeof(rack->voices));
        return "NGS snapshot rejected corrupted rack voices vector at " + std::to_string(integrity.address)
            + " buffer_size=" + std::to_string(integrity.buffer_size)
            + " current_begin=" + std::to_string(actual[0])
            + " current_end=" + std::to_string(actual[1])
            + " current_capacity=" + std::to_string(actual[2])
            + " expected_begin=" + std::to_string(expected[0])
            + " expected_end=" + std::to_string(expected[1])
            + " expected_capacity=" + std::to_string(expected[2])
            + " expected_count=" + std::to_string(integrity.voice_count)
            + " expected_capacity_count=" + std::to_string(integrity.voice_capacity)
            + " rack_object_reservation=" + std::to_string(integrity.rack_object_reservation)
            + " voice_vector_offset=" + std::to_string(integrity.voice_vector_offset)
            + " allocated_bytes=" + std::to_string(integrity.allocated_bytes)
            + " allocation_high_water=" + std::to_string(integrity.allocation_high_water);
    } else {
        return "NGS snapshot rejected corrupted rack voices vector at " + std::to_string(integrity.address)
            + " buffer_size=" + std::to_string(integrity.buffer_size)
            + " vector-object-bytes-differ expected_begin=" + std::to_string(integrity.voice_data)
            + " expected_count=" + std::to_string(integrity.voice_count)
            + " expected_capacity_count=" + std::to_string(integrity.voice_capacity)
            + " rack_object_reservation=" + std::to_string(integrity.rack_object_reservation)
            + " voice_vector_offset=" + std::to_string(integrity.voice_vector_offset)
            + " allocated_bytes=" + std::to_string(integrity.allocated_bytes)
            + " allocation_high_water=" + std::to_string(integrity.allocation_high_water);
    }
}

} // namespace

Rack::Rack(System *mama, const Ptr<void> memspace, const uint32_t memspace_size)
    : MempoolObject(memspace, memspace_size)
    , system(mama) {}

System::System(const Ptr<void> memspace, const uint32_t memspace_size)
    : MempoolObject(memspace, memspace_size)
    , max_voices(0)
    , granularity(0)
    , sample_rate(0) {}

bool Patch::is_active() const {
    return output_sub_index != -1;
}

void VoiceInputManager::init(const uint32_t granularity, const uint16_t total_input) {
    inputs.resize(std::max<uint16_t>(1, total_input));

    for (auto &input : inputs) {
        // Stereo float samples, interleaved.
        input.pcm.resize(granularity * 8);
    }

    reset_inputs();
}

void VoiceInputManager::reset_inputs() {
    for (auto &input : inputs) {
        // Source voices often never touch their input. Writes through data() or
        // an aliased product can only affect a port marked as accessed.
        if (input.accessed) {
            std::fill(input.pcm.begin(), input.pcm.end(), 0);
            input.accessed = false;
        }
    }
}

int32_t VoiceInputManager::receive(const MemState &mem, ngs::Patch *patch, const VoiceProduct &product) {
    Voice *source = patch->source.get(mem);
    Voice *dest = patch->dest.get(mem);
    if (!source || !dest) {
        return -1;
    }

    uint8_t *input = data(patch->dest_index);

    if (!input) {
        return -1;
    }

    float *dest_buffer = reinterpret_cast<float *>(input);
    const float *data_to_mix_in = reinterpret_cast<const float *>(product.data);

    float volume_matrix[2][2];
    memcpy(volume_matrix, patch->volume_matrix, sizeof(volume_matrix));

    // we always use stereo internally, so make sure not to add too many channels
    if (source->rack->channels_per_voice == 1) {
        volume_matrix[1][0] = 0.0f;
        volume_matrix[1][1] = 0.0f;
    }

    if (dest->rack->channels_per_voice == 1) {
        volume_matrix[0][1] = 0.0f;
        volume_matrix[1][1] = 0.0f;
    }

    // Try mixing, also with the use of this volume matrix
    // Dest is our voice to receive this data.
    dsp::accumulate_matrix(dest_buffer, data_to_mix_in, volume_matrix, static_cast<uint32_t>(std::max(dest->rack->system->granularity, 0)));

    return 0;
}

ModuleData::ModuleData()
    : callback(0)
    , user_data(0)
    , is_bypassed(false)
    , flags(0) {
}

SceNgsBufferInfo *ModuleData::lock_params(const MemState &mem) {
    const std::lock_guard<std::mutex> guard(*parent->voice_mutex);

    // Save a copy of previous set of data
    if (flags & PARAMS_LOCK) {
        return nullptr;
    }

    const uint8_t *current_data = info.data.cast<const uint8_t>().get(mem);
    last_info.resize(info.size);
    memcpy(last_info.data(), current_data, info.size);

    flags |= PARAMS_LOCK;

    return &info;
}

bool ModuleData::unlock_params(const MemState &mem) {
    const std::lock_guard<std::mutex> guard(*parent->voice_mutex);

    parent->rack->modules[index]->on_param_change(mem, *this);

    if (flags & PARAMS_LOCK) {
        flags &= ~PARAMS_LOCK;
        return true;
    }

    return false;
}

bool ModuleData::invoke_callback(KernelState &kernel, const MemState &mem, const SceUID thread_id, const uint32_t reason1,
    const uint32_t reason2, Address reason_ptr) {
    VoiceScheduler *const scheduler = &parent->rack->system->voice_scheduler;
    parent->invoke_callback(kernel, mem, thread_id, callback, user_data, parent->rack->modules[index]->module_id(),
        reason1, reason2, reason_ptr);
    // The guest callback may synchronously release this Rack, destroying this
    // ModuleData and its parent Voice. Read only scheduler-owned state after it.
    return scheduler->abort_update_after_callback();
}

void Voice::init(Rack *mama) {
    rack = mama;
    state = VoiceState::VOICE_STATE_AVAILABLE;
    is_pending = false;
    is_paused = false;
    is_keyed_off = false;

    datas.resize(mama->modules.size());

    for (uint32_t i = 0; i < MAX_OUTPUT_PORT; i++)
        patches[i].resize(mama->patches_per_output);

    uint16_t input_count = 0;
    if (size_inputs_by_input_mixer_count) {
        for (const auto &module : mama->modules) {
            if (module && module->module_id() == input_mixer_module_id)
                input_count++;
        }
    }
    inputs.init(rack->system->granularity, std::max<uint16_t>(1, input_count));
    voice_mutex = std::make_unique<std::mutex>();
}

Ptr<Patch> Voice::patch(const MemState &mem, const int32_t index, int32_t subindex, int32_t dest_index, Ptr<Voice> source, Ptr<Voice> dest) {
    const std::lock_guard<std::mutex> guard(*voice_mutex);

    if (index >= MAX_OUTPUT_PORT) {
        // We don't have enough port for you!
        return {};
    }

    // Look if another patch has already been there
    if (subindex == -1) {
        for (int32_t i = 0; i < patches[index].size(); i++) {
            if (!patches[index][i] || (patches[index])[i].get(mem)->output_sub_index == -1) {
                subindex = i;
                break;
            }
        }
    }

    if (subindex >= patches[index].size()) {
        return {};
    }

    if (patches[index][subindex] && patches[index][subindex].get(mem)->output_sub_index != -1) {
        // You just hit an occupied subindex! You won't get to eat, stay in detention.
        return {};
    }

    if (!patches[index][subindex]) {
        // Create the patch incase it's not yet existed
        patches[index][subindex] = rack->alloc_and_init<Patch>(mem);
    }

    Patch *patch = patches[index][subindex].get(mem);

    patch->output_sub_index = subindex;
    patch->output_index = index;
    patch->dest_index = dest_index;
    patch->dest = dest;
    patch->source = source;

    // Initialize the matrix
    memset(patch->volume_matrix, 0, sizeof(patch->volume_matrix));
    if (default_patch_volume_is_unity) {
        patch->volume_matrix[0][0] = 1.0f;
        patch->volume_matrix[1][1] = 1.0f;
    }

    return patches[index][subindex];
}

bool Voice::remove_patch(const MemState &mem, const Ptr<Patch> patch) {
    if (!patch || !voice_mutex) {
        return false;
    }
    const std::lock_guard<std::mutex> guard(*voice_mutex);
    bool found = false;
    for (auto &patches_1 : patches) {
        if (std::ranges::contains(patches_1, patch)) {
            found = true;
            break;
        }
    }
    if (!found)
        return false;

    // Try to unroute. Free the destination index
    patch.get(mem)->output_sub_index = -1;

    return true;
}

ModuleData *Voice::module_storage(const uint32_t index) {
    if (index >= datas.size()) {
        return nullptr;
    }

    return &datas[index];
}

void Voice::transition(const MemState &mem, const VoiceState new_state) {
    const VoiceState old = state;
    state = new_state;

    for (size_t i = 0; i < datas.size(); i++) {
        rack->modules[i]->on_state_change(mem, datas[i], old);
    }
}

bool Voice::parse_params(const MemState &mem, const SceNgsModuleParamHeader *header) {
    ModuleData *storage = module_storage(header->module_id);

    if (!storage)
        return false;

    if (storage->flags & ModuleData::PARAMS_LOCK)
        return false;

    const auto *descr = reinterpret_cast<const SceNgsParamsDescriptor *>(header + 1);
    if (descr->size > storage->info.size)
        return false;

    memcpy(storage->info.data.get(mem), descr, descr->size);

    return true;
}

SceInt32 Voice::parse_params_block(const MemState &mem, const SceNgsModuleParamHeader *header, const SceUInt32 size) {
    const SceUInt8 *data = reinterpret_cast<const SceUInt8 *>(header);
    const SceUInt8 *data_end = data + size;

    SceInt32 num_error = 0;

    // after first loop, check if other module exist
    while (data < data_end) {
        if (!parse_params(mem, header))
            num_error++;

        // increment by the size of the header alone + the descriptor size
        data += sizeof(SceNgsModuleParamHeader) + reinterpret_cast<const SceNgsParamsDescriptor *>(header + 1)->size;

        // set new header for next module
        header = reinterpret_cast<const SceNgsModuleParamHeader *>(data);
    }

    return num_error;
}

void Voice::reset_to_firmware_default_params(const MemState &mem) {
    for (size_t i = 0; i < datas.size(); i++) {
        ModuleData &data = datas[i];
        data.is_bypassed = false;
        if (i >= rack->modules.size() || !rack->modules[i] || (data.flags & ModuleData::PARAMS_LOCK))
            continue;
        const FirmwarePreset *preset = firmware_default_module_preset(rack->modules[i]->module_id());
        if (!preset || !data.info.data || preset->size > data.info.size)
            continue;
        memcpy(data.info.data.get(mem), preset->data, preset->size);
    }
}

void Voice::apply_firmware_default_voice_preset() {
    if (!rack || !rack->vdef)
        return;
    const FirmwareVoicePreset *preset = firmware_default_voice_preset(rack->vdef->type);
    if (!preset)
        return;
    for (uint32_t i = 0; i < preset->bypassed_count; i++) {
        if (preset->bypassed_modules[i] < datas.size())
            datas[preset->bypassed_modules[i]].is_bypassed = true;
    }
}

bool Voice::set_preset(const MemState &mem, const SceNgsVoicePreset *preset) {
    // we ignore the name for now
    const uint8_t *data_origin = reinterpret_cast<const uint8_t *>(preset);

    if (preset->preset_data_offset) {
        const auto *preset_data = reinterpret_cast<const SceNgsModuleParamHeader *>(data_origin + preset->preset_data_offset);
        auto nb_errors = parse_params_block(mem, preset_data, preset->preset_data_size);
        if (nb_errors > 0)
            return false;
    }

    if (preset->bypass_flags_offset) {
        const auto *bypass_flags = reinterpret_cast<const SceUInt32 *>(data_origin + preset->bypass_flags_offset);
        // should we disable bypass on all modules first?
        for (SceUInt32 i = 0; i < preset->bypass_flags_nb; i++) {
            ModuleData *module_data = module_storage(*bypass_flags);
            if (!module_data)
                return false;
            module_data->is_bypassed = true;

            bypass_flags++;
        }
    }

    return true;
}

bool Voice::invoke_callback(KernelState &kernel, const MemState &mem, const SceUID thread_id, Ptr<void> callback, Ptr<void> user_data,
    const uint32_t module_id, const uint32_t reason1, const uint32_t reason2, Address reason_ptr) {
    if (!callback) {
        return false;
    }

    VoiceScheduler *const scheduler = &rack->system->voice_scheduler;
    const ThreadStatePtr thread = kernel.get_thread(thread_id);
    const Address callback_info_addr = stack_alloc(*thread->cpu, sizeof(SceNgsCallbackInfo));

    SceNgsCallbackInfo *info = Ptr<SceNgsCallbackInfo>(callback_info_addr).get(mem);
    info->rack_handle = Ptr<void>(rack, mem);
    info->voice_handle = Ptr<void>(this, mem);
    info->module_id = module_id;
    info->callback_reason = reason1;
    info->callback_reason_2 = reason2;
    info->callback_ptr = Ptr<void>(reason_ptr);
    info->userdata = user_data;

    thread->run_callback(callback.address(), { callback_info_addr });
    stack_free(*thread->cpu, sizeof(SceNgsCallbackInfo));
    return scheduler->abort_update_after_callback();
}

void invoke_rack_release_callback(KernelState &kernel, const MemState &mem, const SceUID thread_id,
    Address callback, Address rack_handle, Ptr<void> user_data) {
    if (!callback)
        return;
    const ThreadStatePtr thread = kernel.get_thread(thread_id);
    if (!thread)
        return;

    const Address callback_info_addr = stack_alloc(*thread->cpu, sizeof(SceNgsCallbackInfo));
    SceNgsCallbackInfo *info = Ptr<SceNgsCallbackInfo>(callback_info_addr).get(mem);
    init_rack_release_callback_info(*info, rack_handle, user_data);
    thread->run_callback(callback, { callback_info_addr });
    stack_free(*thread->cpu, sizeof(SceNgsCallbackInfo));
}

uint32_t System::get_required_memspace_size(SceNgsSystemInitParams *parameters) {
    return sizeof(System);
}

uint32_t Rack::get_required_memspace_size(MemState &mem, SceNgsRackDescription *description) {
    uint32_t buffer_size = 0;
    if (description->definition)
        // multiply by 2 because there are 2 copies of each buffer
        buffer_size = 2 * get_voice_definition_size(description->definition.get(mem));

    return sizeof(ngs::Rack) + description->voice_count * (sizeof(ngs::Voice) + buffer_size + description->patches_per_output * description->definition.get(mem)->output_count * sizeof(ngs::Patch));
}

bool init(State &ngs, MemState &mem) {
    voice_definition_init(ngs, mem);

    return true;
}

void deinit(State &ngs, MemState &mem) {
    while (!ngs.systems.empty()) {
        release_system(ngs, mem, ngs.systems.back());
    }

    Atrac9Module::free_swr_contexts();
    // No guest thread is left; a lock held when the session stopped must not
    // block the next process's systems at the same host addresses (B151).
    if (const auto held = system_param_lock_clear_all())
        LOG_WARN("Session teardown: {} NGS system lock(s) still held; cleared", held);
    // The update admission is process-wide (a function-local static); its counts belong to the
    // guest threads that are gone now.
    if (const auto leaked = system_update_admission().reset_for_new_process())
        LOG_WARN("Session teardown: {} NGS update/wait lease(s) never returned; cleared", leaked);

    ngs.system_infos.clear();
    {
        const std::lock_guard lock(ngs.rack_infos_mutex);
        ngs.rack_infos.clear();
        ngs.rack_vector_integrity.clear();
    }
    ngs.definitions = Ptr<VoiceDefinition>(0);
}

bool capture_state(State &ngs, const MemState &mem, Ptr<VoiceDefinition> &out_definitions, std::vector<SystemInitInfo> &out_system_infos, std::vector<RackInitInfo> &out_rack_infos, std::string *error) {
    if (error)
        error->clear();
    const auto reject_invalid_pointer = [error](const char *object, Address address, Address owner, size_t index) {
        const std::string message = "NGS snapshot rejected invalid " + std::string(object) + " pointer "
            + std::to_string(address) + " (owner " + std::to_string(owner) + ", slot " + std::to_string(index) + ")";
        LOG_ERROR("{}", message);
        if (error)
            *error = message;
        return false;
    };
    // A guest callback can park the updater with these locks released. Blocking
    // here after stopping the guest world would deadlock that callback. Retain
    // all scheduler locks only if each updater is already between ticks.
    std::vector<std::unique_lock<std::recursive_mutex>> locks;
    locks.reserve(ngs.systems.size());
    for (System *system : ngs.systems) {
        if (!system)
            return false;
        locks.emplace_back(system->voice_scheduler.mutex, std::try_to_lock);
        if (!locks.back().owns_lock() || system->voice_scheduler.is_updating
            || !system->voice_scheduler.operations_pending.empty())
            return false;
    }
    const Ptr<VoiceDefinition> definitions = ngs.definitions;
    std::vector<SystemInitInfo> system_infos = ngs.system_infos;
    std::vector<RackInitInfo> rack_infos;
    std::vector<RackVectorIntegrity> rack_vector_integrity;
    {
        const std::lock_guard lock(ngs.rack_infos_mutex);
        rack_infos = ngs.rack_infos;
        rack_vector_integrity = ngs.rack_vector_integrity;
    }
    const auto check_rack_vector = [&rack_vector_integrity, error](Rack *rack, Address address) {
        const auto integrity = std::find_if(rack_vector_integrity.begin(), rack_vector_integrity.end(), [address](const RackVectorIntegrity &entry) {
            return entry.address == address;
        });
        if (integrity == rack_vector_integrity.end() || integrity->object != rack) {
            const std::string message = "NGS snapshot found unregistered rack object at " + std::to_string(address);
            LOG_ERROR("{} (object={:x})", message, reinterpret_cast<uintptr_t>(rack));
            if (error)
                *error = message;
            return false;
        }
        if (!integrity->matches(rack, rack->voices)) {
            const std::string message = rack_vector_mismatch_details(*integrity, rack);
            LOG_CRITICAL("{}", message);
            if (error)
                *error = message;
            return false;
        }
        return true;
    };
    for (SystemInitInfo &info : system_infos)
        info.queued_voices.clear();

    // Active voices of each scheduler, as (rack, voice) indices.
    for (SystemInitInfo &info : system_infos) {
        const Ptr<System> system_ptr(info.address);
        if (system_ptr && !system_ptr.valid(mem))
            return reject_invalid_pointer("system", system_ptr.address(), 0, 0);
        System *system = system_ptr.get(mem);
        if (!system)
            continue;
        for (Voice *voice : system->voice_scheduler.queue) {
            for (size_t r = 0; r < system->racks.size(); r++) {
                Rack *rack = system->racks[r];
                if (!rack)
                    continue;
                if (!check_rack_vector(rack, Ptr<void>(rack, mem).address()))
                    return false;
                bool found = false;
                for (size_t v = 0; v < rack->voices.size(); v++) {
                    const Ptr<Voice> &voice_ptr = rack->voices[v];
                    if (!voice_ptr)
                        continue;
                    if (!voice_ptr.valid(mem))
                        return reject_invalid_pointer("voice", voice_ptr.address(), Ptr<void>(rack, mem).address(), v);
                    if (voice_ptr.get(mem) == voice) {
                        info.queued_voices.emplace_back(static_cast<uint32_t>(r), static_cast<uint32_t>(v));
                        found = true;
                        break;
                    }
                }
                if (found)
                    break;
            }
        }
    }

    for (RackInitInfo &info : rack_infos) {
        const Ptr<Rack> rack_ptr = info.info.data.cast<Rack>();
        if (rack_ptr && !rack_ptr.valid(mem))
            return reject_invalid_pointer("rack", rack_ptr.address(), info.system_address, 0);
        Rack *rack = rack_ptr.get(mem);
        if (!rack)
            continue;
        if (!check_rack_vector(rack, info.address))
            return false;
        info.blocks = rack->allocator.blocks;
        info.voices.resize(rack->voices.size());
        for (size_t v = 0; v < rack->voices.size(); v++) {
            const Ptr<Voice> &voice_ptr = rack->voices[v];
            if (!voice_ptr)
                continue;
            if (!voice_ptr.valid(mem))
                return reject_invalid_pointer("voice", voice_ptr.address(), info.address, v);
            Voice *voice = voice_ptr.get(mem);
            if (!voice)
                continue;
            VoiceInfo &voice_info = info.voices[v];
            voice_info.address = rack->voices[v].address();
            voice_info.state = static_cast<uint32_t>(voice->state);
            voice_info.is_pending = voice->is_pending;
            voice_info.is_paused = voice->is_paused;
            voice_info.is_keyed_off = voice->is_keyed_off;
            voice_info.frame_count = voice->frame_count;
            memcpy(voice_info.implicit_volume_matrix, voice->implicit_volume_matrix, sizeof(voice_info.implicit_volume_matrix));
            voice_info.finished_callback = voice->finished_callback.address();
            voice_info.finished_callback_user_data = voice->finished_callback_user_data.address();
            voice_info.patches.resize(voice->patches.size());
            for (size_t p = 0; p < voice->patches.size(); p++) {
                voice_info.patches[p].reserve(voice->patches[p].size());
                for (const Ptr<Patch> &patch : voice->patches[p])
                    voice_info.patches[p].push_back(patch.address());
            }
            voice_info.modules.resize(voice->datas.size());
            for (size_t m = 0; m < voice->datas.size(); m++) {
                const ModuleData &data = voice->datas[m];
                ModuleDataInfo &module_info = voice_info.modules[m];
                module_info.guest_state_data = data.guest_state_data;
                module_info.last_info = data.last_info;
                module_info.callback = data.callback.address();
                module_info.user_data = data.user_data.address();
                module_info.is_bypassed = data.is_bypassed;
                module_info.flags = data.flags;
                if (data.info.data && data.info.size) {
                    module_info.parameters.resize(data.info.size);
                    memcpy(module_info.parameters.data(), data.info.data.get(mem), data.info.size);
                }
                if (m < rack->modules.size() && rack->modules[m]) {
                    rack->modules[m]->capture_logical_state(voice->datas[m], module_info.logical_state);
                }
            }
        }
    }
    out_definitions = definitions;
    out_system_infos = std::move(system_infos);
    out_rack_infos = std::move(rack_infos);
    return true;
}

bool validate_logical_state_blob(const std::vector<uint8_t> &blob) {
    if (blob.empty())
        return true;
    logical_state_io::Reader reader(blob);
    uint32_t module;
    if (!reader.scalar(module))
        return false;
    switch (module) {
    case 0x5CE6: {
        std::unique_ptr<PlayerLogicalState> state;
        return logical_state_io::restore_player(blob, state);
    }
    case 0x5CE3: {
        std::unique_ptr<EnvelopeLogicalState> state;
        return logical_state_io::restore_envelope(blob, state);
    }
    case 0x5CE1: {
        std::unique_ptr<CompressorLogicalState> state;
        return logical_state_io::restore_compressor(blob, state);
    }
    case 0x5CAA: {
        std::unique_ptr<Atrac9LogicalState> state;
        return logical_state_io::restore_atrac9(blob, state);
    }
    default:
        return false;
    }
}

bool restore_state(State &ngs, const MemState &mem, Ptr<VoiceDefinition> definitions, const std::vector<SystemInitInfo> &system_infos, const std::vector<RackInitInfo> &rack_infos) {
    ngs.definitions = definitions;
    ngs.system_infos.clear();
    {
        const std::lock_guard lock(ngs.rack_infos_mutex);
        ngs.rack_infos.clear();
        ngs.rack_vector_integrity.clear();
    }

    for (const SystemInitInfo &info : system_infos) {
        SceNgsSystemInitParams params = info.params;
        if (!init_system(ngs, mem, &params, info.memspace, info.memspace_size))
            return false;
    }

    for (const RackInitInfo &info : rack_infos) {
        System *system = info.system.get(mem);
        if (!system)
            return false;
        SceNgsBufferInfo buffer = info.info;
        SceNgsRackDescription description = info.description;
        if (!init_rack(ngs, mem, system, &buffer, &description))
            return false;

        Rack *rack = info.info.data.cast<Rack>().get(mem);
        if (!rack)
            return false;

        // The mempool keeps dynamic allocations (patches) alive.
        if (!info.blocks.empty())
            rack->allocator.blocks = info.blocks;

        // Rebuild the host-side voices in place, then re-link their patches.
        for (size_t v = 0; v < rack->voices.size(); v++) {
            if (v >= info.voices.size())
                break;
            const VoiceInfo &voice_info = info.voices[v];
            if (voice_info.address == 0)
                continue;
            Ptr<Voice> voice_ptr(voice_info.address);
            Voice *voice = voice_ptr.get(mem);
            if (!voice)
                continue;

            // Remember the parameter buffers init_rack allocated for this voice:
            // re-creating the Voice object resets its ModuleData.
            std::vector<Ptr<void>> param_buffers;
            std::vector<uint32_t> param_sizes;
            if (voice == rack->voices[v].get(mem)) {
                param_buffers.reserve(voice->datas.size());
                param_sizes.reserve(voice->datas.size());
                for (const ModuleData &old_data : voice->datas) {
                    param_buffers.push_back(old_data.info.data);
                    param_sizes.push_back(old_data.info.size);
                }
            }

            rack->voices[v] = voice_ptr;
            voice->~Voice();
            new (voice) Voice();
            voice->init(rack);
            for (size_t m = 0; m < voice->datas.size(); m++) {
                if (m < param_buffers.size()) {
                    voice->datas[m].info.data = param_buffers[m];
                    voice->datas[m].info.size = param_sizes[m];
                } else if (m < rack->modules.size() && rack->modules[m]) {
                    const uint32_t size = rack->modules[m]->get_buffer_parameter_size();
                    if (size) {
                        voice->datas[m].info.size = size;
                        voice->datas[m].info.data = rack->alloc_raw(size);
                        rack->alloc_raw(size);
                    }
                }
            }
            voice->state = static_cast<VoiceState>(voice_info.state);
            voice->is_pending = voice_info.is_pending;
            voice->is_paused = voice_info.is_paused;
            voice->is_keyed_off = voice_info.is_keyed_off;
            voice->frame_count = voice_info.frame_count;
            memcpy(voice->implicit_volume_matrix, voice_info.implicit_volume_matrix, sizeof(voice->implicit_volume_matrix));
            voice->finished_callback = Ptr<void>(voice_info.finished_callback);
            voice->finished_callback_user_data = Ptr<void>(voice_info.finished_callback_user_data);
            for (size_t p = 0; p < voice->patches.size() && p < voice_info.patches.size(); p++) {
                voice->patches[p].resize(voice_info.patches[p].size());
                for (size_t k = 0; k < voice_info.patches[p].size(); k++)
                    voice->patches[p][k] = Ptr<Patch>(voice_info.patches[p][k]);
            }

            for (size_t m = 0; m < voice->datas.size() && m < voice_info.modules.size(); m++) {
                ModuleData &data = voice->datas[m];
                const ModuleDataInfo &module_info = voice_info.modules[m];
                const Module *module = m < rack->modules.size() ? rack->modules[m].get() : nullptr;
                if (!module || (module->get_guest_state_size() && module_info.guest_state_data.size() != module->get_guest_state_size())
                    || module_info.parameters.size() != data.info.size
                    || (module_info.flags & ~ModuleData::PARAMS_LOCK)
                    || ((module_info.flags & ModuleData::PARAMS_LOCK) && module_info.last_info.size() != data.info.size))
                    return false;
                data.parent = voice;
                data.index = static_cast<uint32_t>(m);
                data.guest_state_data = module_info.guest_state_data;
                data.last_info = module_info.last_info;
                data.callback = Ptr<void>(module_info.callback);
                data.user_data = Ptr<void>(module_info.user_data);
                data.is_bypassed = module_info.is_bypassed;
                data.flags = module_info.flags;
                if (data.info.data && data.info.size && module_info.parameters.size() == data.info.size) {
                    memcpy(data.info.data.get(mem), module_info.parameters.data(), data.info.size);
                } else if (!module_info.parameters.empty()) {
                    // Reject incompatible data instead of silently resuming stale parameters.
                    return false;
                }
                if (m < rack->modules.size() && rack->modules[m]
                    && !rack->modules[m]->restore_logical_state(data, module_info.logical_state))
                    return false;
            }
        }

    }

    // Voices that were being mixed before the save must run again.
    for (const SystemInitInfo &info : system_infos) {
        System *system = Ptr<System>(info.address).get(mem);
        if (!system)
            return false;
        std::vector<Voice *> restored_queue;
        restored_queue.reserve(info.queued_voices.size());
        for (const auto &[rack_index, voice_index] : info.queued_voices) {
            if (rack_index >= system->racks.size())
                return false;
            Rack *rack = system->racks[rack_index];
            if (!rack || voice_index >= rack->voices.size())
                return false;
            Voice *voice = rack->voices[voice_index].get(mem);
            if (!voice || std::ranges::contains(restored_queue, voice))
                return false;
            restored_queue.push_back(voice);
        }
        // The saved order includes routing history, including cycles. Replaying
        // deque_insert would sort dependencies again and alter that order.
        const std::lock_guard<std::recursive_mutex> guard(system->voice_scheduler.mutex);
        system->voice_scheduler.queue = std::move(restored_queue);
    }
    return true;
}

bool init_system(State &ngs, const MemState &mem, SceNgsSystemInitParams *parameters, Ptr<void> memspace, const uint32_t memspace_size) {
    // Reserve first memory allocation for our System struct
    // The system, its racks and voices hold raw host pointers to each other: they must stay in the arena if the game GPU-maps the memory around them.
    pin_to_arena(mem, memspace.address(), memspace_size);
    System *sys = memspace.cast<System>().get(mem);
    sys = new (sys) System(memspace, memspace_size);

    sys->racks.resize(parameters->max_racks);

    sys->max_voices = parameters->max_voices;
    sys->granularity = parameters->granularity;
    sys->sample_rate = parameters->sample_rate;

    // Alloc first block for System struct
    if (!sys->alloc_raw(sizeof(System))) {
        return false;
    }

    ngs.systems.push_back(sys);

    SystemInitInfo info;
    info.address = memspace.address();
    info.memspace = memspace;
    info.memspace_size = memspace_size;
    info.params = *parameters;
    ngs.system_infos.push_back(info);

    return true;
}

void release_system(State &ngs, const MemState &mem, System *system) {
    // Lock in the same scheduler-then-registry order as rack initialization.
    // Keep the registry locked until all guest rack memory is no longer being
    // touched, so another system cannot reuse a rack address mid-teardown.
    std::unique_lock scheduler_lock(system->voice_scheduler.mutex);
    std::unique_lock rack_infos_lock(ngs.rack_infos_mutex);
    const Address system_address = Ptr<const void>(system, mem).address();

    for (Rack *rack : system->racks) {
        if (!rack)
            continue;
        const Address rack_address = Ptr<const void>(rack, mem).address();
        uint32_t rack_size = 0;
        for (const RackInitInfo &info : ngs.rack_infos)
            if (info.address == rack_address)
                rack_size = info.info.size;
        for (const auto &voice : rack->voices) {
            system->voice_scheduler.deque_voice(voice.get(mem));
            voice.get(mem)->~Voice();
        }
        rack->~Rack();
        unpin_from_arena(mem, rack_address, rack_size);
    }

    system->racks.clear();

    vector_utils::erase_first(ngs.systems, system);
    uint32_t system_memspace_size = 0;
    for (const SystemInitInfo &info : ngs.system_infos)
        if (info.address == system_address)
            system_memspace_size = info.memspace_size;
    std::erase_if(ngs.system_infos, [system_address](const SystemInitInfo &info) { return info.address == system_address; });
    std::erase_if(ngs.rack_infos, [system_address](const RackInitInfo &info) { return info.system_address == system_address; });
    std::erase_if(ngs.rack_vector_integrity, [system_address](const RackVectorIntegrity &info) { return info.system_address == system_address; });
    scheduler_lock.unlock();
    system->~System();
    unpin_from_arena(mem, system_address, system_memspace_size);
}

bool init_rack(State &ngs, const MemState &mem, System *system, SceNgsBufferInfo *init_info, const SceNgsRackDescription *description, bool *buffer_overlap) {
    if (buffer_overlap)
        *buffer_overlap = false;
    const std::lock_guard lock(ngs.rack_infos_mutex);
    const Address rack_address = init_info->data.address();
    for (const RackInitInfo &existing : ngs.rack_infos) {
        if (rack_buffer_ranges_overlap(rack_address, init_info->size, existing.address, existing.info.size)) {
            LOG_CRITICAL("NGS rack buffer ranges overlap; rejecting init: new={:x}+{} existing={:x}+{}",
                rack_address, init_info->size, existing.address, existing.info.size);
            if (buffer_overlap)
                *buffer_overlap = true;
            return false;
        }
    }

    pin_to_arena(mem, init_info->data.address(), init_info->size);
    Rack *rack = init_info->data.cast<Rack>().get(mem);
    rack = new (rack) Rack(system, init_info->data, init_info->size);

    // Alloc first block for Rack
    if (!rack->alloc<Rack>()) {
        return false;
    }

    if (description->definition)
        apply_voice_definition(description->definition.get(mem), rack->modules);
    else
        rack->modules.clear();

    // Initialize voice definition
    rack->channels_per_voice = description->channels_per_voice;
    rack->max_patches_per_input = description->max_patches_per_input;
    rack->patches_per_output = description->patches_per_output;

    // Alloc spaces for voice
    rack->voices.resize(description->voice_count);
    rack->vdef = description->definition.get(mem);

    for (auto &voice : rack->voices) {
        voice = rack->alloc<Voice>();

        if (!voice) {
            return false;
        }

        Voice *v = voice.get(mem);
        new (v) Voice();
        v->init(rack);

        // Allocate parameter buffer info for each voice
        for (size_t i = 0; i < rack->modules.size(); i++) {
            v->datas[i].info.size = rack->modules[i]->get_buffer_parameter_size();
            v->datas[i].info.data = rack->alloc_raw(v->datas[i].info.size);
            // from the behavior of games, it looks like the other info buffer (there are two copies because of VoiceLock) is located right after the first
            // one, so copy this behavior, to avoid a game overwriting some important ngs struct
            rack->alloc_raw(v->datas[i].info.size);

            v->datas[i].parent = v;
            v->datas[i].index = static_cast<uint32_t>(i);
            rack->modules[i]->initialize_voice_data(v->datas[i]);
        }

        // The firmware rack init runs VoiceInit(voice, no preset, all flags) on every voice, so a
        // new voice starts with each module's firmware default parameters, not zeroed memory, and
        // with its definition's default voice preset ("Basic Playback": effects bypassed).
        v->reset_to_firmware_default_params(mem);
        v->apply_firmware_default_voice_preset();
    }

    system->racks.push_back(rack);

    RackInitInfo info;
    info.address = init_info->data.address();
    info.instance_id = ngs.next_rack_instance_id++;
    info.system_address = Ptr<const void>(system, mem).address();
    info.system = Ptr<System>(system, mem);
    info.info = *init_info;
    info.description = *description;
    ngs.rack_infos.push_back(info);
    uint64_t allocated_bytes = 0;
    uint32_t allocation_high_water = 0;
    uint32_t rack_object_reservation = 0;
    for (const MemspaceBlockAllocator::Block &block : rack->allocator.blocks) {
        if (block.offset == 0)
            rack_object_reservation = block.size;
        if (!block.free) {
            allocated_bytes += block.size;
            allocation_high_water = std::max(allocation_high_water, block.offset + block.size);
        }
    }
    const uint32_t voice_vector_offset = static_cast<uint32_t>(reinterpret_cast<const std::byte *>(&rack->voices) - reinterpret_cast<const std::byte *>(rack));
    if (allocated_bytes > std::numeric_limits<uint32_t>::max())
        allocated_bytes = std::numeric_limits<uint32_t>::max();
    RackVectorIntegrity integrity;
    integrity.capture(rack, rack_address, init_info->size, info.system_address, rack->voices, rack_object_reservation,
        voice_vector_offset, static_cast<uint32_t>(allocated_bytes), allocation_high_water);
    ngs.rack_vector_integrity.push_back(integrity);

    return true;
}

void release_rack(State &ngs, const MemState &mem, System *system, Rack *rack) {
    // this function should only be called outside of ngs update and with the scheduler mutex acquired (except when releasing the system)
    if (!rack)
        return;

    // Preserve the address reservation until all host resources and the guest
    // Rack object have been destroyed. Another System may use a different
    // scheduler mutex while asking for the same guest buffer address.
    const std::lock_guard rack_infos_lock(ngs.rack_infos_mutex);
    const Address rack_address = Ptr<const void>(rack, mem).address();
    uint32_t rack_size = 0;
    for (const RackInitInfo &info : ngs.rack_infos)
        if (info.address == rack_address)
            rack_size = info.info.size;
    std::erase_if(ngs.rack_infos, [rack_address](const RackInitInfo &info) { return info.address == rack_address; });
    std::erase_if(ngs.rack_vector_integrity, [rack_address](const RackVectorIntegrity &info) { return info.address == rack_address; });

    // remove all queued voices
    for (const auto &voice : rack->voices) {
        Voice *v = voice.get(mem);
        system->voice_scheduler.deque_voice(voice.get(mem));
        // clean up host resources per voice before destroying
        for (size_t i = 0; i < rack->modules.size() && i < v->datas.size(); i++) {
            if (rack->modules[i])
                rack->modules[i]->cleanup_voice_state(v->datas[i]);
        }
        // no need to free the voice from the rack
        v->~Voice();
    }

    // remove from system
    vector_utils::erase_first(system->racks, rack);

    // free pointer memory
    rack->~Rack();
    unpin_from_arena(mem, rack_address, rack_size);
}

Ptr<VoiceDefinition> get_voice_definition(State &ngs, MemState &mem, ngs::BussType type) {
    return ngs.definitions + static_cast<int>(type);
}
} // namespace ngs
