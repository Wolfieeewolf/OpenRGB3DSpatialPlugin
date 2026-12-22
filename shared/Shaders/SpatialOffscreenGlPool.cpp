// SPDX-License-Identifier: GPL-2.0-or-later

#include "SpatialOffscreenGlPool.h"

#include "FieldFullscreenQuad410.h"
#include "PluginLog.h"

#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QSurface>
#include <QSurfaceFormat>

#include <memory>
#include <mutex>


static std::recursive_mutex g_pool_mutex;
static std::unique_ptr<QOffscreenSurface> g_surface;
static std::unique_ptr<QOpenGLContext> g_context;
static bool g_open = false;   /* a Lifetime exists */
static bool g_failed = false; /* creation failed once: do not retry every frame */
static QString g_warm_error;

/* FrameScope state (window thread). */
static int g_frame_depth = 0;
static bool g_frame_switched = false;          /* a Session switched in during this frame */
static QOpenGLContext* g_frame_prev_context = nullptr;
static QSurface* g_frame_prev_surface = nullptr;

static QSurfaceFormat OffscreenFormat()
{
    QSurfaceFormat fmt;
    fmt.setVersion(4, 1);
    fmt.setProfile(QSurfaceFormat::CoreProfile);
    fmt.setRenderableType(QSurfaceFormat::OpenGL);
    fmt.setSwapBehavior(QSurfaceFormat::SingleBuffer);
    fmt.setSamples(0);
    fmt.setDepthBufferSize(0);
    fmt.setStencilBufferSize(0);
    return fmt;
}

static void restorePrevious(QOpenGLContext* context, QSurface* surface)
{
    if(context && context->isValid() && surface)
    {
        context->makeCurrent(surface);
    }
}

static void logOffscreenGl()
{
    const QSurfaceFormat fmt = g_context->format();
    const char* profile =
        (fmt.profile() == QSurfaceFormat::CoreProfile) ? "Core" :
        (fmt.profile() == QSurfaceFormat::CompatibilityProfile) ? "Compatibility" : "NoProfile";
    QOpenGLFunctions* fn = g_context->functions();
    const char* ver = fn ? reinterpret_cast<const char*>(fn->glGetString(GL_VERSION)) : nullptr;
    const char* renderer = fn ? reinterpret_cast<const char*>(fn->glGetString(GL_RENDERER)) : nullptr;
    LOG_INFO("[3DSpatial] Offscreen field GL requested %d.%d %s; GL_VERSION=\"%s\" GL_RENDERER=\"%s\"",
             fmt.majorVersion(),
             fmt.minorVersion(),
             profile,
             ver ? ver : "(null)",
             renderer ? renderer : "(null)");
}

static void destroyContext()
{
    const bool current = g_context && g_surface && g_context->makeCurrent(g_surface.get());
    FieldFullscreenQuad410::Destroy(current ? g_context.get() : nullptr);
    if(current)
    {
        g_context->doneCurrent();
    }
    g_context.reset();
    g_surface.reset();
}

static bool failWarmUp(const QString& reason)
{
    g_warm_error = reason;
    g_failed = true;
    LOG_WARNING("[3DSpatial] GPU effects are off: %s", reason.toUtf8().constData());
    destroyContext();
    return false;
}

static bool warmUpUnlocked()
{
    if(g_context)
    {
        return true;
    }
    if(!g_open)
    {
        g_warm_error = QStringLiteral("GPU effects are closed.");
        return false;
    }
    if(g_failed)
    {
        return false;
    }

    g_surface = std::make_unique<QOffscreenSurface>();
    g_surface->setFormat(OffscreenFormat());
    g_surface->create();
    if(!g_surface->isValid())
    {
        return failWarmUp(QStringLiteral("Offscreen surface unavailable."));
    }
    g_context = std::make_unique<QOpenGLContext>();
    g_context->setFormat(OffscreenFormat());
    if(!g_context->create())
    {
        return failWarmUp(QStringLiteral("OpenGL 4.1 Core offscreen context creation failed."));
    }

    QOpenGLContext* previous_context = QOpenGLContext::currentContext();
    QSurface* previous_surface = previous_context ? previous_context->surface() : nullptr;
    if(!g_context->makeCurrent(g_surface.get()))
    {
        return failWarmUp(QStringLiteral("OpenGL makeCurrent failed."));
    }
    logOffscreenGl();
    g_context->doneCurrent();
    restorePrevious(previous_context, previous_surface);
    g_warm_error.clear();
    return true;
}


SpatialOffscreenGlPool::Lifetime::Lifetime()
{
    std::lock_guard<std::recursive_mutex> lock(g_pool_mutex);
    g_open = true;
    g_failed = false;
}

SpatialOffscreenGlPool::Lifetime::~Lifetime()
{
    std::lock_guard<std::recursive_mutex> lock(g_pool_mutex);
    g_open = false;
    destroyContext();
}

QOpenGLContext* SpatialOffscreenGlPool::sharedContext()
{
    return g_context.get();
}

bool SpatialOffscreenGlPool::warmUp(QString* error)
{
    std::lock_guard<std::recursive_mutex> lock(g_pool_mutex);
    const bool ok = warmUpUnlocked();
    if(error)
    {
        *error = ok ? QString() : g_warm_error;
    }
    return ok;
}

SpatialOffscreenGlPool::Session::Session()
{
    g_pool_mutex.lock();
    previous_context_ = QOpenGLContext::currentContext();
    if(g_context && previous_context_ == g_context.get() && g_context->isValid())
    {
        nested_ = true;
        ok_ = true;
        return;
    }
    previous_surface_ = previous_context_ ? previous_context_->surface() : nullptr;
    ok_ = warmUpUnlocked() && g_context->makeCurrent(g_surface.get());
    if(ok_ && g_frame_depth > 0 && !g_frame_switched)
    {
        /* First GPU job of the frame: the frame keeps the context and the lock. */
        g_frame_switched = true;
        g_frame_prev_context = previous_context_;
        g_frame_prev_surface = previous_surface_;
        held_by_frame_ = true;
    }
}

SpatialOffscreenGlPool::Session::~Session()
{
    if(nested_)
    {
        g_pool_mutex.unlock();
        return;
    }
    if(held_by_frame_)
    {
        return; /* FrameScope releases the context and this lock */
    }
    if(ok_ && g_context)
    {
        g_context->doneCurrent();
    }
    restorePrevious(previous_context_, previous_surface_);
    g_pool_mutex.unlock();
}

SpatialOffscreenGlPool::FrameScope::FrameScope()
{
    ++g_frame_depth;
}

SpatialOffscreenGlPool::FrameScope::~FrameScope()
{
    if(--g_frame_depth > 0 || !g_frame_switched)
    {
        return;
    }
    g_frame_switched = false;
    if(g_context && QOpenGLContext::currentContext() == g_context.get())
    {
        g_context->doneCurrent();
    }
    restorePrevious(g_frame_prev_context, g_frame_prev_surface);
    g_pool_mutex.unlock(); /* taken by the Session that switched in */
}
