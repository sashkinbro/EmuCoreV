#pragma once
#include <gxm/savestate.h>
#include <gxm/display_queue.h>
#include <renderer/finish.h>
namespace emucorev::savestate {
class MemoryImage;
class BufferWriter;
struct GxmSnapshot {
    SceGxmInitializeParams params{};
    uint32_t global_timestamp = 0, last_display_global = 0;
    Address notification_region = 0, last_immediate_context = 0, renderer_context_address = 0;
    SceUID display_queue_thread = 0;
    uint32_t display_worker_phase = 0;
    Address display_previous_entry = 0;
    std::vector<gxm::ContextSnapshot> contexts;
    std::vector<renderer::CommandSnapshot> commands;
    std::vector<gxm::BatchSnapshot> batches;
    std::vector<renderer::FinishSnapshot> finish_operations;
    std::vector<gxm::SyncObjectSnapshot> sync_objects;
    std::vector<gxm::RenderTargetSnapshot> render_targets;
    std::vector<gxm::FragmentProgramSnapshot> fragment_programs;
    std::vector<gxm::VertexProgramSnapshot> vertex_programs;
    std::vector<gxm::ShaderPatcherSnapshot> shader_patchers;
    std::vector<DisplayCallback> display_entries;
    std::vector<std::pair<SceUID, PendingDisplaySubmission>> display_submissions;
    std::map<Address, MemoryMapInfo> regions;
};
// The GXM section codec: encode writes exactly what parse reads (program source extension included).
bool encode_gxm_state(const GxmSnapshot &, BufferWriter &, std::string &);
bool parse_gxm_state(const std::vector<uint8_t> &, GxmSnapshot &, std::string &);
// A game destroys programs, sync objects and surfaces while a context still names the last ones it was given, and frees memory it
// had mapped: harmless while it runs, but nothing a save can point at. Takes such references out. Always true.
bool drop_dead_gxm_references(GxmSnapshot &, const MemoryImage &);
bool validate_gxm_state(const GxmSnapshot &, const MemoryImage &, std::string &);
// Append the optional, bounded GXP source extension used by new save states.
bool append_gxm_program_source_extension(BufferWriter &, const std::vector<gxm::FragmentProgramSnapshot> &,
    const std::vector<gxm::VertexProgramSnapshot> &, std::string &);
}
