// SPDX-License-Identifier: GPL-2.0-or-later

#include "SpatialShaderEngine.h"
#include "SpatialOffscreenGlPool.h"
#include "FieldFullscreenQuad410.h"
#include "GlslUniformArray.h"
#include "SpatialVfxLib410.h"

#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QVector2D>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#ifndef GL_RG32F
#define GL_RG32F 0x8230
#endif
#ifndef GL_RG
#define GL_RG 0x8227
#endif


static const char* kVertexShader = FieldFullscreenQuad410::VertexShaderSource();

static QString BuildFragmentShader(const QString& user_body)
{
    return QStringLiteral(
               "#version 410 core\n"
               "uniform float u_time;\n"
               "uniform vec2 u_resolution;\n"
               "uniform float u_params[8];\n"
               "out vec4 frag_color;\n"
               "void spatialMain(out vec4 out_color, in vec2 frag_coord);\n")
           + SpatialVfxLib410::GlslSource()
           + user_body
           + QStringLiteral(
               "\nvoid main() {\n"
               "    vec4 c = vec4(0.0);\n"
               "    spatialMain(c, gl_FragCoord.xy);\n"
               "    frag_color = vec4(clamp(c.rgb, 0.0, 1.0), 1.0);\n"
               "}\n");
}

/** True UV point eval — spatialMain at uv * u_resolution (same space as atlas). */
static QString BuildPointFragmentShader(const QString& user_body)
{
    return QStringLiteral(
               "#version 410 core\n"
               "uniform float u_time;\n"
               "uniform vec2 u_resolution;\n"
               "uniform float u_params[8];\n"
               "uniform sampler2D u_uvs;\n"
               "uniform vec2 u_point_atlas;\n"
               "uniform int u_point_count;\n"
               "out vec4 frag_color;\n"
               "void spatialMain(out vec4 out_color, in vec2 frag_coord);\n")
           + SpatialVfxLib410::GlslSource()
           + user_body
           + QStringLiteral(
               "\nvoid main() {\n"
               "    int ix = int(floor(gl_FragCoord.x));\n"
               "    int iy = int(floor(gl_FragCoord.y));\n"
               "    int i = iy * int(u_point_atlas.x) + ix;\n"
               "    if(i < 0 || i >= u_point_count) {\n"
               "        frag_color = vec4(0.0);\n"
               "        return;\n"
               "    }\n"
               "    vec2 uv = clamp(texelFetch(u_uvs, ivec2(ix, iy), 0).rg, 0.0, 1.0);\n"
               "    vec2 frag_coord = uv * u_resolution;\n"
               "    vec4 c = vec4(0.0);\n"
               "    spatialMain(c, frag_coord);\n"
               "    frag_color = vec4(clamp(c.rgb, 0.0, 1.0), 1.0);\n"
               "}\n");
}


SpatialShaderEngine::SpatialShaderEngine(QObject* parent)
    : QObject(parent)
{
}

SpatialShaderEngine::~SpatialShaderEngine()
{
    stop();
    SpatialOffscreenGlPool::Session gl;
    /* Without a session the context is gone and took the buffers and textures with it. */
    QOpenGLExtraFunctions* xf = gl ? SpatialOffscreenGlPool::sharedContext()->extraFunctions() : nullptr;
    point_readback_.Release(xf);
    frame_readback_.Release(xf);
    destroyPointResources();
    fbo_.reset();
    program_.reset();
    point_program_.reset();
}

void SpatialShaderEngine::setRenderSize(int width, int height)
{
    std::lock_guard<std::mutex> lock(mutex_);
    render_width_ = std::clamp(width, kMinEdge, kMaxEdge);
    render_height_ = std::clamp(height, kMinEdge, kMaxEdge);
}

void SpatialShaderEngine::setFragmentBody(const QString& glsl_body)
{
    std::lock_guard<std::mutex> lock(mutex_);
    fragment_body_ = glsl_body;
    body_dirty_ = true;
    ++body_revision_;
}

void SpatialShaderEngine::setUniforms(const SpatialShaderUniforms& uniforms)
{
    std::lock_guard<std::mutex> lock(mutex_);
    uniform_values_.time_sec = uniforms.time_sec;
    uniform_values_.param_count = std::clamp(uniforms.param_count, 0, 8);
    for(int i = 0; i < 8; ++i)
    {
        uniform_values_.params[i] = (i < uniforms.param_count) ? uniforms.params[i] : 0.0f;
    }
}

void SpatialShaderEngine::start()
{
    running_.store(true);
}

void SpatialShaderEngine::stop()
{
    running_.store(false);
}

bool SpatialShaderEngine::compilePrograms(const QString& body)
{
    std::unique_ptr<QOpenGLShaderProgram> next = std::make_unique<QOpenGLShaderProgram>();
    if(!next->addShaderFromSourceCode(QOpenGLShader::Vertex, kVertexShader)
       || !next->addShaderFromSourceCode(QOpenGLShader::Fragment, BuildFragmentShader(body).toUtf8())
       || !next->link())
    {
        last_error_ = next->log();
        return false;
    }

    std::unique_ptr<QOpenGLShaderProgram> point = std::make_unique<QOpenGLShaderProgram>();
    if(!point->addShaderFromSourceCode(QOpenGLShader::Vertex, kVertexShader)
       || !point->addShaderFromSourceCode(QOpenGLShader::Fragment, BuildPointFragmentShader(body).toUtf8())
       || !point->link())
    {
        last_error_ = point->log();
        return false;
    }

    program_ = std::move(next);
    point_program_ = std::move(point);
    last_error_.clear();
    return true;
}

bool SpatialShaderEngine::ensurePrograms()
{
    if(fragment_body_.trimmed().isEmpty())
    {
        last_error_ = QStringLiteral("Empty shader body.");
        return false;
    }
    if(!body_dirty_ && program_ && point_program_)
    {
        return true;
    }
    if(!SpatialOffscreenGlPool::warmUp(&last_error_))
    {
        return false;
    }

    SpatialOffscreenGlPool::Session gl;
    if(!gl)
    {
        last_error_ = QStringLiteral("OpenGL makeCurrent failed.");
        return false;
    }

    if(!compilePrograms(fragment_body_))
    {
        emit compileMessage(last_error_);
        return false;
    }
    emit compileMessage(QString());
    body_dirty_ = false;
    return true;
}

void SpatialShaderEngine::destroyPointResources()
{
    QOpenGLContext* ctx = SpatialOffscreenGlPool::sharedContext();
    QOpenGLFunctions* gl = ctx ? ctx->functions() : nullptr;
    if(gl && uv_tex_id_ != 0)
    {
        gl->glDeleteTextures(1, &uv_tex_id_);
    }
    uv_tex_id_ = 0;
    uv_tex_w_ = uv_tex_h_ = 0;
    point_fbo_.reset();
    point_fbo_w_ = point_fbo_h_ = 0;
}

bool SpatialShaderEngine::ensurePointFbo(int w, int h)
{
    if(point_fbo_ && point_fbo_w_ == w && point_fbo_h_ == h)
    {
        return true;
    }
    point_fbo_ = std::make_unique<QOpenGLFramebufferObject>(w, h);
    if(!point_fbo_->isValid())
    {
        point_fbo_.reset();
        point_fbo_w_ = point_fbo_h_ = 0;
        last_error_ = QStringLiteral("Shader Field point FBO allocation failed.");
        return false;
    }
    point_fbo_w_ = w;
    point_fbo_h_ = h;
    return true;
}

bool SpatialShaderEngine::uploadUvTexture(const float* uv01, int count, int w, int h)
{
    QOpenGLContext* ctx = SpatialOffscreenGlPool::sharedContext();
    QOpenGLFunctions* gl = ctx ? ctx->functions() : nullptr;
    if(!gl || !uv01 || count < 1 || w < 1 || h < 1)
    {
        return false;
    }
    const int cells = w * h;
    uv_upload_.assign((size_t)cells * 2u, 0.0f);
    const int n = std::min(count, cells);
    for(int i = 0; i < n; ++i)
    {
        uv_upload_[(size_t)i * 2u] = std::clamp(uv01[(size_t)i * 2u], 0.0f, 1.0f);
        uv_upload_[(size_t)i * 2u + 1u] = std::clamp(uv01[(size_t)i * 2u + 1u], 0.0f, 1.0f);
    }
    if(uv_tex_id_ == 0)
    {
        gl->glGenTextures(1, &uv_tex_id_);
        if(uv_tex_id_ == 0)
        {
            last_error_ = QStringLiteral("Shader Field UV texture allocation failed.");
            return false;
        }
    }
    gl->glBindTexture(GL_TEXTURE_2D, uv_tex_id_);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gl->glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if(uv_tex_w_ != w || uv_tex_h_ != h)
    {
        gl->glTexImage2D(GL_TEXTURE_2D, 0, GL_RG32F, w, h, 0, GL_RG, GL_FLOAT, uv_upload_.data());
        uv_tex_w_ = w;
        uv_tex_h_ = h;
    }
    else
    {
        gl->glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RG, GL_FLOAT, uv_upload_.data());
    }
    gl->glBindTexture(GL_TEXTURE_2D, 0);
    return true;
}

void SpatialShaderEngine::unpackPointReadback(const unsigned char* rgba,
                                             int w,
                                             int count,
                                             float* out_rgb) const
{
    const float inv255 = 1.0f / 255.0f;
    for(int i = 0; i < count; ++i)
    {
        const int ix = i % w;
        const int iy = i / w;
        const unsigned char* src = rgba + ((size_t)iy * (size_t)w + (size_t)ix) * 4u;
        out_rgb[(size_t)i * 3u + 0u] = src[0] * inv255;
        out_rgb[(size_t)i * 3u + 1u] = src[1] * inv255;
        out_rgb[(size_t)i * 3u + 2u] = src[2] * inv255;
    }
}

bool SpatialShaderEngine::readFrame(std::vector<unsigned char>& out_rgba, int& out_w, int& out_h, bool wait)
{
    std::lock_guard<std::mutex> lock(mutex_);
    running_.store(true);
    if(!ensurePrograms())
    {
        return false;
    }
    SpatialOffscreenGlPool::Session gl;
    if(!gl)
    {
        last_error_ = QStringLiteral("OpenGL makeCurrent failed.");
        return false;
    }

    const int w = render_width_;
    const int h = render_height_;
    if(!fbo_ || fbo_w_ != w || fbo_h_ != h)
    {
        fbo_ = std::make_unique<QOpenGLFramebufferObject>(w, h);
        if(!fbo_->isValid())
        {
            last_error_ = QStringLiteral("Shader Field FBO allocation failed.");
            fbo_.reset();
            emit compileMessage(last_error_);
            return false;
        }
        fbo_w_ = w;
        fbo_h_ = h;
    }

    QOpenGLContext* ctx = SpatialOffscreenGlPool::sharedContext();
    QOpenGLExtraFunctions* xf = ctx->extraFunctions();
    program_->bind();
    fbo_->bind();
    xf->glViewport(0, 0, w, h);
    program_->setUniformValue("u_time", uniform_values_.time_sec);
    program_->setUniformValue("u_resolution", QVector2D((float)w, (float)h));
    SetGlslFloatUniformArray(*program_, xf, "u_params", uniform_values_.params, 8);

    const unsigned char* rgba = nullptr;
    if(FieldFullscreenQuad410::Draw(ctx))
    {
        const std::uint64_t key = GpuReadbackRing::PointsKey(nullptr, 0, w, h, body_revision_);
        rgba = frame_readback_.Read(xf, w, h, key, wait);
    }
    fbo_->release();
    program_->release();
    if(!rgba)
    {
        last_error_ = QStringLiteral("Shader Field frame draw failed.");
        return false;
    }

    /* OpenGL hands rows over bottom first; the overlay wants the top row first. */
    const size_t row_bytes = (size_t)w * 4u;
    out_rgba.resize(row_bytes * (size_t)h);
    for(int y = 0; y < h; ++y)
    {
        std::memcpy(out_rgba.data() + (size_t)y * row_bytes, rgba + (size_t)(h - 1 - y) * row_bytes, row_bytes);
    }
    out_w = w;
    out_h = h;
    return true;
}

bool SpatialShaderEngine::ensureReady()
{
    std::lock_guard<std::mutex> lock(mutex_);
    if(!running_.load())
    {
        running_.store(true);
    }
    /* Compile only — LED path uses sampleAtUvs; atlas bake is overlay-only. */
    if(!body_dirty_ && program_ && point_program_)
    {
        return true;
    }
    return ensurePrograms();
}

bool SpatialShaderEngine::sampleAtUvs(const float* uv01, int count, float* out_rgb)
{
    if(!uv01 || !out_rgb || count <= 0)
    {
        return false;
    }
    if(count > kMaxPointEdge * kMaxPointEdge)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        last_error_ = QStringLiteral("Point count exceeds GPU limit.");
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if(!running_.load())
    {
        running_.store(true);
    }
    if(!ensurePrograms())
    {
        return false;
    }

    SpatialOffscreenGlPool::Session gl;
    if(!gl)
    {
        last_error_ = QStringLiteral("OpenGL makeCurrent failed.");
        return false;
    }

    QOpenGLContext* ctx = SpatialOffscreenGlPool::sharedContext();
    QOpenGLFunctions* glf = ctx ? ctx->functions() : nullptr;
    if(!glf || !point_program_)
    {
        last_error_ = QStringLiteral("OpenGL functions unavailable.");
        return false;
    }

    const int w = std::min(count, kMaxPointEdge);
    const int h = (count + w - 1) / w;
    if(!ensurePointFbo(w, h) || !uploadUvTexture(uv01, count, w, h))
    {
        return false;
    }

    float params[8] = {};
    for(int i = 0; i < 8; ++i)
    {
        params[i] = uniform_values_.params[i];
    }

    point_program_->bind();
    point_fbo_->bind();
    glf->glViewport(0, 0, w, h);
    point_program_->setUniformValue("u_time", uniform_values_.time_sec);
    point_program_->setUniformValue("u_resolution",
                                    QVector2D((float)render_width_, (float)render_height_));
    SetGlslFloatUniformArray(*point_program_, glf, "u_params", params, 8);
    point_program_->setUniformValue("u_point_atlas", QVector2D((float)w, (float)h));
    point_program_->setUniformValue("u_point_count", count);

    glf->glActiveTexture(GL_TEXTURE0);
    glf->glBindTexture(GL_TEXTURE_2D, uv_tex_id_);
    point_program_->setUniformValue("u_uvs", 0);

    if(!FieldFullscreenQuad410::Draw(ctx))
    {
        last_error_ = QStringLiteral("Point-eval quad draw failed.");
        glf->glBindTexture(GL_TEXTURE_2D, 0);
        point_fbo_->release();
        point_program_->release();
        return false;
    }

    const std::uint64_t key = GpuReadbackRing::PointsKey(uv01, count * 2, w, h, 1u);
    const unsigned char* rgba = point_readback_.Read(ctx->extraFunctions(), w, h, key, false);
    if(rgba)
    {
        unpackPointReadback(rgba, w, count, out_rgb);
    }

    glf->glBindTexture(GL_TEXTURE_2D, 0);
    point_fbo_->release();
    point_program_->release();
    if(!rgba)
    {
        last_error_ = QStringLiteral("Point read-back failed.");
        return false;
    }
    last_error_.clear();
    return true;
}

QString SpatialShaderEngine::lastError() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return last_error_;
}
