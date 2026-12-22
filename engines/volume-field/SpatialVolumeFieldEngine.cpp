// SPDX-License-Identifier: GPL-2.0-or-later

#include "SpatialVolumeFieldEngine.h"
#include "SpatialOffscreenGlPool.h"
#include "FieldFullscreenQuad410.h"
#include "SpatialVfxLib410.h"
#include "VolumeDisplayFinish410.h"
#include "GlslUniformArray.h"

#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QVector2D>
#include <QVector3D>

#include <algorithm>
#include <cmath>

#ifndef GL_RGB32F
#define GL_RGB32F 0x8815
#endif


static const char* kVertexShader = FieldFullscreenQuad410::VertexShaderSource();

static QString BuildFragmentShader(const QString& user_body)
{
    return QStringLiteral(
               "#version 410 core\n"
               "uniform float u_time;\n"
               "uniform float u_res;\n"
               "uniform vec2 u_atlas;\n")
           + QStringLiteral("uniform float u_params[%1];\n").arg(SpatialVolumeFieldEngine::kMaxParams)
           + QStringLiteral(
               "uniform sampler2D u_media;\n"
               "out vec4 frag_color;\n"
               "void volumeMain(out vec4 out_color, in vec3 p01);\n")
           + SpatialVfxLib410::GlslSource()
           + user_body
           + QStringLiteral(
               "\nvoid main() {\n"
               "    float n = max(u_res, 1.0);\n"
               "    float fx = floor(gl_FragCoord.x);\n"
               "    float fy = floor(gl_FragCoord.y);\n"
               "    float slice = floor(fy / n);\n"
               "    float ly = fy - slice * n;\n"
               "    vec3 p01 = vec3((fx + 0.5) / n, (ly + 0.5) / n, (slice + 0.5) / n);\n"
               "    vec4 c = vec4(0.0);\n"
               "    volumeMain(c, clamp(p01, 0.0, 1.0));\n"
               "    frag_color = vec4(clamp(c.rgb, 0.0, 1.0), 1.0);\n"
               "}\n");
}

static QString BuildPointFragmentShader(const QString& user_body)
{
    /* Declare the same global uniforms as the atlas wrapper so volume .fs bodies
       that reference u_res / u_atlas (e.g. particle-field, starfield) compile for
       true point eval — not only for the dense atlas path. */
    return QStringLiteral(
               "#version 410 core\n"
               "uniform float u_time;\n"
               "uniform float u_res;\n"
               "uniform vec2 u_atlas;\n")
           + QStringLiteral("uniform float u_params[%1];\n").arg(SpatialVolumeFieldEngine::kMaxParams)
           + QStringLiteral(
               "uniform sampler2D u_media;\n"
               "uniform sampler2D u_points;\n"
               "uniform vec2 u_point_atlas;\n"
               "uniform int u_point_count;\n"
               "out vec4 frag_color;\n"
               "void volumeMain(out vec4 out_color, in vec3 p01);\n")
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
               "    vec3 p01 = texelFetch(u_points, ivec2(ix, iy), 0).rgb;\n"
               "    vec4 c = vec4(0.0);\n"
               "    volumeMain(c, clamp(p01, 0.0, 1.0));\n"
               "    frag_color = vec4(clamp(c.rgb, 0.0, 1.0), 1.0);\n"
               "}\n");
}

SpatialVolumeFieldEngine::SpatialVolumeFieldEngine() = default;

SpatialVolumeFieldEngine::~SpatialVolumeFieldEngine()
{
    std::lock_guard<std::mutex> lock(mutex_);
    shutdownGl();
}

void SpatialVolumeFieldEngine::unpackPointReadback(const unsigned char* rgba,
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

void SpatialVolumeFieldEngine::shutdownGl()
{
    SpatialOffscreenGlPool::Session gl;
    if(gl)
    {
        QOpenGLExtraFunctions* xf = SpatialOffscreenGlPool::sharedContext()->extraFunctions();
        point_readback_.Release(xf);
        atlas_readback_.Release(xf);
        destroyMediaTexture();
        destroyPointsTexture();
    }
    else
    {
        /* The context is gone and took these with it. */
        point_readback_.Release(nullptr);
        atlas_readback_.Release(nullptr);
        media_tex_id_ = 0;
        points_tex_id_ = 0;
    }
    fbo_.reset();
    point_fbo_.reset();
    finish_fbo_.reset();
    program_.reset();
    point_program_.reset();
    finish_program_.reset();
}

void SpatialVolumeFieldEngine::setFragmentBody(const QString& glsl_body)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if(fragment_body_ == glsl_body)
    {
        return;
    }
    fragment_body_ = glsl_body;
    body_dirty_ = true;
    ++body_revision_;
}

void SpatialVolumeFieldEngine::setResolution(int n)
{
    const int clamped = std::clamp(n, kMinResolution, kMaxResolution);
    std::lock_guard<std::mutex> lock(mutex_);
    if(resolution_ == clamped)
    {
        return;
    }
    resolution_ = clamped;
}

void SpatialVolumeFieldEngine::setParams(const Params& params)
{
    std::lock_guard<std::mutex> lock(mutex_);
    params_ = params;
    params_.count = std::clamp(params.count, 0, kMaxParams);
    std::fill(params_.values + params_.count, params_.values + kMaxParams, 0.0f);
}

void SpatialVolumeFieldEngine::setMediaTexture(const QImage& image, bool wrap)
{
    std::lock_guard<std::mutex> lock(mutex_);
    QImage conv;
    if(!image.isNull() && image.width() > 0 && image.height() > 0)
    {
        conv = image.convertToFormat(QImage::Format_RGBA8888);
        if(conv.width() > kMaxMediaEdge || conv.height() > kMaxMediaEdge)
        {
            conv = conv.scaled(kMaxMediaEdge, kMaxMediaEdge, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            conv = conv.convertToFormat(QImage::Format_RGBA8888);
        }
    }
    const qint64 key = conv.isNull() ? 0 : conv.cacheKey();
    if(key == media_cache_key_ && wrap == media_wrap_ && media_tex_id_ != 0 && !media_dirty_)
    {
        return;
    }
    media_image_ = std::move(conv);
    media_wrap_ = wrap;
    media_cache_key_ = key;
    media_dirty_ = true;
}

void SpatialVolumeFieldEngine::clearMediaTexture()
{
    setMediaTexture(QImage(), false);
}

QString SpatialVolumeFieldEngine::lastError() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return last_error_;
}

bool SpatialVolumeFieldEngine::prepareGpu()
{
    if(body_dirty_ || !program_ || !point_program_)
    {
        if(!compilePrograms(fragment_body_))
        {
            return false;
        }
        body_dirty_ = false;
    }
    return (!media_dirty_ && media_tex_id_ != 0) || uploadMediaTexture();
}

bool SpatialVolumeFieldEngine::ensureReady()
{
    std::lock_guard<std::mutex> lock(mutex_);
    /* Already compiled and uploaded: nothing to do, so no GL context switch either. */
    if(!body_dirty_ && program_ && point_program_ && !media_dirty_ && media_tex_id_ != 0)
    {
        available_.store(true);
        return true;
    }

    available_.store(false);
    if(fragment_body_.trimmed().isEmpty())
    {
        last_error_ = QStringLiteral("Empty volume field body.");
        return false;
    }
    SpatialOffscreenGlPool::Session gl;
    if(!gl)
    {
        last_error_ = QStringLiteral("OpenGL makeCurrent failed.");
        return false;
    }
    if(!prepareGpu())
    {
        return false;
    }
    last_error_.clear();
    available_.store(true);
    return true;
}

bool SpatialVolumeFieldEngine::readAtlas(std::vector<unsigned char>& out_rgba, int& out_n, bool wait)
{
    std::lock_guard<std::mutex> lock(mutex_);
    out_n = 0;
    out_rgba.clear();
    if(fragment_body_.trimmed().isEmpty())
    {
        last_error_ = QStringLiteral("Empty volume field body.");
        return false;
    }
    SpatialOffscreenGlPool::Session gl;
    if(!gl)
    {
        last_error_ = QStringLiteral("OpenGL makeCurrent failed.");
        return false;
    }
    const int n = resolution_;
    if(!prepareGpu() || !ensureFbo(n))
    {
        return false;
    }

    QOpenGLContext* ctx = SpatialOffscreenGlPool::sharedContext();
    QOpenGLExtraFunctions* xf = ctx->extraFunctions();
    program_->bind();
    fbo_->bind();
    xf->glViewport(0, 0, n, n * n);
    program_->setUniformValue("u_time", params_.time_sec);
    program_->setUniformValue("u_res", (float)n);
    program_->setUniformValue("u_atlas", QVector2D((float)n, (float)(n * n)));
    SetGlslFloatUniformArray(*program_, xf, "u_params", params_.values, kMaxParams);
    xf->glActiveTexture(GL_TEXTURE0);
    xf->glBindTexture(GL_TEXTURE_2D, media_tex_id_);
    program_->setUniformValue("u_media", 0);
    const bool drawn = FieldFullscreenQuad410::Draw(ctx);
    xf->glBindTexture(GL_TEXTURE_2D, 0);

    /* Rows come out bottom first, which is the atlas order: row (slice * n + y) holds
       p01 = (x, y, slice) / n. Flipping here would turn room Y and Z upside down. */
    const unsigned char* rgba = nullptr;
    if(drawn)
    {
        const std::uint64_t key = GpuReadbackRing::PointsKey(nullptr, 0, n, n * n, body_revision_);
        rgba = atlas_readback_.Read(xf, n, n * n, key, wait);
    }
    fbo_->release();
    program_->release();
    if(!rgba)
    {
        last_error_ = QStringLiteral("Volume atlas draw failed.");
        return false;
    }
    out_rgba.assign(rgba, rgba + (size_t)n * (size_t)n * (size_t)n * 4u);
    out_n = n;
    return true;
}

bool SpatialVolumeFieldEngine::compilePrograms(const QString& body)
{
    QOpenGLContext* ctx = SpatialOffscreenGlPool::sharedContext();
    if(!ctx || !ctx->isValid())
    {
        last_error_ = QStringLiteral("OpenGL context unavailable.");
        return false;
    }

    auto link_one = [&](std::unique_ptr<QOpenGLShaderProgram>& prog, const QString& frag) -> bool {
        prog = std::make_unique<QOpenGLShaderProgram>();
        if(!prog->addShaderFromSourceCode(QOpenGLShader::Vertex, kVertexShader))
        {
            last_error_ = prog->log();
            prog.reset();
            return false;
        }
        if(!prog->addShaderFromSourceCode(QOpenGLShader::Fragment, frag.toUtf8()))
        {
            last_error_ = prog->log();
            prog.reset();
            return false;
        }
        if(!prog->link())
        {
            last_error_ = prog->log();
            prog.reset();
            return false;
        }
        return true;
    };

    if(!link_one(program_, BuildFragmentShader(body)))
    {
        point_program_.reset();
        return false;
    }
    if(!link_one(point_program_, BuildPointFragmentShader(body)))
    {
        program_.reset();
        return false;
    }
    return true;
}

bool SpatialVolumeFieldEngine::ensureFbo(int n)
{
    if(fbo_ && fbo_n_ == n && fbo_->isValid())
    {
        return true;
    }
    fbo_ = std::make_unique<QOpenGLFramebufferObject>(n, n * n);
    fbo_n_ = n;
    const bool ok = fbo_->isValid();
    if(!ok)
    {
        last_error_ = QStringLiteral("Volume atlas FBO allocation failed.");
        fbo_.reset();
        fbo_n_ = 0;
    }
    return ok;
}

bool SpatialVolumeFieldEngine::ensurePointFbo(int w, int h)
{
    if(point_fbo_ && point_fbo_w_ == w && point_fbo_h_ == h && point_fbo_->isValid())
    {
        return true;
    }
    point_fbo_ = std::make_unique<QOpenGLFramebufferObject>(w, h);
    point_fbo_w_ = w;
    point_fbo_h_ = h;
    if(!point_fbo_->isValid())
    {
        last_error_ = QStringLiteral("Point-eval FBO allocation failed.");
        point_fbo_.reset();
        point_fbo_w_ = 0;
        point_fbo_h_ = 0;
        return false;
    }
    return true;
}

void SpatialVolumeFieldEngine::destroyPointsTexture()
{
    if(points_tex_id_ == 0)
    {
        return;
    }
    QOpenGLContext* ctx = SpatialOffscreenGlPool::sharedContext();
    QOpenGLFunctions* gl = ctx ? ctx->functions() : nullptr;
    if(gl)
    {
        gl->glDeleteTextures(1, &points_tex_id_);
    }
    points_tex_id_ = 0;
    points_tex_w_ = 0;
    points_tex_h_ = 0;
}

bool SpatialVolumeFieldEngine::uploadPointsTexture(const float* xyz01, int count, int w, int h)
{
    QOpenGLContext* ctx = SpatialOffscreenGlPool::sharedContext();
    QOpenGLFunctions* gl = ctx ? ctx->functions() : nullptr;
    if(!gl || !xyz01 || count <= 0 || w < 1 || h < 1)
    {
        return false;
    }

    const int cells = w * h;
    points_upload_.assign((size_t)cells * 3u, 0.0f);
    for(int i = 0; i < count; ++i)
    {
        points_upload_[(size_t)i * 3u + 0u] = xyz01[(size_t)i * 3u + 0u];
        points_upload_[(size_t)i * 3u + 1u] = xyz01[(size_t)i * 3u + 1u];
        points_upload_[(size_t)i * 3u + 2u] = xyz01[(size_t)i * 3u + 2u];
    }

    if(points_tex_id_ == 0)
    {
        gl->glGenTextures(1, &points_tex_id_);
        if(points_tex_id_ == 0)
        {
            last_error_ = QStringLiteral("Points texture allocation failed.");
            return false;
        }
    }

    gl->glBindTexture(GL_TEXTURE_2D, points_tex_id_);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gl->glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gl->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB32F, w, h, 0, GL_RGB, GL_FLOAT, points_upload_.data());
    gl->glBindTexture(GL_TEXTURE_2D, 0);
    points_tex_w_ = w;
    points_tex_h_ = h;
    return true;
}

void SpatialVolumeFieldEngine::destroyMediaTexture()
{
    if(media_tex_id_ == 0)
    {
        return;
    }
    QOpenGLContext* ctx = SpatialOffscreenGlPool::sharedContext();
    QOpenGLFunctions* gl = ctx ? ctx->functions() : nullptr;
    if(gl)
    {
        gl->glDeleteTextures(1, &media_tex_id_);
    }
    media_tex_id_ = 0;
    media_tex_w_ = 0;
    media_tex_h_ = 0;
}

bool SpatialVolumeFieldEngine::uploadMediaTexture()
{
    QOpenGLContext* ctx = SpatialOffscreenGlPool::sharedContext();
    QOpenGLFunctions* gl = ctx ? ctx->functions() : nullptr;
    if(!gl)
    {
        return false;
    }

    QImage upload = media_image_;
    if(upload.isNull() || upload.width() < 1 || upload.height() < 1)
    {
        upload = QImage(1, 1, QImage::Format_RGBA8888);
        upload.fill(qRgba(0, 0, 0, 255));
    }
    else if(upload.format() != QImage::Format_RGBA8888)
    {
        upload = upload.convertToFormat(QImage::Format_RGBA8888);
    }

    if(media_tex_id_ == 0)
    {
        gl->glGenTextures(1, &media_tex_id_);
        if(media_tex_id_ == 0)
        {
            last_error_ = QStringLiteral("Media texture allocation failed.");
            return false;
        }
    }

    gl->glBindTexture(GL_TEXTURE_2D, media_tex_id_);
    const GLint wrap = media_wrap_ ? GL_REPEAT : GL_CLAMP_TO_EDGE;
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
    gl->glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gl->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, upload.width(), upload.height(), 0, GL_RGBA, GL_UNSIGNED_BYTE,
                     upload.constBits());
    gl->glBindTexture(GL_TEXTURE_2D, 0);
    media_tex_w_ = upload.width();
    media_tex_h_ = upload.height();
    media_dirty_ = false;
    return true;
}

bool SpatialVolumeFieldEngine::evaluateAtPoints(const float* xyz01, int count, float* out_rgb)
{
    return evaluateAtPoints(xyz01, count, out_rgb, nullptr);
}

bool SpatialVolumeFieldEngine::evaluateAtPoints(const float* xyz01, int count, float* out_rgb,
                                                const DisplayFinish* finish)
{
    if(finish && finish->mode == 0)
    {
        finish = nullptr; /* FinishRgb: the raw colours are already display colours */
    }
    if(!xyz01 || !out_rgb || count <= 0)
    {
        return false;
    }
    if(count > kMaxPointEdge * kMaxPointEdge)
    {
        last_error_ = QStringLiteral("Point count exceeds GPU limit.");
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if(fragment_body_.trimmed().isEmpty())
    {
        last_error_ = QStringLiteral("Empty volume field body.");
        return false;
    }
    SpatialOffscreenGlPool::Session gl;
    if(!gl)
    {
        last_error_ = QStringLiteral("OpenGL makeCurrent failed.");
        return false;
    }

    if(!prepareGpu())
    {
        available_.store(false);
        return false;
    }

    const int w = std::min(count, kMaxPointEdge);
    const int h = (count + w - 1) / w;
    if(!ensurePointFbo(w, h))
    {
        return false;
    }
    if(!uploadPointsTexture(xyz01, count, w, h))
    {
        return false;
    }

    QOpenGLFunctions* glf = SpatialOffscreenGlPool::sharedContext()->functions();
    point_program_->bind();
    point_fbo_->bind();
    glf->glViewport(0, 0, w, h);
    point_program_->setUniformValue("u_time", params_.time_sec);
    const float res = (float)std::max(resolution_, kMinResolution);
    point_program_->setUniformValue("u_res", res);
    point_program_->setUniformValue("u_atlas", QVector2D(res, res * res));
    SetGlslFloatUniformArray(*point_program_, glf, "u_params", params_.values, kMaxParams);
    point_program_->setUniformValue("u_point_atlas", QVector2D((float)w, (float)h));
    point_program_->setUniformValue("u_point_count", count);

    glf->glActiveTexture(GL_TEXTURE0);
    glf->glBindTexture(GL_TEXTURE_2D, media_tex_id_);
    point_program_->setUniformValue("u_media", 0);

    glf->glActiveTexture(GL_TEXTURE1);
    glf->glBindTexture(GL_TEXTURE_2D, points_tex_id_);
    point_program_->setUniformValue("u_points", 1);

    if(!FieldFullscreenQuad410::Draw(SpatialOffscreenGlPool::sharedContext()))
    {
        last_error_ = QStringLiteral("Point-eval quad draw failed.");
        glf->glActiveTexture(GL_TEXTURE1);
        glf->glBindTexture(GL_TEXTURE_2D, 0);
        glf->glActiveTexture(GL_TEXTURE0);
        glf->glBindTexture(GL_TEXTURE_2D, 0);
        point_fbo_->release();
        point_program_->release();
        return false;
    }

    /* Display finish chained on the GPU: it reads the point pass's texture directly (same
       texel layout and 8-bit values the CPU used to read back, divide by 255 and upload). */
    bool finished = false;
    if(finish)
    {
        if(!ensureFinishProgram())
        {
            glf->glActiveTexture(GL_TEXTURE1);
            glf->glBindTexture(GL_TEXTURE_2D, 0);
            glf->glActiveTexture(GL_TEXTURE0);
            glf->glBindTexture(GL_TEXTURE_2D, 0);
            point_fbo_->release();
            point_program_->release();
            return false;
        }
        if(!finish_fbo_ || finish_fbo_->width() != w || finish_fbo_->height() != h || !finish_fbo_->isValid())
        {
            finish_fbo_ = std::make_unique<QOpenGLFramebufferObject>(w, h);
        }
        if(finish_fbo_->isValid())
        {
            point_program_->release();
            finish_program_->bind();
            finish_fbo_->bind();
            glf->glViewport(0, 0, w, h);
            glf->glActiveTexture(GL_TEXTURE1);
            glf->glBindTexture(GL_TEXTURE_2D, 0);
            glf->glActiveTexture(GL_TEXTURE0);
            glf->glBindTexture(GL_TEXTURE_2D, point_fbo_->texture());
            finish_program_->setUniformValue("u_raw", 0);
            finish_program_->setUniformValue("u_point_atlas", QVector2D((float)w, (float)h));
            finish_program_->setUniformValue("u_point_count", count);
            finish_program_->setUniformValue("u_finish", finish->mode);
            finish_program_->setUniformValue("u_hue_scroll", finish->hue_scroll_deg);
            finish_program_->setUniformValue("u_rainbow", finish->rainbow ? 1 : 0);
            finish_program_->setUniformValue("u_material_rich", finish->material_rich);
            finish_program_->setUniformValue("u_hue_shift", finish->hue_shift_deg);
            finish_program_->setUniformValue("u_sat_mul", finish->sat_mul);
            const int pc = std::clamp(finish->palette_count, 0, 8);
            finish_program_->setUniformValue("u_palette_count", pc);
            QVector3D pals[8];
            for(int i = 0; i < 8; ++i)
            {
                pals[i] = QVector3D(finish->palette[i][0], finish->palette[i][1], finish->palette[i][2]);
            }
            finish_program_->setUniformValueArray("u_palette", pals, 8);
            finished = FieldFullscreenQuad410::Draw(SpatialOffscreenGlPool::sharedContext());
        }
        if(!finished)
        {
            last_error_ = QStringLiteral("Display finish pass failed.");
            glf->glBindTexture(GL_TEXTURE_2D, 0);
            if(finish_fbo_)
            {
                finish_fbo_->release();
            }
            finish_program_->release();
            point_fbo_->release();
            return false;
        }
    }

    const std::uint64_t key = GpuReadbackRing::PointsKey(xyz01, count * 3, w, h, finished ? 2u : 1u);
    const unsigned char* rgba = point_readback_.Read(SpatialOffscreenGlPool::sharedContext()->extraFunctions(),
                                                     w, h, key, !deferred_point_readback_);
    if(rgba)
    {
        unpackPointReadback(rgba, w, count, out_rgb);
    }

    glf->glActiveTexture(GL_TEXTURE1);
    glf->glBindTexture(GL_TEXTURE_2D, 0);
    glf->glActiveTexture(GL_TEXTURE0);
    glf->glBindTexture(GL_TEXTURE_2D, 0);
    if(finished)
    {
        finish_fbo_->release();
        finish_program_->release();
    }
    else
    {
        point_fbo_->release();
        point_program_->release();
    }

    if(!rgba)
    {
        last_error_ = QStringLiteral("Point read-back failed.");
        return false;
    }
    last_error_.clear();
    available_.store(true);
    return true;
}

bool SpatialVolumeFieldEngine::ensureFinishProgram()
{
    if(finish_program_)
    {
        return true;
    }
    std::unique_ptr<QOpenGLShaderProgram> prog = std::make_unique<QOpenGLShaderProgram>();
    if(!prog->addShaderFromSourceCode(QOpenGLShader::Vertex, kVertexShader)
       || !prog->addShaderFromSourceCode(QOpenGLShader::Fragment, VolumeDisplayFinish410::FragmentSource())
       || !prog->link())
    {
        last_error_ = prog->log();
        return false;
    }
    finish_program_ = std::move(prog);
    return true;
}
