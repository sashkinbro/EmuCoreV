// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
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

// Host stand-in for the parts of libswresample the NGS code uses (the real library is not built for the host).
// Only what the benchmark feeds it is implemented: interleaved S16 / float, mono or stereo, linear resampling.
// It is NOT an oracle for libswresample; it only gives the benchmark a conversion of comparable cost and a
// deterministic result, so before/after runs of the NGS code can be compared.
extern "C" {
#include <libavutil/channel_layout.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
}

#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

struct SwrContext {
    int in_channels = 2;
    int out_channels = 2;
    int in_rate = 48000;
    int out_rate = 48000;
    AVSampleFormat in_fmt = AV_SAMPLE_FMT_S16;
    AVSampleFormat out_fmt = AV_SAMPLE_FMT_FLT;
    double position = 0.0;
};

extern "C" {

int swr_alloc_set_opts2(SwrContext **ps, const AVChannelLayout *out_ch_layout, enum AVSampleFormat out_sample_fmt, int out_sample_rate,
    const AVChannelLayout *in_ch_layout, enum AVSampleFormat in_sample_fmt, int in_sample_rate, int, void *) {
    SwrContext *s = new SwrContext();
    s->in_channels = in_ch_layout->nb_channels;
    s->out_channels = out_ch_layout->nb_channels;
    s->in_rate = in_sample_rate;
    s->out_rate = out_sample_rate;
    s->in_fmt = in_sample_fmt;
    s->out_fmt = out_sample_fmt;
    *ps = s;
    return 0;
}

int swr_init(SwrContext *) {
    return 0;
}

void swr_free(SwrContext **s) {
    delete *s;
    *s = nullptr;
}

int swr_get_out_samples(SwrContext *s, int in_samples) {
    if (s->in_rate == s->out_rate)
        return in_samples;
    return static_cast<int>(static_cast<int64_t>(in_samples) * s->out_rate / s->in_rate) + 2;
}

int64_t swr_get_delay(SwrContext *, int64_t) {
    return 0;
}

int swr_convert(SwrContext *s, uint8_t *const *out, int out_count, const uint8_t *const *in, int in_count) {
    const auto sample_at = [&](const int frame, const int channel) -> float {
        const int c = s->in_channels == 1 ? 0 : channel;
        if (s->in_fmt == AV_SAMPLE_FMT_S16)
            return static_cast<float>(reinterpret_cast<const int16_t *>(in[0])[frame * s->in_channels + c]) * (1.0f / 32768.0f);
        return reinterpret_cast<const float *>(in[0])[frame * s->in_channels + c];
    };
    float *dest = reinterpret_cast<float *>(out[0]);
    if (s->in_rate == s->out_rate) {
        const int n = in_count < out_count ? in_count : out_count;
        for (int i = 0; i < n; i++)
            for (int c = 0; c < s->out_channels; c++)
                dest[i * s->out_channels + c] = sample_at(i, c);
        return n;
    }
    const double step = static_cast<double>(s->in_rate) / s->out_rate;
    int produced = 0;
    while (produced < out_count) {
        const int i0 = static_cast<int>(s->position);
        if (i0 + 1 >= in_count)
            break;
        const float frac = static_cast<float>(s->position - i0);
        for (int c = 0; c < s->out_channels; c++)
            dest[produced * s->out_channels + c] = sample_at(i0, c) * (1.0f - frac) + sample_at(i0 + 1, c) * frac;
        produced++;
        s->position += step;
    }
    s->position -= in_count - 1;
    if (s->position < 0.0)
        s->position = 0.0;
    return produced;
}

} // extern "C"
