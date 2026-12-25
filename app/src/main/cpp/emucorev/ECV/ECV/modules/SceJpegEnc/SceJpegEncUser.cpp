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

#include <module/module.h>

#include <codec/state.h>
#include <codec/types.h>

#include <cstring>
#include <vector>

#include <util/tracy.h>
TRACY_MODULE_NAME(SceJpegEncUser);

struct SceJpegEncoderContext {
    int32_t inWidth;
    int32_t inHeight;
    int32_t pixelFormat;
    Ptr<uint8_t> outBuffer;
    uint32_t outSize;
    SceJpegEncoderInitParamOption option;

    // Region of the input image that is encoded (sceJpegEncoderSetValidRegion); defaults to inWidth x inHeight.
    int32_t validWidth;
    int32_t validHeight;

    int32_t compressRatio;
    int32_t headerMode;
};

static int sceJpegEncoderInitImpl(SceJpegEncoderContext *context, int32_t inWidth, int32_t inHeight, int32_t pixelFormat, Ptr<uint8_t> outBuffer, uint32_t outSize, SceJpegEncoderInitParamOption option = SCE_JPEGENC_INIT_PARAM_OPTION_NONE) {
    // planes of 4:2:0 or 4:2:2, with or without the conversion from colours (0x10); measured, program twin21
    const int32_t planes = pixelFormat & ~SCE_JPEGENC_PIXEL_CSC;
    if (planes != SCE_JPEGENC_PIXEL_YCBCR420 && planes != SCE_JPEGENC_PIXEL_YCBCR422)
        return SCE_JPEGENC_ERROR_INVALID_PIXELFORMAT;

    context->inWidth = inWidth;
    context->inHeight = inHeight;
    context->pixelFormat = pixelFormat;
    context->outBuffer = outBuffer;
    context->outSize = outSize;
    context->option = option;

    context->validWidth = inWidth;
    context->validHeight = inHeight;

    context->compressRatio = 64;
    context->headerMode = SCE_JPEGENC_HEADER_MODE_JPEG;

    return 0;
}

EXPORT(int, sceJpegEncoderCsc, SceJpegEncoderContext *context, Ptr<uint8_t> outBuffer, Ptr<uint8_t> inBuffer, int32_t inPitch, int32_t inPixelFormat) {
    TRACY_FUNC(sceJpegEncoderCsc, context, outBuffer, inBuffer, inPitch, inPixelFormat);
    auto inBufferData = inBuffer.get(emuenv.mem);
    auto outBufferData = outBuffer.get(emuenv.mem);

    if (!(context->pixelFormat & SCE_JPEGENC_PIXEL_CSC))
        return SCE_JPEGENC_ERROR_INVALID_PIXELFORMAT;

    DecoderColorSpace color_space = COLORSPACE_UNKNOWN;
    bool is_bgra;

    switch (context->pixelFormat & 0xF) {
    case SCE_JPEGENC_PIXEL_YCBCR422:
        color_space = COLORSPACE_YUV422P;
        break;
    case SCE_JPEGENC_PIXEL_YCBCR420:
        color_space = COLORSPACE_YUV420P;
        break;
    default:
        return SCE_JPEGENC_ERROR_INVALID_PIXELFORMAT;
    }

    switch (inPixelFormat) {
    case SCE_JPEGENC_PIXEL_RGBA8888:
        is_bgra = false;
        break;
    case SCE_JPEGENC_PIXEL_BGRA8888:
        is_bgra = true;
        break;
    default:
        return SCE_JPEGENC_ERROR_INVALID_PIXELFORMAT;
    }

    convert_rgb_to_yuv(inBufferData, outBufferData, context->inWidth, context->inHeight, color_space, is_bgra, inPitch);

    return 0;
}

EXPORT(int, sceJpegEncoderEncode, SceJpegEncoderContext *context, Ptr<uint8_t> inBuffer) {
    TRACY_FUNC(sceJpegEncoderEncode, context, inBuffer);

    auto inBufferData = inBuffer.get(emuenv.mem);
    auto outBufferData = context->outBuffer.get(emuenv.mem);

    int width = context->inWidth;
    int height = context->inHeight;

    DecoderColorSpace color_space = COLORSPACE_UNKNOWN;

    switch (context->pixelFormat & 0xF) {
    case SCE_JPEGENC_PIXEL_YCBCR422:
        color_space = COLORSPACE_YUV422P;
        break;
    case SCE_JPEGENC_PIXEL_YCBCR420:
        color_space = COLORSPACE_YUV420P;
        break;
    default:
        return SCE_JPEGENC_ERROR_INVALID_PIXELFORMAT;
    }

    // Encode only the valid region: crop the planar input (rows are inWidth wide) into a tight buffer.
    std::vector<uint8_t> cropped;
    if (context->validWidth != width || context->validHeight != height) {
        const bool is422 = color_space == COLORSPACE_YUV422P;
        const int32_t cw = (width + 1) / 2, ch = is422 ? height : (height + 1) / 2;
        const int32_t vw = context->validWidth, vh = context->validHeight;
        const int32_t vcw = (vw + 1) / 2, vch = is422 ? vh : (vh + 1) / 2;
        cropped.resize(static_cast<size_t>(vw) * vh + 2 * static_cast<size_t>(vcw) * vch);
        uint8_t *dst = cropped.data();
        const uint8_t *src = inBufferData;
        for (int32_t y = 0; y < vh; y++, dst += vw)
            memcpy(dst, src + static_cast<size_t>(y) * width, vw);
        src += static_cast<size_t>(width) * height;
        for (int plane = 0; plane < 2; plane++) {
            for (int32_t y = 0; y < vch; y++, dst += vcw)
                memcpy(dst, src + static_cast<size_t>(y) * cw, vcw);
            src += static_cast<size_t>(cw) * ch;
        }
        inBufferData = cropped.data();
        width = vw;
        height = vh;
    }

    uint32_t size = convert_yuv_to_jpeg(inBufferData, outBufferData, width, height, context->outSize, color_space, context->compressRatio);

    if (size == -1) {
        return SCE_JPEGENC_ERROR_INSUFFICIENT_BUFFER;
    }

    return size;
}

EXPORT(int, sceJpegEncoderEnd, SceJpegEncoderContext *context) {
    TRACY_FUNC(sceJpegEncoderEnd, context);
    return 0;
}

EXPORT(int, sceJpegEncoderGetContextSize) {
    TRACY_FUNC(sceJpegEncoderGetContextSize);
    static_assert(sizeof(SceJpegEncoderContext) <= 0x180);
    return 0x180; // measured, program twin21
}

EXPORT(int, sceJpegEncoderInit, SceJpegEncoderContext *context, int32_t inWidth, int32_t inHeight, int32_t pixelFormat, Ptr<uint8_t> outBuffer, uint32_t outSize) {
    TRACY_FUNC(sceJpegEncoderInit, context, inWidth, inHeight, pixelFormat, outBuffer, outSize);
    return sceJpegEncoderInitImpl(context, inWidth, inHeight, pixelFormat, outBuffer, outSize, SCE_JPEGENC_INIT_PARAM_OPTION_NONE);
}

EXPORT(int, sceJpegEncoderInitWithParam, SceJpegEncoderContext *context, SceJpegEncoderInitParam *initParam) {
    TRACY_FUNC(sceJpegEncoderInitWithParam, context, initParam);
    return sceJpegEncoderInitImpl(context, initParam->inWidth, initParam->inHeight, initParam->pixelFormat, initParam->outBuffer, initParam->outSize, initParam->option);
}

EXPORT(int, sceJpegEncoderSetCompressionRatio, SceJpegEncoderContext *context, int32_t ratio) {
    TRACY_FUNC(sceJpegEncoderSetCompressionRatio, context, ratio);
    if (ratio < 0 || ratio > 255) {
        return SCE_JPEGENC_ERROR_INVALID_COMPRATIO;
    }
    context->compressRatio = ratio;
    return 0;
}

EXPORT(int, sceJpegEncoderSetHeaderMode, SceJpegEncoderContext *context, int32_t mode) {
    TRACY_FUNC(sceJpegEncoderSetHeaderMode, context, mode);
    if (mode != SCE_JPEGENC_HEADER_MODE_JPEG && mode != SCE_JPEGENC_HEADER_MODE_MJPEG) {
        return SCE_JPEGENC_ERROR_INVALID_HEADER_MODE;
    } else if (mode == SCE_JPEGENC_HEADER_MODE_MJPEG) {
        return STUBBED("SCE_JPEGENC_HEADER_MODE_MJPEG is not supported");
    }
    context->headerMode = mode;
    return 0;
}

EXPORT(int, sceJpegEncoderSetOutputAddr, SceJpegEncoderContext *context, Ptr<uint8_t> outBuffer, uint32_t outSize) {
    TRACY_FUNC(sceJpegEncoderSetOutputAddr, context, outBuffer, outSize);
    context->outBuffer = outBuffer;
    context->outSize = outSize;
    return 0;
}

EXPORT(int, sceJpegEncoderSetValidRegion, SceJpegEncoderContext *context, int32_t inWidth, int32_t inHeight) {
    TRACY_FUNC(sceJpegEncoderSetValidRegion, context, inWidth, inHeight);
    if (!context)
        return SCE_JPEGENC_ERROR_INVALID_POINTER;
    // The valid region is a sub-rectangle of the image the encoder was initialised with.
    if (inWidth <= 0 || inHeight <= 0 || inWidth > context->inWidth || inHeight > context->inHeight)
        return SCE_JPEGENC_ERROR_IMAGE_SIZE;
    context->validWidth = inWidth;
    context->validHeight = inHeight;
    return 0;
}
