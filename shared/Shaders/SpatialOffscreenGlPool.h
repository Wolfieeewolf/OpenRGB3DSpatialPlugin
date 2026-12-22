// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QString>

class QOffscreenSurface;
class QOpenGLContext;
class QSurface;

/**
 * One offscreen GL context (OpenGL 4.1 Core) for all volume/strip/shader-field work.
 * Creating a context per effect destabilizes Windows drivers. It shares nothing with the
 * 3D view: overlay pictures cross as plain pixels, so effects run whether or not the view
 * has ever been shown. Window thread only.
 */
class SpatialOffscreenGlPool
{
public:
    /** RAII: GPU work is possible while one exists (the plugin tab owns it). The context is made
     *  on first use and destroyed with this; later Sessions fail instead of reviving it. */
    class Lifetime
    {
    public:
        Lifetime();
        ~Lifetime();
        Lifetime(const Lifetime&) = delete;
        Lifetime& operator=(const Lifetime&) = delete;
    };

    /** The pool's context; null until the first Session or warmUp. */
    static QOpenGLContext* sharedContext();

    /** Create the context if needed (does not leave it current). */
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
    };

    /** RAII around one effect / Action frame (window thread). Switching GL contexts per GPU
     *  job (several per effect per frame, each with a doneCurrent flush and a restore)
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
