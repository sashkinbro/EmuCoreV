// Compile the production parser/restore body into this standalone test TU,
// as the archive probes do. This exercises private read_audio without a
// test-only application API or a second implementation of restoration.
#include "../../main/cpp/emucorev/src/savestate/savestate.cpp"
#include <audio/impl/aaudio_audio.h>
#include <atomic>
#include <thread>

namespace {
class AudioRestoreTopology : public testing::Test {
protected:
    std::unique_ptr<EmuEnvState> env;

    void SetUp() override {
        env = std::make_unique<EmuEnvState>();
        ASSERT_TRUE(env->audio.init());
        env->audio.switch_state(true);
    }

    void TearDown() override {
        env.reset();
    }

    void add_port(int id) {
        auto port = env->audio.open_port_for_restore(2, 48000, 1024);
        ASSERT_TRUE(port);
        port->type = 0;
        port->len = 1024;
        port->freq = 48000;
        port->mode = 1;
        port->left_channel_volume = SCE_AUDIO_OUT_MAX_VOL;
        port->right_channel_volume = SCE_AUDIO_OUT_MAX_VOL;
        env->audio.out_ports.emplace(id, std::move(port));
        env->audio.next_port_id = id + 1;
    }

    AAudioOutPort &port(int id) {
        return static_cast<AAudioOutPort &>(*env->audio.out_ports.at(id));
    }

    void enqueue(int id) {
        std::array<int16_t, 2048> pcm;
        for (size_t i = 0; i < pcm.size(); ++i)
            pcm[i] = static_cast<int16_t>((i * 193 + id * 997) % 24000 - 12000);
        for (int i = 0; i < 4; ++i)
            ASSERT_TRUE(port(id).push(pcm.data(), sizeof(pcm)));
    }

    std::vector<uint8_t> capture_section(std::map<int, std::vector<uint8_t>> &queues) {
        emucorev::savestate::BufferWriter bytes;
        bytes.u32(env->audio.next_port_id);
        bytes.u32(static_cast<uint32_t>(env->audio.out_ports.size()));
        for (const auto &[id, port] : env->audio.out_ports) {
            auto &queue = queues[id];
            if (!env->audio.adapter->save_port_state(*port, queue)) {
                ADD_FAILURE() << "cannot capture the playback queue";
                return {};
            }
            bytes.i32(id);
            bytes.i32(port->left_channel_volume);
            bytes.i32(port->right_channel_volume);
            bytes.value(port->volume);
            bytes.i32(port->type);
            bytes.i32(port->len);
            bytes.i32(port->freq);
            bytes.i32(port->mode);
            bytes.u64(port->len_microseconds);
            bytes.u64(0);
            bytes.u32(env->audio.adapter->state_codec());
            bytes.u32(static_cast<uint32_t>(queue.size()));
            bytes.append(queue.data(), queue.size());
        }
        return bytes.data();
    }

    void expect_queue(int id, const std::vector<uint8_t> &saved) {
        std::vector<uint8_t> restored;
        ASSERT_TRUE(env->audio.adapter->save_port_state(*env->audio.out_ports.at(id), restored));
        EXPECT_EQ(restored, saved);
        EXPECT_FALSE(env->audio.out_ports.at(id)->stopping);
    }
};

TEST_F(AudioRestoreTopology, RunningSinglePortLoadRestoresTheQueue) {
    add_port(1);
    ASSERT_EQ(env->audio.out_ports.size(), 1u);
    enqueue(1);
    std::weak_ptr<AudioOutPort> old = env->audio.out_ports.at(1);
    std::map<int, std::vector<uint8_t>> queues;
    const auto section = capture_section(queues);
    std::string error;
    ASSERT_TRUE(emucorev::savestate::read_audio(*env, section, error)) << error;
    // The thread that opens device streams holds a port while it opens its stream; nothing else may keep it.
    for (int i = 0; i < 500 && !old.expired(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    EXPECT_TRUE(old.expired());
    ASSERT_EQ(env->audio.out_ports.size(), 1u);
    EXPECT_EQ(env->audio.next_port_id, 2);
    expect_queue(1, queues.at(1));
}

TEST_F(AudioRestoreTopology, ColdTwoPortLoadRestoresEveryQueue) {
    add_port(1);
    add_port(2);
    ASSERT_EQ(env->audio.out_ports.size(), 2u);
    enqueue(1);
    enqueue(2);
    std::map<int, std::vector<uint8_t>> queues;
    const auto section = capture_section(queues);
    env->audio.out_ports.clear(); // Startup load has no previous guest ports.
    std::string error;
    ASSERT_TRUE(emucorev::savestate::read_audio(*env, section, error)) << error;
    ASSERT_EQ(env->audio.out_ports.size(), 2u);
    EXPECT_EQ(env->audio.next_port_id, 3);
    for (int id : {1, 2})
        expect_queue(id, queues.at(id));
}

TEST_F(AudioRestoreTopology, QueueOfAnEarlierPlaybackEngineLoadsWithoutItsQueuedAudio) {
    add_port(1);
    enqueue(1);
    std::map<int, std::vector<uint8_t>> queues;
    auto section = capture_section(queues);
    // An earlier save carries the previous engine's blob: version 1 and its stream state, 64 bytes at least.
    std::vector<uint8_t> legacy(96, 0);
    legacy[0] = 1;
    EXPECT_TRUE(validate_audio_port_snapshot(1, 4096, legacy));
    ASSERT_TRUE(env->audio.adapter->restore_port_state(*env->audio.out_ports.at(1), legacy));
    EXPECT_EQ(env->audio.get_rest_sample(*env->audio.out_ports.at(1)), 0);
}

TEST_F(AudioRestoreTopology, InvalidQueueIsRejectedBeforeChangingExistingPorts) {
    add_port(1);
    ASSERT_EQ(env->audio.out_ports.size(), 1u);
    enqueue(1);
    std::map<int, std::vector<uint8_t>> queues;
    auto section = capture_section(queues);
    ASSERT_GT(section.size(), 64u);
    // Audio table header 8 + fixed port header 56: poison the snapshot's leading magic.
    section[64] = 0xFF;
    const auto old = env->audio.out_ports.at(1);
    std::string error;
    EXPECT_FALSE(emucorev::savestate::read_audio(*env, section, error));
    EXPECT_EQ(env->audio.out_ports.at(1), old);
    EXPECT_EQ(env->audio.next_port_id, 2);
    expect_queue(1, queues.at(1));
}

TEST_F(AudioRestoreTopology, CapturesConsistentQueueWhilePlaybackConsumesAudio) {
    add_port(1);
    auto &out = port(1);
    std::atomic<bool> stop{false};
    std::atomic<unsigned> cycles{0};
    std::thread playback([&] {
        int16_t pcm[512]{};
        while (!stop.load()) {
            out.push(pcm, sizeof(pcm));
            out.pop(reinterpret_cast<uint8_t *>(pcm), sizeof(pcm));
            ++cycles;
        }
    });
    while (cycles.load() == 0) std::this_thread::yield();
    unsigned failures = 0;
    for (unsigned i = 0; i < 3000; ++i) {
        std::vector<uint8_t> snapshot;
        if (!env->audio.adapter->save_port_state(out, snapshot) || !validate_aaudio_snapshot(snapshot)) ++failures;
    }
    stop = true;
    playback.join();
    EXPECT_EQ(failures, 0u);
    EXPECT_GT(cycles.load(), 0u);
}
} // namespace
