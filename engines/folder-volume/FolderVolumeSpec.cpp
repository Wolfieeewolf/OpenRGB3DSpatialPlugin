// SPDX-License-Identifier: GPL-2.0-or-later

#include "FolderVolumeEffect.h"
#include "EffectListManager3D.h"
#include "HexColor.h"
#include "OpenRGB3DSpatialPlugin.h"
#include "PlayerEngines.h"
#include "PluginSettingsPaths.h"
#include "SpatialShaderCatalog.h"
#include "SpatialPatternKernels/SpatialPatternKernels.h"
#include "gpu/GpuField.h"

#include <QDirIterator>
#include <QFileInfo>
#include <QString>
#include <algorithm>
#include <utility>

static RGBColor ColorFromHex(const QString& text)
{
    bool ok = false;
    const unsigned int rgb = text.toUInt(&ok, 16);
    return ok ? ColorFromHexValue(rgb) : 0;
}

/** `@chooser:0,2,5` on a control: it shows only while the chooser is on one of those entries. */
static void ReadWhen(const QString& word, const QString& control, FolderVolumeSpec& spec)
{
    const int at = word.indexOf(QLatin1Char('@'));
    if(at < 0)
    {
        return;
    }
    FolderVolumeSpec::When when;
    when.control = control.toStdString();
    when.chooser = word.mid(at + 1).section(QLatin1Char(':'), 0, 0).toStdString();
    for(const QString& entry : word.section(QLatin1Char(':'), 1).split(QLatin1Char(','), Qt::SkipEmptyParts))
    {
        when.entries.push_back(entry.toInt());
    }
    spec.whens.push_back(std::move(when));
}

/** The words of a `global:` line: which of the plugin's own controls the look uses. */
static void ReadGlobals(const QString& value, FolderVolumeSpec& spec)
{
    struct Global
    {
        const char* name;
        bool FolderVolumeSpec::* flag;
    };
    static const Global kGlobals[] = {
        {"speed", &FolderVolumeSpec::show_speed},
        {"brightness", &FolderVolumeSpec::show_brightness},
        {"frequency", &FolderVolumeSpec::show_frequency},
        {"detail", &FolderVolumeSpec::show_detail},
        {"size", &FolderVolumeSpec::show_size},
        {"fps", &FolderVolumeSpec::show_fps},
        {"color", &FolderVolumeSpec::show_color},
        {"surface", &FolderVolumeSpec::show_surface},
        {"path", &FolderVolumeSpec::show_path},
        {"thickness", &FolderVolumeSpec::show_thickness},
        {"edge", &FolderVolumeSpec::show_edge},
        {"count", &FolderVolumeSpec::show_count},
        {"plane", &FolderVolumeSpec::show_plane},
        {"bands", &FolderVolumeSpec::height_bands},
        {"media", &FolderVolumeSpec::uses_media},
        {"audio", &FolderVolumeSpec::uses_audio},
    };
    for(const QString& word : value.split(QLatin1Char(' '), Qt::SkipEmptyParts))
    {
        const QString name = word.section(QLatin1Char('@'), 0, 0);
        ReadWhen(word, name, spec);
        for(const Global& global : kGlobals)
        {
            if(name == QLatin1String(global.name))
            {
                spec.*global.flag = true;
            }
        }
    }
}

/** How the shader's result becomes a colour. */
static void ReadFinish(const QString& value, FolderVolumeSpec& spec)
{
    if(value == QLatin1String("depth"))
    {
        spec.finish_depth = true;
    }
    else if(value == QLatin1String("rgb"))
    {
        spec.finish_rgb = true;
    }
    else if(value == QLatin1String("light"))
    {
        spec.finish_light = true;
    }
    else if(value == QLatin1String("hex"))
    {
        spec.finish_hex = true;
    }
    else if(value == QLatin1String("atlas"))
    {
        spec.finish_hex = true;
        spec.finish_atlas = true;
    }
    else if(value == QLatin1String("surface"))
    {
        spec.finish_surface = true;
    }
    else if(value == QLatin1String("audio"))
    {
        spec.finish_audio = true;
    }
}

static void ReadSlider(const QString& value, FolderVolumeSpec& spec)
{
    SpatialShaderCatalog::SliderLine line;
    if(!SpatialShaderCatalog::ReadSliderLine(value, &line))
    {
        return;
    }
    FolderVolumeSpec::Slider slider;
    slider.key = line.key.toStdString();
    slider.min = line.min;
    slider.max = line.max;
    slider.value = line.value;
    slider.label = line.label;
    slider.tip = line.tip;
    slider.save_unit = line.words.contains(QLatin1String("unit"));
    slider.show_percent = line.words.contains(QLatin1String("pct"));
    for(const QString& word : line.words)
    {
        ReadWhen(word, line.key, spec);
    }
    spec.steps.push_back({1, (int)spec.sliders.size()});
    spec.sliders.push_back(std::move(slider));
}

/** `key start @chooser:entries | Label`. */
static void ReadCombo(const QString& value, FolderVolumeSpec& spec)
{
    const QStringList words = value.section(QLatin1Char('|'), 0, 0).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if(words.isEmpty())
    {
        return;
    }
    for(const QString& word : words)
    {
        ReadWhen(word, words[0], spec);
    }
    const QString label = value.section(QLatin1Char('|'), 1).trimmed();
    spec.steps.push_back({2, (int)spec.combos.size()});
    spec.combos.push_back({words[0].toStdString(), label.isEmpty() ? words[0] : label, words.value(1).toInt(), {}});
}

static void AddPattern(const QString& name, const QString& tip, FolderVolumeSpec& spec)
{
    if(spec.patterns.empty())
    {
        spec.steps.push_back({0, 0});
    }
    spec.patterns.push_back({name, tip});
}

static FolderVolumeSpec ReadSpec(const QString& path)
{
    FolderVolumeSpec spec;
    spec.shader_id = QFileInfo(path).completeBaseName().toStdString();
    spec.ui_name = spec.shader_id;
    for(const SpatialShaderCatalog::LookFile::Line& line : SpatialShaderCatalog::ReadLook(path).header)
    {
        const QString& key = line.key;
        const QString& val = line.value;
        if(key == QLatin1String("class"))
        {
            spec.class_name = val.toStdString();
        }
        else if(key == QLatin1String("name"))
        {
            spec.ui_name = val.toStdString();
        }
        else if(key == QLatin1String("global"))
        {
            ReadGlobals(val, spec);
        }
        else if(key == QLatin1String("finish"))
        {
            ReadFinish(val, spec);
        }
        else if(key == QLatin1String("param"))
        {
            spec.params.push_back(val.toStdString());
        }
        else if(key == QLatin1String("colors"))
        {
            for(const QString& color : val.split(QLatin1Char(' '), Qt::SkipEmptyParts))
            {
                spec.colors.push_back(ColorFromHex(color));
            }
        }
        else if(key == QLatin1String("slider"))
        {
            ReadSlider(val, spec);
        }
        else if(key == QLatin1String("combo"))
        {
            ReadCombo(val, spec);
        }
        else if(key == QLatin1String("option") && !spec.combos.empty())
        {
            spec.combos.back().options.push_back({val, QString()});
        }
        else if(key == QLatin1String("pattern") && !val.isEmpty())
        {
            AddPattern(val.section(QLatin1Char('|'), 0, 0).trimmed(), val.section(QLatin1Char('|'), 1).trimmed(), spec);
        }
        else if(key == QLatin1String("pattern_source") && val == QLatin1String("kernels"))
        {
            spec.pattern_from_kernels = true;
            for(int i = 0; i < SpatialPatternKernelCount(); ++i)
            {
                AddPattern(QString::fromUtf8(SpatialPatternKernelDisplayName(i)), QString(), spec);
            }
        }
        else if(key == QLatin1String("pattern_key"))
        {
            spec.pattern_key = val.toStdString();
        }
        else if(key == QLatin1String("pattern_index"))
        {
            spec.pattern_index_default = val.toInt();
        }
        else if(key == QLatin1String("pattern_label"))
        {
            spec.pattern_label = val;
        }
        else if(key == QLatin1String("flow"))
        {
            spec.flow.push_back(val.toFloat());
        }
        else if(key == QLatin1String("sample"))
        {
            spec.sample_room = val == QLatin1String("room");
        }
        else if(key == QLatin1String("speed"))
        {
            spec.speed = std::clamp(val.toInt(), 0, 200);
        }
        else if(key == QLatin1String("resolution"))
        {
            /* How fine the room grid's picture is; the lights run the shader where they are. */
            spec.resolution = std::clamp(val.toInt(), 0, GpuField::kMaxVolumeEdge);
        }
        else if(key == QLatin1String("particles"))
        {
            spec.particles = std::clamp(val.toInt(), 0, GpuField::kMaxParticles);
        }
        else if(key == QLatin1String("rainbow"))
        {
            spec.rainbow = val == QLatin1String("true");
        }
        else if(key == QLatin1String("audio_preset"))
        {
            spec.audio_preset = val.toStdString();
        }
        else if(key == QLatin1String("audio_media"))
        {
            spec.audio_media = val.toStdString();
        }
        else if(key == QLatin1String("shader"))
        {
            spec.shader_override = val.toStdString();
        }
        else if(key == QLatin1String("media_layout"))
        {
            spec.media_layout = val.toStdString();
        }
        else if(key == QLatin1String("instances"))
        {
            spec.effect_instances = std::max(0, val.toInt());
        }
    }
    return spec;
}

void RegisterFolderVolumeEffects()
{
    OpenRGBPluginAPIInterface* rm = OpenRGB3DSpatialPlugin::APIPointer;
    if(!rm)
    {
        return;
    }
    const std::pair<const char*, filesystem::path> folders[] = {
        {"Volume", PluginSettingsPaths::VolumeEffectsDir(rm)},
        {"Audio", PluginSettingsPaths::AudioEffectsDir(rm)},
        {"Media", PluginSettingsPaths::MediaEffectsDir(rm)},
    };
    for(const std::pair<const char*, filesystem::path>& folder : folders)
    {
        QDirIterator files(FilePaths::ToQString(folder.second), {QStringLiteral("*.fs")}, QDir::Files,
                           QDirIterator::Subdirectories);
        while(files.hasNext())
        {
            FolderVolumeSpec spec = ReadSpec(files.next());
            if(spec.class_name.empty())
            {
                continue;
            }
            spec.category = folder.first;
            EffectListManager3D::get()->RegisterEffect({
                spec.class_name, spec.ui_name, spec.category, "", "",
                [spec]() { return new FolderVolumeEffect(spec); }});
        }
    }
}
