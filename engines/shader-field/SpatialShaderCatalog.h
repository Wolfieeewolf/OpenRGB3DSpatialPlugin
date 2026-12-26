// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SPATIALSHADERCATALOG_H
#define SPATIALSHADERCATALOG_H

#include "RGBController.h"

#include <QList>
#include <QString>
#include <QStringList>

#include <vector>

/** The look files in the effects folder: `key: value` header lines, then the shader. */
namespace SpatialShaderCatalog
{

struct LookFile
{
    struct Line
    {
        QString key;
        QString value;
    };
    QList<Line> header;
    QString body;
};
/** The header ends at the first line that is neither `key: value`, a `# comment` nor empty. An unreadable
 *  file reads as an empty one. */
LookFile ReadLook(const QString& path);

/** The shader of the look with this file name (no folder, no extension); empty when there is none. */
QString LoadEffectShader(const QString& id);

QString UserShadersFolderPath();

/** A `slider:` header line: `key min max start [words] | Label | tip`. */
struct SliderLine
{
    QString key;
    int min = 0;
    int max = 100;
    int value = 0;
    QStringList words;
    QString label;
    QString tip;
};
bool ReadSliderLine(const QString& text, SliderLine* out);
/** A `colors:` line: RRGGBB, with spaces between. */
std::vector<RGBColor> ReadColors(const QString& text);

/** One on-screen slider for a header param beyond the four engine params. */
struct ExtraParamSlider
{
    QString name;     /* param / slider key, used to save the value */
    QString label;
    QString tip;
    int min = 0;
    int max = 100;
    int def = 0;
    bool pct = false; /* pct / unit → value / 100 in u_params */
};
/** Sliders for u_params[4..7] in `param:` order (params with no `slider:` line get 0..100 / 0). */
QList<ExtraParamSlider> ExtraParamSliders(const LookFile& look);

} // namespace SpatialShaderCatalog

#endif
