#!/usr/bin/env python3
"""Run the production end-of-scene visibility reset/copy block across repeated scenes."""
from pathlib import Path
import os
import shutil
import subprocess

root = Path(__file__).resolve().parents[4]
source = (root / 'app/src/main/cpp/emucorev/ECV/ECV/renderer/src/vulkan/context.cpp').read_text()
start = source.index('    if (visibility_max_used_idx != -1) {', source.index('void VKContext::stop_recording('))
depth = 0
for end in range(source.index('{', start), len(source)):
    depth += (source[end] == '{') - (source[end] == '}')
    if not depth:
        break
body = source[start:end + 1]
renderer_include = root / 'app/src/main/cpp/emucorev/ECV/ECV/renderer/include'
out = root / 'app/build/visibility-query-reset-probe'
out.mkdir(parents=True, exist_ok=True)
cpp = r'''
#include <renderer/vulkan/visibility_model.h>
#include <cstdint>
#include <cstdio>
#include <map>
#include <memory>
#include <utility>
#include <vector>
using namespace renderer::vulkan;
namespace vk {
using DeviceSize = uint64_t;
enum class QueryResultFlagBits { eWait };
enum class BufferUsageFlagBits { eTransferDst };
}
namespace vkutil { constexpr int vma_readback_alloc = 0; }
struct Staging {
    vk::DeviceSize size = 0;
    int buffer = 2;
    bool allocated = false;
    void init_buffer(vk::BufferUsageFlagBits, int) { allocated = true; }
};
struct VisibilityResolve {
    uint32_t address = 0;
    std::vector<visibility::Activation> activations;
    std::vector<uint32_t> assumed_visible;
    Staging staging;
};
struct VisibilityBuffer {
    uint32_t address = 0, size = 0;
    int query_pool = 1;
    visibility::SceneQueries scene;
};
struct Commands {
    struct Range { uint32_t offset, count; };
    std::vector<Range> resets, copies;
    void resetQueryPool(int, uint32_t offset, uint32_t count) { resets.push_back({offset, count}); }
    void copyQueryPoolResults(int, uint32_t offset, uint32_t count, int, uint32_t, size_t, vk::QueryResultFlagBits) {
        copies.push_back({offset, count});
    }
};
struct Context {
    std::map<uint32_t, VisibilityBuffer> visibility_buffers;
    std::vector<std::shared_ptr<VisibilityResolve>> pending_visibility;
    int visibility_max_used_idx = -1;
    Commands prerender_cmd, render_cmd;
    void finish_queries() {
BODY
    }
};
int failures = 0, checks = 0;
void check(bool value, const char *label) {
    ++checks;
    if (!value) { ++failures; std::printf("FAIL %s\n", label); }
}
void run_scenes(uint32_t count) {
    Context context;
    auto &buffer = context.visibility_buffers[0x1000];
    buffer.address = 0x1000;
    buffer.size = count;
    for (int scene = 0; scene != 3; ++scene) {
        // first and last guest entry, so both ends of the slot range are used
        buffer.scene.begin(0, false, count, count + visibility::spare_slots);
        context.visibility_max_used_idx = buffer.scene.begin(count - 1, true, count, count + visibility::spare_slots);
        context.prerender_cmd.resets.clear();
        context.render_cmd.copies.clear();
        context.pending_visibility.clear();
        context.finish_queries();
        check(context.visibility_max_used_idx == -1, "finished scene releases query high-water mark");
        check(buffer.scene.empty(), "finished scene releases every query slot of the scene");
        const auto &resets = context.prerender_cmd.resets;
        const auto &copies = context.render_cmd.copies;
        check(resets.size() == 1 && copies.size() == 1, "every used run is reset and copied once");
        if (resets.size() == 1 && copies.size() == 1)
            check(resets[0].offset == 0 && resets[0].count == 2 && copies[0].offset == 0 && copies[0].count == 2,
                "exactly the begun slots are reset and copied, none of an earlier scene");
        check(context.pending_visibility.size() == 1, "one result set waits for the GPU");
        if (context.pending_visibility.size() == 1) {
            const auto &resolve = *context.pending_visibility[0];
            check(resolve.address == 0x1000 && resolve.activations.size() == 2 && resolve.staging.allocated
                    && resolve.staging.size == 2 * sizeof(uint32_t),
                "result set owns the activations and a readback buffer for its slots");
        }
    }
}
int main() {
    run_scenes(1);
    run_scenes(8);
    // No-query scene must not emit reset/copy work.
    Context context;
    context.visibility_buffers[0x2000].size = 8;
    context.finish_queries();
    check(context.render_cmd.copies.empty() && context.prerender_cmd.resets.empty() && context.pending_visibility.empty(),
        "unused visibility buffer produces no GPU query work");
    // Another buffer's query must not make the unused one emit work.
    context.visibility_buffers[0x3000].size = 8;
    context.visibility_max_used_idx = context.visibility_buffers[0x3000].scene.begin(3, false, 8, 8);
    context.finish_queries();
    check(context.render_cmd.copies.size() == 1 && context.pending_visibility.size() == 1,
        "only the buffer with queries produces work");
    std::printf("Visibility query resets: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
'''.replace('BODY', body)
(out / 'probe.cpp').write_text(cpp)
if os.name == 'nt' and Path('C:/msys64/ucrt64/bin').is_dir():
    os.environ['PATH'] = 'C:/msys64/ucrt64/bin;' + os.environ['PATH']
compiler = os.environ.get('CXX') or shutil.which('g++') or shutil.which('clang++')
assert compiler, 'A C++20 compiler is required'
exe = out / 'probe.exe'
subprocess.run([compiler, '-std=c++20', '-I' + str(renderer_include), str(out / 'probe.cpp'), '-o', str(exe)], check=True)
result = subprocess.run([str(exe)], capture_output=True, text=True, timeout=10)
print(result.stdout + result.stderr)
(out / ('red.log' if result.returncode else 'green.log')).write_text(result.stdout + result.stderr)
raise SystemExit(result.returncode)
