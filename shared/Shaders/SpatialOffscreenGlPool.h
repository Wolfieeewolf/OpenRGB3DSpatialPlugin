// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QString>

class QOffscreenSurface;
class QOpenGLContext;
class QSurface;

/**
 * One shared offscreen GL context for all volume/strip/shader-field assists.
 * Creating a context per effect destabilizes Windows drivers when combined
 * with the main viewport context.
 *
 * Format matches the room viewport: OpenGL 4.1 Core (no MSAA). The pool
 * context shares with the host QOpenGLWidget context. After each Session,
 * restore the host via QOpenGLWidget::makeCurrent (never raw makeCurrent on
 * the widget context).
 */
class SpatialOffscreenGlPool
{
public:
    using HostMakeCurrentFn = void (*)(void* user);

    /** Call from LEDViewport3D::initializeGL once the host GL stack is live. */
    static void notifyHostContextReady();

    /** Register QOpenGLWidget::makeCurrent + host context for shareContext. */
    static void setHostMakeCurrent(HostMakeCurrentFn fn, void* user, QOpenGLContext* host_context);
    static void clearHostMakeCurrent(void* user);

    static bool hostContextReady();

    static QOpenGLContext* sharedContext();
    static QOffscreenSurface* sharedSurface();

    /** Create the shared 4.1 Core context if needed (does not leave it current). */
    static bool warmUp(QString* error = nullptr);

    /** RAII: serializes makeCurrent/doneCurrent for all field-engine GL work.
     *  Inside a FrameScope the first Session switches to the pool context and the frame keeps
     *  it (and the pool lock) until the scope ends; later Sessions in that frame cost nothing.
     *  A Session started while the pool context is already current never switches. */
    class Session
    {
    public:
        Session();
        ~Session();

        explicit operator bool() const { return ok_; }

    private:
        bool ok_ = false;
        bool nested_ = false;        /* pool context was already current: nothing to undo */
        bool held_by_frame_ = false; /* the FrameScope restores the previous context */
        QOpenGLContext* previous_context_ = nullptr;
        QSurface* previous_surface_ = nullptr;
        bool previous_was_host_ = false;
    };

    /** RAII around one effect / Action frame (window thread). Switching GL contexts per GPU
     *  job (several per effect per frame, each with a doneCurrent flush and a host restore)
     *  cost more than many of the jobs: now it happens at most once in and once out per frame,
     *  and not at all when the frame does no GPU work. */
    class FrameScope
    {
    public:
        FrameScope();
        ~FrameScope();
        FrameScope(const FrameScope&) = delete;
        FrameScope& operator=(const FrameScope&) = delete;
    };

private:
    SpatialOffscreenGlPool() = delete;
};
