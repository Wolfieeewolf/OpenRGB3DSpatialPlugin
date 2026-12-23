// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef GPUSUPPORT_H
#define GPUSUPPORT_H

#include <QByteArray>
#include <QRhiWidget>
#include <QString>

#include <rhi/qrhi.h>

/** What everything drawing through QRhi (Qt's one layer over Direct3D, Metal and OpenGL) shares. */
namespace GpuSupport
{
/** QRhi may change between Qt minor versions: false when OpenRGB runs another one than this plugin
 *  was built with. Nothing may use QRhi then. */
bool QtMatches();

/** The graphics API for our widgets, for QRhiWidget::setApi() in their constructor: Direct3D 11, Metal,
 *  or OpenGL on Linux. A window can only use one, so on Windows this is OpenGL when another plugin
 *  already has an OpenGL widget, or when the plugin's settings say "graphics_api": "opengl" (a way
 *  out when a Direct3D driver misbehaves). */
QRhiWidget::Api WidgetApi();

/** A shader of ours, `name` below resources/shaders. A line #include "other.glsl", also from there, is
 *  replaced by that file. */
QByteArray ShaderFile(const QString& name);

/** Compile a shader for the graphics API in use. `source` has no #version line and uses
 *  UNIFORMS(slot), TEXTURE(slot), VERTEX_ID and INSTANCE_ID for what differs between APIs.
 *  KEEP_LOOP before a for loop with a big body: Direct3D's compiler unrolls it otherwise, which can
 *  take minutes.
 *  The result is kept on disk under `name` (a plain file name), so the next start is quick.
 *  Any thread. Not valid when it doesn't compile; the reason goes to `error`, or else to the log. */
QShader Bake(QRhi::Implementation api, QShader::Stage stage, const QString& name, const QByteArray& source,
             QString* error = nullptr);
}

#endif
