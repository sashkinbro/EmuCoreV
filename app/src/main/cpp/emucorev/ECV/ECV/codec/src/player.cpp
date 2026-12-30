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

#include <codec/state.h>

#include <util/fs.h>
#include <util/log.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}

#include <cassert>

uint64_t PlayerState::get_framerate_microseconds() {
    if (!format || video_stream_id < 0)
        return 0;
    const AVRational rational = format->streams[video_stream_id]->avg_frame_rate;
    return rational.num > 0 && rational.den > 0 ? 1000000ull * rational.den / rational.num : 33'333;
}

DecoderSize PlayerState::get_size() {
    if (video_context)
        return { { static_cast<uint32_t>(video_context->width), static_cast<uint32_t>(video_context->height) } };

    return {};
}

void PlayerState::pop_video() {
    switch_video(videos_queue.front());
    videos_queue.pop_front();
}

void PlayerState::free_video() {
    if (video_context)
        avcodec_free_context(&video_context);

    if (audio_context)
        avcodec_free_context(&audio_context);

    if (format)
        avformat_close_input(&format);

    while (!video_packets.empty()) {
        AVPacket *packet = video_packets.front();
        av_packet_free(&packet);
        video_packets.pop();
    }

    while (!audio_packets.empty()) {
        AVPacket *packet = audio_packets.front();
        av_packet_free(&packet);
        audio_packets.pop();
    }

    video_playing.clear();
}

bool PlayerState::next_video() {
    if (!videos_queue.empty()) {
        const std::string path = std::move(videos_queue.front());
        videos_queue.pop_front();
        return switch_video(path);
    }
    if (loop && !video_playing.empty())
        return switch_video(std::string(video_playing));
    video_playing.clear();
    return false;
}

bool PlayerState::switch_video(const std::string &path) {
    free_video();
    video_stream_id = -1;
    audio_stream_id = -1;
    video_position = audio_position = skip_video_to = skip_audio_to = no_position;

    if (avformat_open_input(&format, path.c_str(), nullptr, nullptr) != 0 || avformat_find_stream_info(format, nullptr) < 0) {
        LOG_ERROR("Cannot open video: {}", path);
        free_video();
        return false;
    }
    video_playing = path;

    video_stream_id = av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    audio_stream_id = av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);

    if (video_stream_id >= 0) {
        AVStream *video_stream = format->streams[video_stream_id];
        const AVCodec *video_codec = avcodec_find_decoder(video_stream->codecpar->codec_id);
        video_context = avcodec_alloc_context3(video_codec);
        avcodec_parameters_to_context(video_context, video_stream->codecpar);
        avcodec_open2(video_context, video_codec, nullptr);
    }

    if (audio_stream_id >= 0) {
        AVStream *audio_stream = format->streams[audio_stream_id];
        const AVCodec *audio_codec = avcodec_find_decoder(audio_stream->codecpar->codec_id);
        audio_context = avcodec_alloc_context3(audio_codec);
        avcodec_parameters_to_context(audio_context, audio_stream->codecpar);
        avcodec_open2(audio_context, audio_codec, nullptr);
    }
    return true;
}

bool PlayerState::resume(const std::string &path, int64_t video, int64_t audio) {
    if (!switch_video(path))
        return false;
    const int32_t stream = video_stream_id >= 0 && video != no_position ? video_stream_id : audio_stream_id;
    const int64_t position = stream == video_stream_id ? video : audio;
    if (stream < 0 || position == no_position)
        return true; // nothing of it was shown yet

    // A second earlier: the index knows the order of decoding, the position is one of showing. Without an index it is read from the
    // beginning, which only takes longer.
    const int64_t second = av_rescale_q(1, AVRational{ 1, 1 }, format->streams[stream]->time_base);
    if (av_seek_frame(format, stream, position - second, AVSEEK_FLAG_BACKWARD) < 0)
        LOG_WARN("No index in the video {}, it is read from its beginning", path);
    video_position = skip_video_to = video;
    audio_position = skip_audio_to = audio;
    return true;
}

// True for what was given out before the state was saved.
static bool already_given(int64_t position, int64_t &skip_to) {
    if (skip_to == PlayerState::no_position)
        return false;
    if (position != PlayerState::no_position && position <= skip_to)
        return true;
    skip_to = PlayerState::no_position;
    return false;
}

bool PlayerState::next_packet(int32_t stream_id) {
    std::queue<AVPacket *> &this_queue = stream_id == video_stream_id ? video_packets : audio_packets;
    std::queue<AVPacket *> &other_queue = stream_id != video_stream_id ? video_packets : audio_packets;

    while (true) {
        if (!this_queue.empty()) {
            AVPacket *this_packet = this_queue.front();
            this_queue.pop();

            if (stream_id == video_stream_id) {
                int err = avcodec_send_packet(video_context, this_packet);
                assert(err == 0);
            }

            if (stream_id == audio_stream_id) {
                int err = avcodec_send_packet(audio_context, this_packet);
                assert(err == 0);
            }

            av_packet_free(&this_packet);
            return true;
        }

        AVPacket *packet = av_packet_alloc();
        if (av_read_frame(format, packet) != 0) {
            av_packet_free(&packet);
            return false;
        }

        if (packet->stream_index == stream_id) {
            this_queue.push(packet);
        } else {
            other_queue.push(packet);
        }
    }
}

std::vector<int16_t> PlayerState::receive_audio() {
    if (audio_stream_id < 0)
        return {};

    if (video_playing.empty())
        return {};

    AVFrame *frame = av_frame_alloc();
    std::vector<int16_t> data;
    bool switched = false;
    while (true) {
        int error = avcodec_receive_frame(audio_context, frame);

        if (error == AVERROR(EAGAIN) && next_packet(audio_stream_id))
            continue;

        if (error != 0) {
            // one that gives nothing even from its beginning is not begun for ever
            if (switched || !next_video() || audio_stream_id < 0) {
                if (switched)
                    video_playing.clear();
                break;
            }
            switched = true;
            continue;
        }

        if (already_given(frame->best_effort_timestamp, skip_audio_to))
            continue;
        audio_position = frame->best_effort_timestamp;

        LOG_WARN_IF(frame->format != AV_SAMPLE_FMT_FLTP, "Unknown audio format {}.", frame->format);

        last_channels = frame->ch_layout.nb_channels;
        last_sample_count = frame->nb_samples;
        last_sample_rate = frame->sample_rate;

        data.resize(frame->nb_samples * frame->ch_layout.nb_channels);

        for (int a = 0; a < frame->nb_samples; a++) {
            for (int b = 0; b < frame->ch_layout.nb_channels; b++) {
                auto *frame_data = reinterpret_cast<float *>(frame->data[b]);
                float current_sample = frame_data[a];
                int16_t pcm_sample = current_sample * INT16_MAX;

                data[a * frame->ch_layout.nb_channels + b] = pcm_sample;
            }
        }

        break;
    }

    av_frame_free(&frame);
    return data;
}

std::vector<uint8_t> PlayerState::receive_video() {
    if (video_stream_id < 0)
        return {};

    if (video_playing.empty())
        return {};

    AVFrame *frame = av_frame_alloc();
    std::vector<uint8_t> data;
    bool switched = false;
    while (true) {
        int error = avcodec_receive_frame(video_context, frame);

        if (error == AVERROR(EAGAIN) && next_packet(video_stream_id))
            continue;

        if (error != 0) {
            if (switched || !next_video() || video_stream_id < 0) {
                if (switched)
                    video_playing.clear();
                break;
            }
            switched = true;
            continue;
        }

        if (already_given(frame->best_effort_timestamp, skip_video_to))
            continue;
        video_position = frame->best_effort_timestamp;
        last_timestamp = frame->best_effort_timestamp;

        data.resize(H264DecoderState::buffer_size(
            { { static_cast<uint32_t>(video_context->width), static_cast<uint32_t>(video_context->height) } }));
        copy_yuv_data_from_frame(frame, data.data(), frame->width, frame->height, false);

        break;
    }

    av_frame_free(&frame);
    return data;
}

void PlayerState::queue(const std::string &path) {
    if (fs_utils::is_there(path)) {
        LOG_INFO("Queued video: '{}'.", path);
        if (video_playing.empty())
            switch_video(path);
        else
            videos_queue.push_back(path);
    } else {
        LOG_INFO("Cannot find video: {}", path);
    }
}

PlayerState::~PlayerState() {
    free_video();

    video_playing.clear();
    videos_queue = {};
}
