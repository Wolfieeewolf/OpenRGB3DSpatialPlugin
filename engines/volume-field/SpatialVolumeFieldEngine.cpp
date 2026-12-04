// SPDX-License-Identifier: GPL-2.0-or-later

#include "SpatialVolumeFieldEngine.h"
#include "SpatialOffscreenGlPool.h"
#include "FieldFullscreenQuad410.h"
#include "SpatialVfxLib410.h"
#include "VolumeDisplayFinish410.h"
#include "GlslUniformArray.h"

#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QVector2D>
#include <QVector3D>

#include <algorithm>
#include <cmath>
#include <cstring>

#ifndef GL_RGB32F
#define GL_RGB32F 0x8815
#endif

namespace
{

const char* kVertexShader = FieldFullscreenQuad410::VertexShaderSource();

QString BuildFragmentShader(const QString& user_body)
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

QString BuildPointFragmentShader(const QString& user_body)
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

void ConvertRgbaAtlasToRgb(const unsigned char* rgba, int n, std::vector<float>& out_rgb)
{
    /* glReadPixels packs FBO rows bottom-to-top: buffer row 0 = FBO y = 0.
       The volume fragment shader maps the same FBO y to
         slice = floor(y / n), ly = y - slice * n
         p01 = (x/n, ly/n, slice/n)
       so atlas[x,y,z] must read buffer row (z * n + y) with NO vertical flip.
       Flipping here inverted room Y and Z for every volume effect (and forced
       per-effect 1-y workarounds in Surface Ambient / Shell Pattern). */
    const int atlas_w = n;
    const float inv255 = 1.0f / 255.0f;
    out_rgb.assign((size_t)n * (size_t)n * (size_t)n * 3u, 0.0f);
    for(int slice = 0; slice < n; ++slice)
    {
        for(int y = 0; y < n; ++y)
        {
            const int src_row = slice * n + y;
            const unsigned char* src_row_ptr = rgba + ((size_t)src_row * (size_t)atlas_w) * 4u;
            float* dst_row = out_rgb.data() + (((size_t)slice * (size_t)n + (size_t)y) * (size_t)n) * 3u;
            for(int x = 0; x < n; ++x)
            {
                const unsigned char* src = src_row_ptr + (size_t)x * 4u;
                float* dst = dst_row + (size_t)x * 3u;
                dst[0] = src[0] * inv255;
                dst[1] = src[1] * inv255;
                dst[2] = src[2] * inv255;
            }
        }
    }
}

} // namespace

SpatialVolumeFieldEngine::SpatialVolumeFieldEngine() = default;

SpatialVolumeFieldEngine::~SpatialVolumeFieldEngine()
{
    std::lock_guard<std::mutex> lock(mutex_);
    shutdownGl();
}

void SpatialVolumeFieldEngine::destroyPbos()
{
    if(pbos_[0] == 0 && pbos_[1] == 0)
    {
        pbo_has_pending_ = false;
        pbo_bytes_ = 0;
        pbo_pending_n_ = 0;
        return;
    }

    QOpenGLContext* ctx = SpatialOffscreenGlPool::sharedContext();
    QOpenGLExtraFunctions* xf = ctx ? ctx->extraFunctions() : nullptr;
    if(xf && ctx && ctx->isValid())
    {
        SpatialOffscreenGlPool::Session gl;
        if(gl)
        {
            xf->glDeleteBuffers(2, pbos_);
        }
    }

    pbos_[0] = pbos_[1] = 0;
    pbo_has_pending_ = false;
    pbo_bytes_ = 0;
    pbo_pending_n_ = 0;
}

void SpatialVolumeFieldEngine::destroyPointPbos()
{
    if(point_pbos_[0] == 0 && point_pbos_[1] == 0)
    {
        point_pbo_has_pending_ = false;
        point_pbo_bytes_ = 0;
        point_pbo_pending_w_ = 0;
        point_pbo_pending_h_ = 0;
        point_pbo_pending_count_ = 0;
        return;
    }

    QOpenGLContext* ctx = SpatialOffscreenGlPool::sharedContext();
    QOpenGLExtraFunctions* xf = ctx ? ctx->extraFunctions() : nullptr;
    if(xf && ctx && ctx->isValid())
    {
        SpatialOffscreenGlPool::Session gl;
        if(gl)
        {
            xf->glDeleteBuffers(2, point_pbos_);
        }
    }

    point_pbos_[0] = point_pbos_[1] = 0;
    point_pbo_has_pending_ = false;
    point_pbo_bytes_ = 0;
    point_pbo_write_idx_ = 0;
    point_pbo_pending_w_ = 0;
    point_pbo_pending_h_ = 0;
    point_pbo_pending_count_ = 0;
}

bool SpatialVolumeFieldEngine::ensurePointPbos(int bytes)
{
    QOpenGLContext* ctx = SpatialOffscreenGlPool::sharedContext();
    QOpenGLExtraFunctions* xf = ctx ? ctx->extraFunctions() : nullptr;
    if(!xf || bytes <= 0)
    {
        return false;
    }
    if(point_pbos_[0] != 0 && point_pbo_bytes_ == bytes)
    {
        return true;
    }
    destroyPointPbos();
    xf->glGenBuffers(2, point_pbos_);
    if(point_pbos_[0] == 0 || point_pbos_[1] == 0)
    {
        point_pbos_[0] = point_pbos_[1] = 0;
        return false;
    }
    for(int i = 0; i < 2; ++i)
    {
        xf->glBindBuffer(GL_PIXEL_PACK_BUFFER, point_pbos_[i]);
        xf->glBufferData(GL_PIXEL_PACK_BUFFER, bytes, nullptr, GL_STREAM_READ);
    }
    xf->glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    point_pbo_bytes_ = bytes;
    point_pbo_write_idx_ = 0;
    point_pbo_has_pending_ = false;
    point_pbo_pending_w_ = 0;
    point_pbo_pending_h_ = 0;
    point_pbo_pending_count_ = 0;
    if(readback_staging_.size() < (size_t)bytes)
    {
        readback_staging_.resize((size_t)bytes);
    }
    return true;
}

void SpatialVolumeFieldEngine::unpackPointReadback(const unsigned char* rgba,
                                                  int w,
                                                  int h,
                                                  int count,
                                                  float* out_rgb)
{
    (void)h;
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
    destroyPointPbos();
    destroyPbos();
    SpatialOffscreenGlPool::Session gl;
    if(gl)
    {
        destroyMediaTexture();
        destroyPointsTexture();
        destroyRawRgbTexture();
        if(fbo_ && fbo_->isValid())
        {
            overlay_handoff_.retireBeforeDestroy(fbo_->takeTexture());
        }
        fbo_.reset();
        point_fbo_.reset();
        overlay_handoff_.destroy();
        program_.reset();
        point_program_.reset();
        finish_program_.reset();
    }
    else
    {
        media_tex_id_ = 0;
        media_tex_w_ = 0;
        media_tex_h_ = 0;
        points_tex_id_ = 0;
        points_tex_w_ = 0;
        points_tex_h_ = 0;
        raw_rgb_tex_id_ = 0;
        raw_rgb_tex_w_ = 0;
        raw_rgb_tex_h_ = 0;
        fbo_.reset();
        point_fbo_.reset();
        overlay_handoff_ = SpatialOverlayHandoff{};
        program_.reset();
        point_program_.reset();
        finish_program_.reset();
    }
    fbo_n_ = 0;
    point_fbo_w_ = 0;
    point_fbo_h_ = 0;
    gl_ok_ = false;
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
    size_dirty_ = true;
}

void SpatialVolumeFieldEngine::setParams(const Params& params)
{
    std::lock_guard<std::mutex> lock(mutex_);
    const int count = std::clamp(params.count, 0, kMaxParams);
    bool changed = (params_.time_sec != params.time_sec) || (params_.count != count);
    if(!changed)
    {
        for(int i = 0; i < count; ++i)
        {
            if(params_.values[i] != params.values[i])
            {
                changed = true;
                break;
            }
        }
    }
    if(!changed)
    {
        return;
    }
    params_.time_sec = params.time_sec;
    params_.count = count;
    for(int i = 0; i < kMaxParams; ++i)
    {
        params_.values[i] = (i < params_.count) ? params.values[i] : 0.0f;
    }
    params_dirty_ = true;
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

bool SpatialVolumeFieldEngine::mediaDirty() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return media_dirty_;
}

QString SpatialVolumeFieldEngine::lastError() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return last_error_;
}

bool SpatialVolumeFieldEngine::ensureProgramReady()
{
    std::lock_guard<std::mutex> lock(mutex_);
    if(fragment_body_.trimmed().isEmpty())
    {
        last_error_ = QStringLiteral("Empty volume field body.");
        available_.store(false);
        return false;
    }
    if(!initGl())
    {
        available_.store(false);
        return false;
    }

    SpatialOffscreenGlPool::Session gl;
    if(!gl)
    {
        last_error_ = QStringLiteral("OpenGL makeCurrent failed.");
        available_.store(false);
        return false;
    }

    if(body_dirty_ || !program_ || !point_program_)
    {
        if(!compilePrograms(fragment_body_))
        {
            available_.store(false);
            return false;
        }
        body_dirty_ = false;
    }

    if(media_dirty_ || media_tex_id_ == 0)
    {
        if(!uploadMediaTexture())
        {
            available_.store(false);
            return false;
        }
    }

    /* Leave params_dirty_ set so ensureAtlasTextureReady still redraws for overlay. */
    last_error_.clear();
    available_.store(true);
    return true;
}

bool SpatialVolumeFieldEngine::ensureReady()
{
    std::lock_guard<std::mutex> lock(mutex_);
    if(!body_dirty_ && !params_dirty_ && !size_dirty_ && !media_dirty_ && atlas_res_ > 0 && !atlas_rgb_.empty())
    {
        return available_.load();
    }
    return renderAtlas(true);
}

bool SpatialVolumeFieldEngine::ensureAtlasTextureReady()
{
    std::lock_guard<std::mutex> lock(mutex_);
    if(!body_dirty_ && !params_dirty_ && !size_dirty_ && !media_dirty_
       && atlas_gpu_n_ > 0 && fbo_ && fbo_->isValid()
       && atlas_gpu_time_sec_ == params_.time_sec
       && !overlay_handoff_.empty())
    {
        available_.store(true);
        return true;
    }
    return renderAtlas(false);
}

bool SpatialVolumeFieldEngine::exportAtlasRgba8(std::vector<unsigned char>& out_rgba, int& out_n)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if(!body_dirty_ && !params_dirty_ && !size_dirty_ && !media_dirty_
       && atlas_gpu_n_ > 0 && fbo_ && fbo_->isValid()
       && atlas_gpu_time_sec_ == params_.time_sec)
    {
        available_.store(true);
    }
    else if(!renderAtlas(false))
    {
        out_n = 0;
        out_rgba.clear();
        return false;
    }

    if(!fbo_ || !fbo_->isValid() || atlas_gpu_n_ < 2)
    {
        out_n = 0;
        out_rgba.clear();
        return false;
    }

    SpatialOffscreenGlPool::Session gl;
    if(!gl)
    {
        last_error_ = QStringLiteral("OpenGL makeCurrent failed.");
        available_.store(false);
        out_n = 0;
        out_rgba.clear();
        return false;
    }

    QOpenGLFunctions* glf = SpatialOffscreenGlPool::sharedContext()->functions();
    if(!glf)
    {
        out_n = 0;
        out_rgba.clear();
        return false;
    }

    const int n = atlas_gpu_n_;
    const int w = n;
    const int h = n * n;
    const size_t bytes = (size_t)w * (size_t)h * 4u;
    out_rgba.resize(bytes);
    out_n = n;

    /* glReadPixels (not glGetTexImage) — available on QOpenGLFunctions / ES2. */
    fbo_->bind();
    glf->glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glf->glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, out_rgba.data());
    fbo_->release();
    return true;
}

unsigned int SpatialVolumeFieldEngine::atlasTextureId() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return overlay_handoff_.textureId();
}

int SpatialVolumeFieldEngine::atlasTextureResolution() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return atlas_gpu_n_;
}

bool SpatialVolumeFieldEngine::initGl()
{
    if(gl_ok_)
    {
        return true;
    }
    if(!SpatialOffscreenGlPool::hostContextReady())
    {
        last_error_ = QStringLiteral("Host GL not ready.");
        return false;
    }
    if(!SpatialOffscreenGlPool::warmUp(&last_error_))
    {
        return false;
    }
    gl_ok_ = true;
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
    destroyPbos();
    /* Steal the colour texture before destroying the FBO so the overlay handoff
       can defer-delete it after the viewport adopts the next publish. */
    if(fbo_ && fbo_->isValid())
    {
        const unsigned int stolen = fbo_->takeTexture();
        overlay_handoff_.retireBeforeDestroy(stolen);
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

bool SpatialVolumeFieldEngine::ensurePbos(int n)
{
    QOpenGLContext* ctx = SpatialOffscreenGlPool::sharedContext();
    QOpenGLExtraFunctions* xf = ctx ? ctx->extraFunctions() : nullptr;
    if(!xf)
    {
        return false;
    }
    const int bytes = n * n * n * 4;
    if(pbos_[0] != 0 && pbo_bytes_ == bytes)
    {
        return true;
    }
    destroyPbos();
    xf->glGenBuffers(2, pbos_);
    if(pbos_[0] == 0 || pbos_[1] == 0)
    {
        pbos_[0] = pbos_[1] = 0;
        return false;
    }
    for(int i = 0; i < 2; ++i)
    {
        xf->glBindBuffer(GL_PIXEL_PACK_BUFFER, pbos_[i]);
        xf->glBufferData(GL_PIXEL_PACK_BUFFER, bytes, nullptr, GL_STREAM_READ);
    }
    xf->glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    pbo_bytes_ = bytes;
    pbo_write_idx_ = 0;
    pbo_has_pending_ = false;
    pbo_pending_n_ = 0;
    readback_staging_.resize((size_t)bytes);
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

bool SpatialVolumeFieldEngine::renderAtlas(bool readback_cpu)
{
    if(fragment_body_.trimmed().isEmpty())
    {
        last_error_ = QStringLiteral("Empty volume field body.");
        available_.store(false);
        return false;
    }

    if(!initGl())
    {
        available_.store(false);
        return false;
    }

    SpatialOffscreenGlPool::Session gl;
    if(!gl)
    {
        last_error_ = QStringLiteral("OpenGL makeCurrent failed.");
        available_.store(false);
        return false;
    }

    /* Free ids retired last bake — viewport has already adopted the newer publish. */
    overlay_handoff_.releaseDeferred();

    if(body_dirty_ || !program_ || !point_program_)
    {
        if(!compilePrograms(fragment_body_))
        {
            available_.store(false);
            return false;
        }
        body_dirty_ = false;
    }

    const int n = resolution_;
    if(size_dirty_ || !fbo_ || fbo_n_ != n)
    {
        if(!ensureFbo(n))
        {
            available_.store(false);
            return false;
        }
        size_dirty_ = false;
    }

    if(media_dirty_ || media_tex_id_ == 0)
    {
        if(!uploadMediaTexture())
        {
            available_.store(false);
            return false;
        }
    }

    QOpenGLFunctions* glf = SpatialOffscreenGlPool::sharedContext()->functions();
    float param_bins[kMaxParams] = {};
    for(int i = 0; i < kMaxParams; ++i)
    {
        param_bins[i] = params_.values[i];
    }

    program_->bind();
    fbo_->bind();
    glf->glViewport(0, 0, n, n * n);
    program_->setUniformValue("u_time", params_.time_sec);
    program_->setUniformValue("u_res", (float)n);
    program_->setUniformValue("u_atlas", QVector2D((float)n, (float)(n * n)));
    SetGlslFloatUniformArray(*program_, glf, "u_params", param_bins, kMaxParams);

    glf->glActiveTexture(GL_TEXTURE0);
    glf->glBindTexture(GL_TEXTURE_2D, media_tex_id_);
    program_->setUniformValue("u_media", 0);

    if(!FieldFullscreenQuad410::Draw(SpatialOffscreenGlPool::sharedContext()))
    {
        last_error_ = QStringLiteral("Fullscreen quad draw failed.");
        fbo_->release();
        program_->release();
        available_.store(false);
        return false;
    }

    glf->glBindTexture(GL_TEXTURE_2D, 0);

    {
        const unsigned int tex = fbo_->texture();
        glf->glBindTexture(GL_TEXTURE_2D, tex);
        glf->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glf->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glf->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glf->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glf->glBindTexture(GL_TEXTURE_2D, 0);
        atlas_gpu_n_ = n;
        atlas_gpu_time_sec_ = params_.time_sec;
        glf->glFlush();
        if(!overlay_handoff_.publishShared(tex, n, n * n))
        {
            last_error_ = QStringLiteral("Overlay handoff publish failed.");
            fbo_->release();
            program_->release();
            available_.store(false);
            return false;
        }
    }

    if(readback_cpu)
    {
        readbackAtlas(n);
    }

    fbo_->release();
    program_->release();

    params_dirty_ = false;
    last_error_.clear();
    if(readback_cpu)
    {
        available_.store(atlas_res_ > 0 && !atlas_rgb_.empty());
    }
    else
    {
        available_.store(atlas_gpu_n_ > 0 && !overlay_handoff_.empty());
    }
    return available_.load();
}

bool SpatialVolumeFieldEngine::evaluateAtPoints(const float* xyz01, int count, float* out_rgb)
{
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
    if(!initGl())
    {
        return false;
    }

    SpatialOffscreenGlPool::Session gl;
    if(!gl)
    {
        last_error_ = QStringLiteral("OpenGL makeCurrent failed.");
        return false;
    }

    if(body_dirty_ || !program_ || !point_program_)
    {
        if(!compilePrograms(fragment_body_))
        {
            available_.store(false);
            return false;
        }
        body_dirty_ = false;
    }

    if(media_dirty_ || media_tex_id_ == 0)
    {
        if(!uploadMediaTexture())
        {
            available_.store(false);
            return false;
        }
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
    float param_bins[kMaxParams] = {};
    for(int i = 0; i < kMaxParams; ++i)
    {
        param_bins[i] = params_.values[i];
    }

    point_program_->bind();
    point_fbo_->bind();
    glf->glViewport(0, 0, w, h);
    point_program_->setUniformValue("u_time", params_.time_sec);
    const float res = (float)std::max(resolution_, kMinResolution);
    point_program_->setUniformValue("u_res", res);
    point_program_->setUniformValue("u_atlas", QVector2D(res, res * res));
    SetGlslFloatUniformArray(*point_program_, glf, "u_params", param_bins, kMaxParams);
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

    const size_t bytes = (size_t)w * (size_t)h * 4u;
    if(readback_staging_.size() < bytes)
    {
        readback_staging_.resize(bytes);
    }
    glf->glPixelStorei(GL_PACK_ALIGNMENT, 1);

    QOpenGLExtraFunctions* xf = SpatialOffscreenGlPool::sharedContext()->extraFunctions();
    bool filled = false;
    if(deferred_point_readback_ && xf && ensurePointPbos((int)bytes))
    {
        xf->glBindBuffer(GL_PIXEL_PACK_BUFFER, point_pbos_[point_pbo_write_idx_]);
        glf->glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);

        if(point_pbo_has_pending_
           && point_pbo_pending_w_ == w
           && point_pbo_pending_h_ == h
           && point_pbo_pending_count_ == count)
        {
            const int read_idx = 1 - point_pbo_write_idx_;
            xf->glBindBuffer(GL_PIXEL_PACK_BUFFER, point_pbos_[read_idx]);
            void* ptr = xf->glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, (GLsizeiptr)bytes, GL_MAP_READ_BIT);
            if(ptr)
            {
                unpackPointReadback(static_cast<const unsigned char*>(ptr), w, h, count, out_rgb);
                xf->glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
                filled = true;
            }
        }

        xf->glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        point_pbo_write_idx_ = 1 - point_pbo_write_idx_;
        point_pbo_has_pending_ = true;
        point_pbo_pending_w_ = w;
        point_pbo_pending_h_ = h;
        point_pbo_pending_count_ = count;
    }

    if(!filled)
    {
        glf->glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, readback_staging_.data());
        unpackPointReadback(readback_staging_.data(), w, h, count, out_rgb);
    }

    glf->glActiveTexture(GL_TEXTURE1);
    glf->glBindTexture(GL_TEXTURE_2D, 0);
    glf->glActiveTexture(GL_TEXTURE0);
    glf->glBindTexture(GL_TEXTURE_2D, 0);
    point_fbo_->release();
    point_program_->release();

    params_dirty_ = false;
    last_error_.clear();
    available_.store(true);
    return true;
}

void SpatialVolumeFieldEngine::destroyRawRgbTexture()
{
    if(raw_rgb_tex_id_ == 0)
    {
        return;
    }
    QOpenGLContext* ctx = SpatialOffscreenGlPool::sharedContext();
    QOpenGLFunctions* gl = ctx ? ctx->functions() : nullptr;
    if(gl)
    {
        gl->glDeleteTextures(1, &raw_rgb_tex_id_);
    }
    raw_rgb_tex_id_ = 0;
    raw_rgb_tex_w_ = 0;
    raw_rgb_tex_h_ = 0;
}

bool SpatialVolumeFieldEngine::uploadRawRgbTexture(const float* rgb, int count, int w, int h)
{
    QOpenGLContext* ctx = SpatialOffscreenGlPool::sharedContext();
    QOpenGLFunctions* gl = ctx ? ctx->functions() : nullptr;
    if(!gl || !rgb || count <= 0 || w < 1 || h < 1)
    {
        return false;
    }
    const int cells = w * h;
    raw_rgb_upload_.assign((size_t)cells * 3u, 0.0f);
    for(int i = 0; i < count; ++i)
    {
        raw_rgb_upload_[(size_t)i * 3u + 0u] = rgb[(size_t)i * 3u + 0u];
        raw_rgb_upload_[(size_t)i * 3u + 1u] = rgb[(size_t)i * 3u + 1u];
        raw_rgb_upload_[(size_t)i * 3u + 2u] = rgb[(size_t)i * 3u + 2u];
    }
    if(raw_rgb_tex_id_ == 0)
    {
        gl->glGenTextures(1, &raw_rgb_tex_id_);
        if(raw_rgb_tex_id_ == 0)
        {
            return false;
        }
    }
    gl->glBindTexture(GL_TEXTURE_2D, raw_rgb_tex_id_);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gl->glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gl->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB32F, w, h, 0, GL_RGB, GL_FLOAT, raw_rgb_upload_.data());
    gl->glBindTexture(GL_TEXTURE_2D, 0);
    raw_rgb_tex_w_ = w;
    raw_rgb_tex_h_ = h;
    return true;
}

bool SpatialVolumeFieldEngine::ensureFinishProgram()
{
    if(finish_program_)
    {
        return true;
    }
    auto prog = std::make_unique<QOpenGLShaderProgram>();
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

bool SpatialVolumeFieldEngine::applyDisplayFinish(float* rgb_inout, int count, const DisplayFinish& finish)
{
    if(!rgb_inout || count <= 0 || count > kMaxPointEdge * kMaxPointEdge)
    {
        return false;
    }
    if(finish.mode == 0)
    {
        return true; /* FinishRgb — already display */
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if(!initGl())
    {
        return false;
    }
    SpatialOffscreenGlPool::Session gl;
    if(!gl)
    {
        return false;
    }
    if(!ensureFinishProgram())
    {
        return false;
    }

    const int w = std::min(count, kMaxPointEdge);
    const int h = (count + w - 1) / w;
    if(!ensurePointFbo(w, h) || !uploadRawRgbTexture(rgb_inout, count, w, h))
    {
        return false;
    }

    QOpenGLContext* ctx = SpatialOffscreenGlPool::sharedContext();
    QOpenGLFunctions* glf = ctx ? ctx->functions() : nullptr;
    if(!glf || !finish_program_)
    {
        return false;
    }

    finish_program_->bind();
    point_fbo_->bind();
    glf->glViewport(0, 0, w, h);
    glf->glActiveTexture(GL_TEXTURE0);
    glf->glBindTexture(GL_TEXTURE_2D, raw_rgb_tex_id_);
    finish_program_->setUniformValue("u_raw", 0);
    finish_program_->setUniformValue("u_point_atlas", QVector2D((float)w, (float)h));
    finish_program_->setUniformValue("u_point_count", count);
    finish_program_->setUniformValue("u_finish", finish.mode);
    finish_program_->setUniformValue("u_hue_scroll", finish.hue_scroll_deg);
    finish_program_->setUniformValue("u_rainbow", finish.rainbow ? 1 : 0);
    finish_program_->setUniformValue("u_material_rich", finish.material_rich);
    finish_program_->setUniformValue("u_hue_shift", finish.hue_shift_deg);
    finish_program_->setUniformValue("u_sat_mul", finish.sat_mul);
    const int pc = std::clamp(finish.palette_count, 0, 8);
    finish_program_->setUniformValue("u_palette_count", pc);
    QVector3D pals[8];
    for(int i = 0; i < 8; ++i)
    {
        pals[i] = QVector3D(finish.palette[i][0], finish.palette[i][1], finish.palette[i][2]);
    }
    finish_program_->setUniformValueArray("u_palette", pals, 8);

    if(!FieldFullscreenQuad410::Draw(ctx))
    {
        glf->glBindTexture(GL_TEXTURE_2D, 0);
        point_fbo_->release();
        finish_program_->release();
        return false;
    }

    const size_t bytes = (size_t)w * (size_t)h * 4u;
    if(readback_staging_.size() < bytes)
    {
        readback_staging_.resize(bytes);
    }
    glf->glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glf->glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, readback_staging_.data());
    unpackPointReadback(readback_staging_.data(), w, h, count, rgb_inout);

    glf->glBindTexture(GL_TEXTURE_2D, 0);
    point_fbo_->release();
    finish_program_->release();
    return true;
}

void SpatialVolumeFieldEngine::readbackAtlas(int n)
{
    QOpenGLContext* ctx = SpatialOffscreenGlPool::sharedContext();
    QOpenGLFunctions* gl = ctx ? ctx->functions() : nullptr;
    QOpenGLExtraFunctions* xf = ctx ? ctx->extraFunctions() : nullptr;
    const int atlas_w = n;
    const int atlas_h = n * n;
    const size_t bytes = (size_t)atlas_w * (size_t)atlas_h * 4u;

    auto publish = [&](const unsigned char* rgba) {
        ConvertRgbaAtlasToRgb(rgba, n, atlas_rgb_);
        atlas_res_ = n;
    };

    gl->glPixelStorei(GL_PACK_ALIGNMENT, 1);

    if(xf && ensurePbos(n))
    {
        xf->glBindBuffer(GL_PIXEL_PACK_BUFFER, pbos_[pbo_write_idx_]);
        gl->glReadPixels(0, 0, atlas_w, atlas_h, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);

        if(pbo_has_pending_ && pbo_pending_n_ == n)
        {
            const int read_idx = 1 - pbo_write_idx_;
            xf->glBindBuffer(GL_PIXEL_PACK_BUFFER, pbos_[read_idx]);
            void* ptr = xf->glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, (GLsizeiptr)bytes, GL_MAP_READ_BIT);
            if(ptr)
            {
                if(readback_staging_.size() < bytes)
                {
                    readback_staging_.resize(bytes);
                }
                std::memcpy(readback_staging_.data(), ptr, bytes);
                xf->glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
                publish(readback_staging_.data());
            }
        }
        else
        {
            if(readback_staging_.size() < bytes)
            {
                readback_staging_.resize(bytes);
            }
            xf->glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
            gl->glReadPixels(0, 0, atlas_w, atlas_h, GL_RGBA, GL_UNSIGNED_BYTE, readback_staging_.data());
            publish(readback_staging_.data());
        }

        xf->glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        pbo_write_idx_ = 1 - pbo_write_idx_;
        pbo_has_pending_ = true;
        pbo_pending_n_ = n;
        return;
    }

    if(readback_staging_.size() < bytes)
    {
        readback_staging_.resize(bytes);
    }
    gl->glReadPixels(0, 0, atlas_w, atlas_h, GL_RGBA, GL_UNSIGNED_BYTE, readback_staging_.data());
    publish(readback_staging_.data());
}

QVector3D SpatialVolumeFieldEngine::sample01(float x, float y, float z) const
{
    if(atlas_res_ < 2 || atlas_rgb_.empty())
    {
        return QVector3D(0.0f, 0.0f, 0.0f);
    }

    const int n = atlas_res_;
    const float fx = std::clamp(x, 0.0f, 1.0f) * (float)(n - 1);
    const float fy = std::clamp(y, 0.0f, 1.0f) * (float)(n - 1);
    const float fz = std::clamp(z, 0.0f, 1.0f) * (float)(n - 1);

    const int x0 = (int)std::floor(fx);
    const int y0 = (int)std::floor(fy);
    const int z0 = (int)std::floor(fz);
    const int x1 = std::min(x0 + 1, n - 1);
    const int y1 = std::min(y0 + 1, n - 1);
    const int z1 = std::min(z0 + 1, n - 1);
    const float tx = fx - (float)x0;
    const float ty = fy - (float)y0;
    const float tz = fz - (float)z0;

    auto at = [&](int xi, int yi, int zi) -> QVector3D {
        const size_t idx = (((size_t)zi * (size_t)n + (size_t)yi) * (size_t)n + (size_t)xi) * 3u;
        return QVector3D(atlas_rgb_[idx], atlas_rgb_[idx + 1], atlas_rgb_[idx + 2]);
    };

    const QVector3D c000 = at(x0, y0, z0);
    const QVector3D c100 = at(x1, y0, z0);
    const QVector3D c010 = at(x0, y1, z0);
    const QVector3D c110 = at(x1, y1, z0);
    const QVector3D c001 = at(x0, y0, z1);
    const QVector3D c101 = at(x1, y0, z1);
    const QVector3D c011 = at(x0, y1, z1);
    const QVector3D c111 = at(x1, y1, z1);

    const QVector3D c00 = c000 * (1.0f - tx) + c100 * tx;
    const QVector3D c10 = c010 * (1.0f - tx) + c110 * tx;
    const QVector3D c01 = c001 * (1.0f - tx) + c101 * tx;
    const QVector3D c11 = c011 * (1.0f - tx) + c111 * tx;
    const QVector3D c0 = c00 * (1.0f - ty) + c10 * ty;
    const QVector3D c1 = c01 * (1.0f - ty) + c11 * ty;
    return c0 * (1.0f - tz) + c1 * tz;
}

float SpatialVolumeFieldEngine::sampleScalar01(float x, float y, float z) const
{
    return sample01(x, y, z).x();
}
