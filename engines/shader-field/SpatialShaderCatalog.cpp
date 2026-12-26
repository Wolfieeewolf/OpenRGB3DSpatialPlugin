// SPDX-License-Identifier: GPL-2.0-or-later

#include "SpatialShaderCatalog.h"
#include "HexColor.h"
#include "OpenRGB3DSpatialPlugin.h"
#include "PluginSettingsPaths.h"

#include <QDirIterator>
#include <QFile>
#include <QHash>
#include <QTextStream>
#include <algorithm>

namespace SpatialShaderCatalog
{

/** Header keys are lower case words, so no line of a shader can pass for one. */
static bool IsHeaderKey(const QString& text)
{
    return !text.isEmpty() && std::all_of(text.cbegin(), text.cend(), [](QChar c) {
        return (c >= QLatin1Char('a') && c <= QLatin1Char('z')) || c == QLatin1Char('_');
    });
}

/** `# text`, but not `#define`. */
static bool IsComment(const QString& line)
{
    return line == QLatin1String("#") || line.startsWith(QLatin1String("# "));
}

LookFile ReadLook(const QString& path)
{
    constexpr qint64 kMaxBytes = 512 * 1024;
    LookFile look;
    QFile file(path);
    if(!file.open(QIODevice::ReadOnly | QIODevice::Text) || file.size() > kMaxBytes)
    {
        return look;
    }
    QTextStream stream(&file);
    QString line;
    while(stream.readLineInto(&line))
    {
        const QString trimmed = line.trimmed();
        if(trimmed.isEmpty() || IsComment(trimmed))
        {
            continue;
        }
        const QString key = trimmed.section(QLatin1Char(':'), 0, 0).trimmed();
        if(!trimmed.contains(QLatin1Char(':')) || !IsHeaderKey(key))
        {
            look.body = line + QLatin1Char('\n') + stream.readAll();
            break;
        }
        look.header.push_back({key, trimmed.section(QLatin1Char(':'), 1).trimmed()});
    }
    return look;
}

QString LoadEffectShader(const QString& id)
{
    /* A bare name, never a path. */
    if(!OpenRGB3DSpatialPlugin::APIPointer || !FilePaths::IsLeaf(id.toStdString()))
    {
        return QString();
    }
    const QString root = FilePaths::ToQString(PluginSettingsPaths::EffectsDir(OpenRGB3DSpatialPlugin::APIPointer));
    QDirIterator it(root, {id + QStringLiteral(".fs")}, QDir::Files, QDirIterator::Subdirectories);
    return it.hasNext() ? ReadLook(it.next()).body : QString();
}

QString UserShadersFolderPath()
{
    if(!OpenRGB3DSpatialPlugin::APIPointer)
    {
        return QString();
    }
    return FilePaths::ToQString(PluginSettingsPaths::ShaderFieldDir(OpenRGB3DSpatialPlugin::APIPointer));
}

std::vector<RGBColor> ReadColors(const QString& text)
{
    std::vector<RGBColor> colors;
    for(const QString& word : text.split(QLatin1Char(' '), Qt::SkipEmptyParts))
    {
        bool ok = false;
        const unsigned int rgb = word.toUInt(&ok, 16);
        colors.push_back(ok ? ColorFromHexValue(rgb) : 0);
    }
    return colors;
}

bool ReadSliderLine(const QString& text, SliderLine* out)
{
    const QStringList parts = text.split(QLatin1Char('|'));
    const QStringList words = parts[0].split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if(words.size() < 4)
    {
        return false;
    }
    out->key = words[0];
    out->min = words[1].toInt();
    out->max = std::max(out->min, words[2].toInt());
    out->value = std::clamp(words[3].toInt(), out->min, out->max);
    out->words = words.mid(4);
    out->label = parts.value(1).trimmed();
    out->tip = parts.mid(2).join(QLatin1Char('|')).trimmed();
    return true;
}

QList<ExtraParamSlider> ExtraParamSliders(const LookFile& look)
{
    QStringList params;
    QHash<QString, ExtraParamSlider> sliders;
    for(const LookFile::Line& line : look.header)
    {
        SliderLine slider;
        if(line.key == QLatin1String("param") && !line.value.isEmpty())
        {
            params << line.value.split(QLatin1Char(' '), Qt::SkipEmptyParts).last();
        }
        else if(line.key == QLatin1String("slider") && ReadSliderLine(line.value, &slider))
        {
            ExtraParamSlider s;
            s.name = slider.key;
            s.label = slider.label.isEmpty() ? slider.key : slider.label;
            if(!s.label.endsWith(QLatin1Char(':')))
            {
                s.label += QLatin1Char(':');
            }
            s.tip = slider.tip;
            s.min = slider.min;
            s.max = slider.max;
            s.def = slider.value;
            s.pct = slider.words.contains(QLatin1String("pct")) || slider.words.contains(QLatin1String("unit"));
            sliders.insert(s.name, s);
        }
    }
    QList<ExtraParamSlider> out;
    for(const QString& param : params.mid(4, 4))
    {
        ExtraParamSlider s = sliders.value(param);
        if(s.name.isEmpty())
        {
            s.name = param;
            s.label = param + QLatin1Char(':');
        }
        out << s;
    }
    return out;
}

} // namespace SpatialShaderCatalog
