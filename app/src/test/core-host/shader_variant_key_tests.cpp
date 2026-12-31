// Host tests for the Vulkan shader module identity: every Hints field that shader::convert_gxp reads
// must change the key of the stage that reads it.
#include <gtest/gtest.h>

#include <map>

#include <renderer/fetch_variant.h>
#include <renderer/shader_variant.h>

#include <vector>

namespace {

shader::Hints make_hints(const std::vector<SceGxmVertexAttribute> *attributes) {
    shader::Hints hints{};
    hints.attributes = attributes;
    hints.color_format = SCE_GXM_COLOR_FORMAT_U8U8U8U8_ABGR;
    for (auto &format : hints.vertex_textures)
        format = SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR;
    for (auto &format : hints.fragment_textures)
        format = SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR;
    return hints;
}

std::vector<SceGxmVertexAttribute> make_attributes() {
    SceGxmVertexAttribute a{};
    a.streamIndex = 0;
    a.offset = 0;
    a.format = SCE_GXM_ATTRIBUTE_FORMAT_F32;
    a.componentCount = 3;
    a.regIndex = 0;
    SceGxmVertexAttribute b = a;
    b.regIndex = 4;
    b.format = SCE_GXM_ATTRIBUTE_FORMAT_U8N;
    b.componentCount = 4;
    return { a, b };
}

std::vector<uint8_t> key(bool is_vertex, const shader::Hints &hints, uint32_t used = 0x3, bool maskupdate = false) {
    return renderer::vulkan_shader_variant_key_bytes(is_vertex, hints, used, maskupdate);
}

} // namespace

TEST(ShaderVariantKey, IdenticalInputsGiveIdenticalKeys) {
    const auto attributes = make_attributes();
    const auto hints = make_hints(&attributes);
    EXPECT_EQ(key(true, hints), key(true, hints));
    EXPECT_EQ(key(false, hints), key(false, hints));
}

TEST(ShaderVariantKey, StageAndMaskUpdateAreDistinguished) {
    const auto attributes = make_attributes();
    const auto hints = make_hints(&attributes);
    EXPECT_NE(key(true, hints), key(false, hints));
    EXPECT_NE(key(false, hints, 0x3, false), key(false, hints, 0x3, true));
    EXPECT_NE(key(true, hints, 0x3, false), key(true, hints, 0x3, true));
}

TEST(ShaderVariantKey, FragmentKeyCoversEveryFragmentHint) {
    const auto attributes = make_attributes();
    const auto base = make_hints(&attributes);
    const auto reference = key(false, base);

    auto h = base;
    h.color_format = SCE_GXM_COLOR_FORMAT_U8_A;
    EXPECT_NE(key(false, h), reference) << "color_format";

    h = base;
    h.raw_color_attachment_input = true;
    EXPECT_NE(key(false, h), reference) << "raw_color_attachment_input";

    h = base;
    h.vertex_output_mask = 0x5;
    EXPECT_NE(key(false, h), reference) << "vertex_output_mask";

    // each used texture slot contributes its own format
    for (uint32_t slot = 0; slot < 2; ++slot) {
        h = base;
        h.fragment_textures[slot] = SCE_GXM_TEXTURE_FORMAT_F32_R;
        EXPECT_NE(key(false, h), reference) << "fragment_textures[" << slot << "]";
    }
}

TEST(ShaderVariantKey, VertexKeyCoversEveryVertexHint) {
    const auto attributes = make_attributes();
    const auto base = make_hints(&attributes);
    const auto reference = key(true, base);

    for (uint32_t slot = 0; slot < 2; ++slot) {
        auto h = base;
        h.vertex_textures[slot] = SCE_GXM_TEXTURE_FORMAT_F16_R;
        EXPECT_NE(key(true, h), reference) << "vertex_textures[" << slot << "]";
    }

    auto changed = attributes;
    changed[1].regIndex = 8;
    auto h = make_hints(&changed);
    EXPECT_NE(key(true, h), reference) << "attribute regIndex";

    changed = attributes;
    changed[0].format = SCE_GXM_ATTRIBUTE_FORMAT_S16;
    h = make_hints(&changed);
    EXPECT_NE(key(true, h), reference) << "attribute format";

    changed = attributes;
    changed[0].componentCount = 4;
    h = make_hints(&changed);
    EXPECT_NE(key(true, h), reference) << "attribute componentCount";

    changed = attributes;
    changed.pop_back();
    h = make_hints(&changed);
    EXPECT_NE(key(true, h), reference) << "attribute count";

    h = make_hints(nullptr);
    EXPECT_NE(key(true, h), reference) << "attributes absent";
    const std::vector<SceGxmVertexAttribute> empty;
    EXPECT_NE(key(true, make_hints(&empty)), key(true, h)) << "empty vs absent";
}

// The compute shader of a vertex program that stores reads all attributes itself: it is another module, and there the place of an attribute
// counts also where the vertex shader leaves it to the vertex input
TEST(ShaderVariantKey, TheComputeShaderOfAVertexProgramIsAnotherModule) {
    const auto attributes = make_attributes();
    const std::vector<SceGxmVertexStream> streams(4, SceGxmVertexStream{ 32, 0 });
    auto h = make_hints(&attributes);
    h.vertex_streams = &streams;
    const auto vertex = key(true, h);
    h.vertices_computed = true;
    const auto computed = key(true, h);
    EXPECT_NE(vertex, computed);

    auto moved = attributes;
    moved[0].offset += 4;
    h.attributes = &moved;
    EXPECT_NE(key(true, h), computed);

    h.attributes = &attributes;
    const std::vector<SceGxmVertexStream> wider(4, SceGxmVertexStream{ 64, 0 });
    h.vertex_streams = &wider;
    EXPECT_NE(key(true, h), computed);
}

TEST(ShaderVariantKey, UnusedStateDoesNotSplitTheCache) {
    const auto attributes = make_attributes();
    const auto base = make_hints(&attributes);

    // textures the program never samples
    auto h = base;
    h.fragment_textures[5] = SCE_GXM_TEXTURE_FORMAT_F32_R;
    h.vertex_textures[7] = SCE_GXM_TEXTURE_FORMAT_F32_R;
    EXPECT_EQ(key(false, h), key(false, base));
    EXPECT_EQ(key(true, h), key(true, base));

    // textures of the other stage
    h = base;
    h.vertex_textures[0] = SCE_GXM_TEXTURE_FORMAT_F32_R;
    EXPECT_EQ(key(false, h), key(false, base));
    h = base;
    h.fragment_textures[0] = SCE_GXM_TEXTURE_FORMAT_F32_R;
    EXPECT_EQ(key(true, h), key(true, base));

    // fragment-only hints do not affect vertex keys and vice versa
    h = base;
    h.color_format = SCE_GXM_COLOR_FORMAT_U8_A;
    h.raw_color_attachment_input = true;
    h.vertex_output_mask = 1;
    EXPECT_EQ(key(true, h), key(true, base));
    auto other = attributes;
    other[0].regIndex = 9;
    EXPECT_EQ(key(false, make_hints(&other)), key(false, base));

    // attribute fields the recompiler never reads
    other = attributes;
    other[0].streamIndex = 3;
    other[0].offset = 12;
    EXPECT_EQ(key(true, make_hints(&other)), key(true, base));
}

TEST(ShaderVariantKey, UsedTextureMaskIsPartOfTheKey) {
    const auto attributes = make_attributes();
    const auto hints = make_hints(&attributes);
    EXPECT_NE(key(false, hints, 0x1), key(false, hints, 0x3));
}

TEST(ShaderVariantKey, EquivalentTextureFormatsShareKey) {
    const auto attributes = make_attributes();
    const auto base = make_hints(&attributes);
    const auto ref = key(false, base);

    for (SceGxmTextureFormat eq : {
             SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_RGBA,
             SCE_GXM_TEXTURE_FORMAT_UBC1_ABGR,
             SCE_GXM_TEXTURE_FORMAT_UBC3_ABGR,
             SCE_GXM_TEXTURE_FORMAT_U4U4U4U4_ABGR,
         }) {
        auto h = base;
        h.fragment_textures[0] = eq;
        EXPECT_EQ(key(false, h), ref);
    }

    for (SceGxmTextureFormat diff : {
             SCE_GXM_TEXTURE_FORMAT_U8_R,
             SCE_GXM_TEXTURE_FORMAT_F16_R,
         }) {
        auto h = base;
        h.fragment_textures[0] = diff;
        EXPECT_NE(key(false, h), ref);
    }

    auto f2gr = base;
    f2gr.fragment_textures[0] = SCE_GXM_TEXTURE_FORMAT_F32F32_GR;
    auto f2abgr = base;
    f2abgr.fragment_textures[0] = SCE_GXM_TEXTURE_FORMAT_F32F32_GRGR;
    EXPECT_NE(key(false, f2gr), key(false, f2abgr));
}

TEST(ShaderVariantKey, EquivalentColorSwizzlesShareFragmentKey) {
    const auto attributes = make_attributes();
    const auto base = make_hints(&attributes);
    const auto ref = key(false, base);

    for (SceGxmColorFormat eq : {
             SCE_GXM_COLOR_FORMAT_U8U8U8U8_BGRA,
             SCE_GXM_COLOR_FORMAT_U8U8U8U8_ARGB,
             SCE_GXM_COLOR_FORMAT_U8U8U8U8_RGBA,
         }) {
        auto h = base;
        h.color_format = eq;
        EXPECT_EQ(key(false, h), ref);
    }

    for (SceGxmColorFormat diff : {
             SCE_GXM_COLOR_FORMAT_U8_A,
             SCE_GXM_COLOR_FORMAT_F16F16F16F16_ABGR,
             SCE_GXM_COLOR_FORMAT_U5U6U5_RGB,
         }) {
        auto h = base;
        h.color_format = diff;
        EXPECT_NE(key(false, h), ref);
    }
}

// the key of the per-draw lookup must split the variants exactly where the bytes of the shader identity do
TEST(ShaderVariantKey, FragmentKeyOfADrawSplitsWhereTheIdentitySplits) {
    std::vector<shader::Hints> variants;
    const auto base = make_hints(nullptr);
    for (const auto texture : { SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_RGBA, SCE_GXM_TEXTURE_FORMAT_U8_R, SCE_GXM_TEXTURE_FORMAT_F16_R }) {
        for (const auto color : { SCE_GXM_COLOR_FORMAT_U8U8U8U8_ABGR, SCE_GXM_COLOR_FORMAT_U8U8U8U8_BGRA, SCE_GXM_COLOR_FORMAT_U8_A, SCE_GXM_COLOR_FORMAT_U5U6U5_RGB }) {
            for (uint32_t bits = 0; bits < 32 * 5; ++bits) {
                auto h = base;
                h.fragment_textures[0] = texture;
                h.color_format = color;
                h.raw_color_attachment_input = bits & 1;
                h.ms_color_input = bits & 2;
                h.fetch_as_one = bits & 4;
                h.vertex_output_mask = (bits & 8) ? 0x3u : 0xFFFFFFFFu;
                h.sampler_casts = bits & 16;
                const uint32_t lift = bits >> 5;
                h.fetch_as_blend = lift == 1 || lift == 2 || lift == 4;
                h.fetch_watched = lift == 2;
                h.fetch_as_zero = lift == 3;
                h.fetch_slope = lift == 4;
                variants.push_back(h);
            }
        }
    }
    const Sha256Hash program{ 1, 2, 3 };
    for (const uint32_t mask : { 0u, 1u }) {
        for (const auto &a : variants) {
            for (const auto &b : variants) {
                const renderer::FragmentVariantKey first(program, a, mask), second(program, b, mask);
                const bool same = renderer::vulkan_shader_variant_key_bytes(false, a, mask, false) == renderer::vulkan_shader_variant_key_bytes(false, b, mask, false);
                ASSERT_EQ(first == second, same);
                if (same)
                    ASSERT_EQ(renderer::FragmentVariantKey::Hash{}(first), renderer::FragmentVariantKey::Hash{}(second));
            }
        }
    }
    EXPECT_FALSE(renderer::FragmentVariantKey(program, base, 1) == renderer::FragmentVariantKey(program, base, 3));
    EXPECT_FALSE(renderer::FragmentVariantKey(program, base, 1) == renderer::FragmentVariantKey(Sha256Hash{ 9 }, base, 1));
}

// Two formats with one identity share a module, so their texels must have the same range: a wrong pair would drop the
// saturation of a value that needs it.
TEST(FragmentVariantKey, FormatsOfOneIdentityHaveOneRange) {
    std::map<uint32_t, shader::TexelRange> ranges;
    for (uint32_t base = 0; base < 0xA0; base++) {
        const auto format = static_cast<SceGxmTextureFormat>(base << 24);
        const shader::TexelRange range = shader::texel_range(format);
        EXPECT_EQ(ranges.emplace(renderer::canonical_texture_hint_key(format), range).first->second, range) << "base format " << std::hex << (base << 24);
    }
}

// The pipeline identity names the texture formats only where the program depends on them.
TEST(FragmentFormatKey, OnlyWhatTheProgramDependsOn) {
    using renderer::fragment_format_key;
    SceGxmTextureFormat t[SCE_GXM_MAX_TEXTURE_UNITS];
    std::fill(std::begin(t), std::end(t), SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR);
    EXPECT_EQ(fragment_format_key(0xFFFF, 0xFFFF, 0, t), 0u);
    t[3] = SCE_GXM_TEXTURE_FORMAT_F16F16F16F16_ABGR;
    EXPECT_EQ(fragment_format_key(0, 0, 0, t), 0u);
    EXPECT_EQ(fragment_format_key(1 << 2, 1 << 2, 0, t), 0u);
    EXPECT_EQ(fragment_format_key(0, 1 << 3, 0, t), 0u); // four components either way
    const uint64_t f16 = fragment_format_key(1 << 3, 1 << 3, 0, t);
    EXPECT_NE(f16, 0u);
    t[3] = SCE_GXM_TEXTURE_FORMAT_U8_R;
    const uint64_t one = fragment_format_key(0, 1 << 3, 0, t);
    EXPECT_NE(one, 0u);
    EXPECT_NE(one, f16);
    t[3] = SCE_GXM_TEXTURE_FORMAT_F16_R;
    EXPECT_EQ(fragment_format_key(0, 1 << 3, 0, t), one); // the type is not looked at
    EXPECT_NE(fragment_format_key(1 << 3, 1 << 3, 0, t), one);
    // the range of the texels makes another module: within [0, 1], within a half, anything
    const uint64_t half = fragment_format_key(0, 0, 1 << 3, t);
    EXPECT_NE(half, 0u);
    t[3] = SCE_GXM_TEXTURE_FORMAT_X8U24_SD;
    EXPECT_EQ(fragment_format_key(0, 0, 1 << 3, t), half);
    t[3] = SCE_GXM_TEXTURE_FORMAT_UBC3_ABGR;
    EXPECT_EQ(fragment_format_key(0, 0, 1 << 3, t), 0u);
    t[3] = SCE_GXM_TEXTURE_FORMAT_F32_R;
    EXPECT_EQ(fragment_format_key(0, 0, 0, t), 0u);
    const uint64_t wide = fragment_format_key(0, 0, 1 << 3, t);
    EXPECT_NE(wide, 0u);
    EXPECT_NE(wide, half);
    EXPECT_NE(fragment_format_key(0, 1 << 3, 1 << 3, t), wide);
    // another unit
    t[3] = SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR;
    t[4] = SCE_GXM_TEXTURE_FORMAT_U8_R;
    EXPECT_NE(fragment_format_key(0, (1 << 3) | (1 << 4), 0, t), one);
}

// A draw of a multisampled scene that the blend unit does runs once for a pixel, like on the console (its programs blend in a phase of their
// own): Killzone's smoke and light ran for each sample, one pair of triangles after the other.
TEST(ShaderVariantKey, ABlendedDrawOfAMultisampledSceneReadsNoSamples) {
    for (bool shader::Hints::*const lifted : { &shader::Hints::fetch_as_one, &shader::Hints::fetch_as_blend, &shader::Hints::fetch_as_zero }) {
        shader::Hints hints{};
        hints.*lifted = true;
        renderer::settle_fetch_hints(hints, true, true);
        EXPECT_TRUE(hints.*lifted);
        EXPECT_FALSE(hints.ms_color_input);
        EXPECT_EQ(hints.fetch_as_one + hints.fetch_as_blend + hints.fetch_as_zero, 1);
    }
    shader::Hints reads{};
    renderer::settle_fetch_hints(reads, true, true);
    EXPECT_TRUE(reads.ms_color_input) << "what reads the attachment reads its samples";
    renderer::settle_fetch_hints(reads, true, false);
    EXPECT_FALSE(reads.ms_color_input);
}

TEST(ShaderVariantKey, OnlyWhatReadsAPlainColourIsBlended) {
    for (const bool multisampled : { false, true }) {
        shader::Hints raw{};
        raw.raw_color_attachment_input = raw.fetch_as_blend = raw.fetch_watched = raw.fetch_slope = true;
        renderer::settle_fetch_hints(raw, true, multisampled);
        EXPECT_FALSE(raw.fetch_as_blend || raw.fetch_watched || raw.fetch_slope) << "the raw bits are not a colour to the blend unit";
        EXPECT_EQ(raw.ms_color_input, multisampled);
        shader::Hints none{};
        none.fetch_as_one = none.fetch_as_blend = none.fetch_as_zero = true;
        renderer::settle_fetch_hints(none, false, multisampled);
        EXPECT_FALSE(none.fetch_as_one || none.fetch_as_blend || none.fetch_as_zero || none.ms_color_input);
        shader::Hints all{};
        all.fetch_as_one = all.fetch_as_blend = all.fetch_as_zero = all.fetch_watched = true;
        renderer::settle_fetch_hints(all, true, multisampled);
        EXPECT_TRUE(all.fetch_as_one);
        EXPECT_FALSE(all.fetch_as_blend || all.fetch_as_zero || all.fetch_watched) << "one of them, not two";
    }
}
