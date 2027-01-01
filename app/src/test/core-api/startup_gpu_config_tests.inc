#include <emucorev/savestate/savestate.h>
#include <emucorev/savestate/archive.h>
#include <emucorev/savestate/state_io.h>
#include <emucorev/savestate/gpu_state_io.h>
#include <fstream>

namespace {
class StartupGpuConfig : public testing::Test {
protected:
    fs::path directory;
    std::unique_ptr<EmuEnvState> env;
    uint64_t memory_offset = 0;
    void SetUp() override {
        directory = fs::temp_directory_path() / fs::unique_path("startup-gpu-%%%%-%%%%");
        fs::create_directories(directory);
        env = std::make_unique<EmuEnvState>();
        env->io.title_id = "PCSE00333";
        env->cfg.resolution_multiplier = 2;
        env->cfg.current_config.memory_mapping_override = 3;
        env->cfg.current_config.resolution_multiplier = 3;
    }
    void TearDown() override { env.reset(); fs::remove_all(directory); }
    fs::path archive(uint32_t mapping = 1, float resolution = 1,
        const std::string &title = "PCSE00333", uint32_t engine = emucorev::savestate::kEngineVersion) {
        using namespace emucorev::savestate;
        BufferWriter meta;
        meta.u32(engine); meta.u32(0); meta.u64(0);
        meta.u32(1); meta.u32(0); // 1: the renderer backend id saves store (Vulkan)
        meta.str(title); meta.str("1.00"); meta.str("test");
        auto gpu = make_gpu_codec_snapshot();
        gpu.mapping_method = mapping;
        gpu.resolution = resolution;
        gpu.buffers.clear(); gpu.clocks.clear(); gpu.contexts.clear();
        std::vector<uint8_t> encoded;
        std::string error;
        EXPECT_TRUE(encode_gpu_state(gpu, encoded, error)) << error;
        const auto path = directory / fs::unique_path("state-%%%%.ecvs");
        Writer writer;
        EXPECT_TRUE(writer.open(path, error)) << error;
        EXPECT_TRUE(writer.write_section(SectionId::Meta, meta.data().data(), meta.size(), false, error));
        memory_offset = writer.bytes_written();
        const uint8_t integrity[] = {1,2,3,4};
        EXPECT_TRUE(writer.write_section(SectionId::Memory, integrity, sizeof(integrity), false, error));
        EXPECT_TRUE(writer.write_section(SectionId::Gpu, encoded.data(), encoded.size(), true, error));
        EXPECT_TRUE(writer.finalize(error)) << error;
        return path;
    }
    void unchanged() {
        EXPECT_EQ(env->cfg.current_config.memory_mapping_override, 3);
        EXPECT_EQ(env->cfg.current_config.resolution_multiplier, 3);
    }
};
}

TEST_F(StartupGpuConfig, SavedGpuModesOverrideOnlyEffectiveLaunchConfig) {
    using namespace emucorev::savestate;
    for (uint32_t method = 0; method < 5; ++method) {
        const auto result = prepare_launch_gpu_config(*env, archive(method, 1));
        ASSERT_TRUE(result.ok()) << result.error;
        // double buffer / page table / native buffer states load under whichever of them the renderer picks (-1);
        // disabled and external host still ask for their method
        const int expected_override = (method == 1 || method == 3 || method == 4) ? -1 : static_cast<int>(method);
        EXPECT_EQ(env->cfg.current_config.memory_mapping_override, expected_override);
        EXPECT_EQ(env->cfg.current_config.resolution_multiplier, 1);
        EXPECT_EQ(env->cfg.resolution_multiplier, 2);
    }
    EXPECT_STREQ(status_name(Status::ConfigurationMismatch), "configuration-mismatch");
}

// A quick save made under one mode of the frame generator is opened under the mode the user has now, whichever the two are.
TEST_F(StartupGpuConfig, TheFrameGeneratorStaysAsTheUserSetIt) {
    using namespace emucorev::savestate;
    for (const char *mode : {"off", "performance", "quality"}) {
        env->cfg.current_config.frame_generation = mode;
        const auto result = prepare_launch_gpu_config(*env, archive(1, 1));
        ASSERT_TRUE(result.ok()) << result.error;
        EXPECT_EQ(env->cfg.current_config.frame_generation, mode);
    }
}

TEST_F(StartupGpuConfig, WrongTitleAndEngineDoNotChangeLaunchConfig) {
    using namespace emucorev::savestate;
    EXPECT_EQ(prepare_launch_gpu_config(*env, archive(1,1,"PCSA00027")).status, Status::TitleMismatch);
    unchanged();
    EXPECT_EQ(prepare_launch_gpu_config(*env, archive(1,1,"PCSE00333",UINT32_MAX)).status, Status::UnsupportedVersion);
    unchanged();
}

TEST_F(StartupGpuConfig, MalformedGpuValuesDoNotChangeLaunchConfig) {
    using namespace emucorev::savestate;
    EXPECT_EQ(prepare_launch_gpu_config(*env, archive(UINT32_MAX,1)).status, Status::InvalidFile);
    unchanged();
    for (float value : {0.f,-1.f,17.f,std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity()}) {
        EXPECT_EQ(prepare_launch_gpu_config(*env, archive(1,value)).status, Status::InvalidFile);
        unchanged();
    }
}

TEST_F(StartupGpuConfig, CorruptionOutsideGpuSectionCannotApplySettings) {
    using namespace emucorev::savestate;
    const auto path = archive();
    std::fstream file(path.string(),std::ios::in|std::ios::out|std::ios::binary);
    ASSERT_TRUE(file);
    file.seekp(memory_offset);
    const char corrupt = 0;
    file.write(&corrupt,1); file.close();
    const auto result = prepare_launch_gpu_config(*env,path);
    EXPECT_EQ(result.status, Status::InvalidFile) << result.error;
    unchanged();
}
