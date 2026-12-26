// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <emucorev/paf/sprite_renderer.h>
#include <GLES3/gl32.h>
#include <algorithm>
#include <stdexcept>
#include <string>
#include <unordered_map>

namespace emucorev::paf {
namespace {
GLuint shader(GLenum kind, const char* source) {
    const auto value = glCreateShader(kind);
    glShaderSource(value, 1, &source, nullptr);
    glCompileShader(value);
    GLint ok = 0;
    glGetShaderiv(value, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        GLint size = 0;
        glGetShaderiv(value, GL_INFO_LOG_LENGTH, &size);
        std::string detail(std::max(1, size), '\0');
        glGetShaderInfoLog(value, size, nullptr, detail.data());
        glDeleteShader(value);
        throw std::runtime_error("Sprite shader: " + detail);
    }
    return value;
}
}
struct SpriteRenderer::Impl {
    GLuint program = 0, vao = 0, quad_program = 0;
    GLint canvas = -1, rectangle = -1, uv_rectangle = -1, tint = -1;
    GLint quad_canvas = -1, quad_position = -1, quad_uv = -1, quad_tint = -1, quad_distance = -1;
    float canvas_w = 1.f, canvas_h = 1.f;
    float origin_x = 0.f, origin_y = 0.f;
    std::unordered_map<std::uint32_t, GLuint> textures;
    ~Impl() {
        for (const auto& [id, texture] : textures) glDeleteTextures(1, &texture);
        if (vao) glDeleteVertexArrays(1, &vao);
        if (program) glDeleteProgram(program);
        if (quad_program) glDeleteProgram(quad_program);
    }
};

SpriteRenderer::SpriteRenderer() : impl_(std::make_unique<Impl>()) {
    constexpr auto vertex = R"(#version 300 es
precision highp float;
uniform vec2 canvas;
uniform vec4 rectangle;
uniform vec4 uv_rectangle;
out vec2 uv;
void main() {
    vec2 unit = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1));
    uv = uv_rectangle.xy + unit * uv_rectangle.zw;
    vec2 pixel = rectangle.xy + unit * rectangle.zw;
    gl_Position = vec4(pixel.x / canvas.x * 2.0 - 1.0,
                       1.0 - pixel.y / canvas.y * 2.0, 0.0, 1.0);
})";
    constexpr auto fragment = R"(#version 300 es
precision highp float;
uniform sampler2D image;
uniform vec4 tint;
in vec2 uv;
out vec4 color;
void main() { color = texture(image, uv) * tint; }
)";
    const auto vs = shader(GL_VERTEX_SHADER, vertex);
    GLuint fs = 0;
    try { fs = shader(GL_FRAGMENT_SHADER, fragment); }
    catch (...) { glDeleteShader(vs); throw; }
    auto& p = *impl_;
    p.program = glCreateProgram();
    glAttachShader(p.program, vs);
    glAttachShader(p.program, fs);
    glLinkProgram(p.program);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(p.program, GL_LINK_STATUS, &ok);
    if (!ok) throw std::runtime_error("Cannot link sprite program");
    p.canvas = glGetUniformLocation(p.program, "canvas");
    p.rectangle = glGetUniformLocation(p.program, "rectangle");
    p.uv_rectangle = glGetUniformLocation(p.program, "uv_rectangle");
    p.tint = glGetUniformLocation(p.program, "tint");
    glUseProgram(p.program);
    glUniform1i(glGetUniformLocation(p.program, "image"), 0);
    glGenVertexArrays(1, &p.vao);
    constexpr auto quad_vertex = R"(#version 300 es
precision highp float;
uniform vec2 canvas;
uniform vec2 position[4];
uniform vec4 distance_to;
uniform vec2 quad_uv[4];
out vec2 uv;
void main() {
    uv = quad_uv[gl_VertexID];
    vec2 pixel = position[gl_VertexID];
    float w = distance_to[gl_VertexID];
    gl_Position = vec4((pixel.x / canvas.x * 2.0 - 1.0) * w,
                       (1.0 - pixel.y / canvas.y * 2.0) * w, 0.0, w);
})";
    const auto qvs = shader(GL_VERTEX_SHADER, quad_vertex);
    GLuint qfs = 0;
    try { qfs = shader(GL_FRAGMENT_SHADER, fragment); }
    catch (...) { glDeleteShader(qvs); throw; }
    p.quad_program = glCreateProgram();
    glAttachShader(p.quad_program, qvs);
    glAttachShader(p.quad_program, qfs);
    glLinkProgram(p.quad_program);
    glDeleteShader(qvs);
    glDeleteShader(qfs);
    glGetProgramiv(p.quad_program, GL_LINK_STATUS, &ok);
    if (!ok) throw std::runtime_error("Cannot link sprite quad program");
    p.quad_canvas = glGetUniformLocation(p.quad_program, "canvas");
    p.quad_position = glGetUniformLocation(p.quad_program, "position");
    p.quad_uv = glGetUniformLocation(p.quad_program, "quad_uv");
    p.quad_distance = glGetUniformLocation(p.quad_program, "distance_to");
    p.quad_tint = glGetUniformLocation(p.quad_program, "tint");
    glUseProgram(p.quad_program);
    glUniform1i(glGetUniformLocation(p.quad_program, "image"), 0);
    glUseProgram(p.program);
}
SpriteRenderer::~SpriteRenderer() = default;

void SpriteRenderer::upload(std::uint32_t id, unsigned width, unsigned height,
    std::span<const std::uint8_t> rgba) {
    if (!width || !height || width > 4096 || height > 4096
        || rgba.size() != std::size_t(width) * height * 4)
        throw std::invalid_argument("Invalid sprite RGBA image");
    auto& texture = impl_->textures[id];
    if (!texture) glGenTextures(1, &texture);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    if (glGetError() != GL_NO_ERROR) throw std::runtime_error("Cannot upload sprite image");
}
void SpriteRenderer::begin(float width, float height) {
    if (width <= 0 || height <= 0) throw std::invalid_argument("Invalid sprite canvas");
    const auto& p = *impl_;
    glUseProgram(p.program);
    glBindVertexArray(p.vao);
    glUniform2f(p.canvas, width, height);
    impl_->canvas_w = width;
    impl_->canvas_h = height;
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glActiveTexture(GL_TEXTURE0);
    impl_->origin_x = 0.f;
    impl_->origin_y = 0.f;
}
void SpriteRenderer::set_origin(float x, float y) noexcept {
    impl_->origin_x = x;
    impl_->origin_y = y;
}
void SpriteRenderer::set_additive_blend(bool additive) {
    if (additive) {
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE);
    } else {
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    }
}
bool SpriteRenderer::draw(std::uint32_t id, float x, float y, float width, float height,
    std::array<float, 4> tint) {
    return draw_patch(id, x, y, width, height, 0.f, 0.f, 1.f, 1.f, tint);
}

bool SpriteRenderer::draw_quad(std::uint32_t id, const std::array<std::array<float, 2>, 4>& position,
    const std::array<std::array<float, 2>, 4>& uv, std::array<float, 4> tint, std::array<float, 4> distance) {
    const auto& p = *impl_;
    const auto image = p.textures.find(id);
    if (image == p.textures.end()) return false;
    std::array<float, 8> pos{}, tex{};
    for (int i = 0; i < 4; ++i) {
        pos[i * 2] = position[i][0] + p.origin_x;
        pos[i * 2 + 1] = position[i][1] + p.origin_y;
        tex[i * 2] = uv[i][0];
        tex[i * 2 + 1] = uv[i][1];
    }
    glUseProgram(p.quad_program);
    glUniform2f(p.quad_canvas, p.canvas_w, p.canvas_h);
    glUniform2fv(p.quad_position, 4, pos.data());
    glUniform2fv(p.quad_uv, 4, tex.data());
    glUniform4fv(p.quad_distance, 1, distance.data());
    glUniform4fv(p.quad_tint, 1, tint.data());
    glBindTexture(GL_TEXTURE_2D, image->second);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glUseProgram(p.program);
    return true;
}

bool SpriteRenderer::draw_patch(std::uint32_t id, float x, float y, float width, float height,
    float u, float v, float uv_width, float uv_height, std::array<float, 4> tint) {
    const auto& p = *impl_;
    const auto image = p.textures.find(id);
    if (image == p.textures.end()) return false;
    glBindTexture(GL_TEXTURE_2D, image->second);
    glUniform4f(p.rectangle, x + p.origin_x, y + p.origin_y, width, height);
    glUniform4f(p.uv_rectangle, u, v, uv_width, uv_height);
    glUniform4fv(p.tint, 1, tint.data());
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    return true;
}
}
