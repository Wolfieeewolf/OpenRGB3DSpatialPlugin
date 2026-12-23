// SPDX-License-Identifier: GPL-2.0-or-later

#include "ShaderField.h"
#include "SpatialShaderCatalog.h"
#include "PluginUiUtils.h"
#include "OpenRGB3DSpatialPlugin.h"
#include "EffectListManager3D.h"
#include "EffectUiRows.h"
#include "GpuRoomGridOverlay.h"

#include <QDir>
#include <QFile>
#include <QTextStream>
#include <QFileInfo>
#include <algorithm>
#include <cmath>

static ShaderFieldSpec ReadShaderFieldSpec(const QString& path)
{
    ShaderFieldSpec spec;
    const QFileInfo fi(path);
    spec.path = fi.absoluteFilePath();
    spec.class_name = fi.completeBaseName().toStdString();
    spec.ui_name = spec.class_name;

    QFile file(path);
    if(!file.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        return spec;
    }
    constexpr qint64 kMaxSpecBytes = 512 * 1024;
    if(file.size() < 0 || file.size() > kMaxSpecBytes)
    {
        return spec;
    }
    QTextStream stream(&file);
    while(!stream.atEnd())
    {
        const QString line = stream.readLine().trimmed();
        if(line.isEmpty() || line.startsWith(QLatin1Char('#')))
        {
            continue;
        }
        const int colon = line.indexOf(QLatin1Char(':'));
        if(colon <= 0)
        {
            break;
        }
        const QString key = line.left(colon).trimmed();
        const QString val = line.mid(colon + 1).trimmed();
        if(key == QStringLiteral("class") && !val.isEmpty())
        {
            spec.class_name = val.toStdString();
        }
        else if(key == QStringLiteral("name") && !val.isEmpty())
        {
            spec.ui_name = val.toStdString();
        }
        else if(key == QStringLiteral("description") && !val.isEmpty())
        {
            spec.description = val.toStdString();
        }
    }
    return spec;
}


void RegisterShaderFieldEffects()
{
    if(!OpenRGB3DSpatialPlugin::APIPointer)
    {
        return;
    }
    SpatialShaderCatalog::EnsureUserShadersFolder();
    const QString root = SpatialShaderCatalog::UserShadersFolderPath();
    if(root.isEmpty())
    {
        return;
    }
    QDir dir(root);
    if(!dir.exists())
    {
        return;
    }
    const QFileInfoList files =
        dir.entryInfoList(QStringList() << QStringLiteral("*.fs"), QDir::Files, QDir::Name);
    for(const QFileInfo& fi : files)
    {
        ShaderFieldSpec spec = ReadShaderFieldSpec(fi.absoluteFilePath());
        if(spec.class_name.empty())
        {
            continue;
        }
        const std::string class_name = spec.class_name;
        const std::string ui_name = spec.ui_name.empty() ? class_name : spec.ui_name;
        EffectListManager3D::get()->RegisterEffect(
            class_name,
            ui_name,
            "Shader Field",
            "",
            "",
            [spec]() { return new ShaderField(spec); });
    }
}

ShaderField::ShaderField(ShaderFieldSpec spec, QWidget* parent)
    : SpatialEffect3D(parent)
    , spec_(std::move(spec))
{
    /* The room grid's picture; the lights run the shader where they are. */
    field_.SetSize(QSize(1024, 576));
    LoadShaderBody();
}

void ShaderField::LoadShaderBody()
{
    const QString body = SpatialShaderCatalog::LoadShaderBodyFromPath(spec_.path);
    if(body.trimmed().isEmpty())
    {
        return;
    }
    /* Specs only — user values in extra_raw_ survive a reload (missing ones use the default). */
    extra_specs_ = SpatialShaderCatalog::LoadExtraParamSliders(spec_.path);
    field_.SetBody(body, QFileInfo(spec_.path).fileName());
}

void ShaderField::PrepareGpuFields(std::uint64_t /*render_sequence*/, float time_sec, const GridContext3D& /*grid*/)
{
    if(!SyncUniforms(time_sec))
    {
        ShowCompileError();
    }
}

void ShaderField::ShowCompileError()
{
    if(compile_log_label)
    {
        const QString error = field_.Error();
        compile_log_label->setVisible(!error.isEmpty());
        compile_log_label->setText(error.left(280));
    }
}

EffectInfo3D ShaderField::GetEffectInfo() const
{
    EffectInfo3D info{};
    info.effect_name = spec_.ui_name.empty() ? "Shader Field" : spec_.ui_name.c_str();
    info.effect_description =
        spec_.description.empty()
            ? "Projects a 2D GPU shader pattern onto your room. "
              "Projection picks how it maps; Speed/Frequency/Size/Detail plus Contrast/Hue drive the look."
            : spec_.description.c_str();
    info.category = "Shader Field";
    info.effect_type = SPATIAL_EFFECT_SHADER_FIELD;
    info.is_reversible = false;
    info.supports_random = false;
    info.max_speed = 200;
    info.min_speed = 0;
    info.user_colors = 0;
    info.has_custom_settings = true;
    info.needs_3d_origin = true;
    info.needs_frequency = true;
    info.use_size_parameter = true;
    info.show_speed_control = true;
    info.show_brightness_control = true;
    info.show_frequency_control = true;
    info.show_size_control = true;
    info.show_color_controls = false;
    info.supports_height_bands = false;
    info.supports_strip_colormap = false;
    return info;
}

int ShaderField::NormalizeProjectionMode(int mode)
{
    if(mode == PROJ_CUBE_FACE)
    {
        return PROJ_TRIPLANAR;
    }
    return std::clamp(mode, 0, static_cast<int>(PROJ_TRIPLANAR));
}

bool ShaderField::SyncUniforms(float time)
{
    float params[8] = {};
    const float zoom = std::clamp(GetNormalizedSize(), 0.25f, 3.0f);
    const float detail = std::clamp(GetNormalizedDetail(), 0.05f, 1.0f);
    const float hue = std::fmod(hue_shift + time * GetColorCycleHz() + 1.0f, 1.0f);
    params[0] = zoom;
    params[1] = std::clamp(contrast, 0.35f, 2.5f);
    params[2] = hue;
    params[3] = detail;
    const int extra_n = std::min(4, (int)extra_specs_.size());
    for(int i = 0; i < extra_n; ++i)
    {
        const SpatialShaderCatalog::ExtraParamSlider& s = extra_specs_[i];
        const float raw = (float)ExtraRaw(s);
        params[4 + i] = s.pct ? raw / 100.0f : raw;
    }
    /* u_time contract (all engines): Speed-scaled seconds, = wall seconds at Speed 100. */
    return field_.Prepare(GetMotionSeconds(time), params, 8);
}

nlohmann::json ShaderField::SaveSettings() const
{
    nlohmann::json j = SpatialEffect3D::SaveSettings();
    j["projection_mode"] = NormalizeProjectionMode(projection_mode);
    j["shader_contrast"] = contrast;
    j["shader_hue_shift"] = hue_shift;
    if(!extra_raw_.empty())
    {
        nlohmann::json extra = nlohmann::json::object();
        for(const std::pair<const std::string, int>& kv : extra_raw_)
        {
            extra[kv.first] = kv.second;
        }
        j["shader_extra"] = extra;
    }
    return j;
}

int ShaderField::ExtraRaw(const SpatialShaderCatalog::ExtraParamSlider& s) const
{
    const std::map<std::string, int>::const_iterator it = extra_raw_.find(s.name.toStdString());
    const int lo = std::min(s.min, s.max);
    const int hi = std::max(s.min, s.max);
    return std::clamp(it != extra_raw_.end() ? it->second : s.def, lo, hi);
}

void ShaderField::LoadSettings(const nlohmann::json& settings)
{
    SpatialEffect3D::LoadSettings(settings);
    if(settings.contains("projection_mode") && settings["projection_mode"].is_number_integer())
    {
        projection_mode = NormalizeProjectionMode(settings["projection_mode"].get<int>());
        SyncProjectionComboToMode();
    }
    if(settings.contains("shader_contrast") && settings["shader_contrast"].is_number())
    {
        contrast = std::clamp(settings["shader_contrast"].get<float>(), 0.35f, 2.5f);
    }
    if(settings.contains("shader_hue_shift") && settings["shader_hue_shift"].is_number())
    {
        hue_shift = std::clamp(settings["shader_hue_shift"].get<float>(), 0.0f, 1.0f);
    }
    if(contrast_slider)
    {
        contrast_slider->setValue((int)std::lround(contrast * 100.0f));
    }
    if(hue_slider)
    {
        hue_slider->setValue((int)std::lround(hue_shift * 1000.0f));
    }
    extra_raw_.clear();
    if(settings.contains("shader_extra") && settings["shader_extra"].is_object())
    {
        for(nlohmann::json::const_iterator it = settings["shader_extra"].begin(); it != settings["shader_extra"].end(); ++it)
        {
            if(it.value().is_number())
            {
                extra_raw_[it.key()] = (int)std::lround(it.value().get<double>());
            }
        }
    }
    for(int i = 0; i < (int)extra_sliders_.size() && i < (int)extra_specs_.size(); ++i)
    {
        if(extra_sliders_[(size_t)i])
        {
            /* Same as contrast/hue: setValue also refreshes the row's value label. */
            extra_sliders_[(size_t)i]->setValue(ExtraRaw(extra_specs_[i]));
        }
    }
}

bool ShaderField::TryFillGpuRoomGridOverlayLayer(GpuRoomGridOverlayLayer& out,
                                                 const GridContext3D& grid,
                                                 float /*time_sec*/)
{
    if(!OverlayLayerAbiOk(out))
    {
        return false; /* caller built against another layout — skip, never overwrite */
    }
    /* A preview is drawn once, so it needs this very picture. */
    const QByteArray picture = field_.Picture(grid.IsPreview());
    if(picture.isEmpty())
    {
        return false;
    }
    FillFrame(out, grid);
    out.tex_w = field_.PictureSize().width();
    out.tex_h = field_.PictureSize().height();
    out.atlas_rgba.assign(picture.cbegin(), picture.cend());
    return true;
}

bool ShaderField::FillLightsLayer(GpuRoomGridOverlayLayer& out, const GridContext3D& grid, float /*time_sec*/)
{
    const std::shared_ptr<EffectGpu::Job> look =
        field_.AtPoints(VolumePlace(grid), NormalizeProjectionMode(projection_mode));
    if(!look)
    {
        return false;
    }
    FillFrame(out, grid);
    out.lights_first = look;
    return true;
}

void ShaderField::FillFrame(GpuRoomGridOverlayLayer& out, const GridContext3D& grid)
{
    out = GpuRoomGridOverlayLayer{};
    out.kind = GpuRoomGridOverlayLayer::KindProjected2D;
    out.projection = NormalizeProjectionMode(projection_mode);
    FillOverlayVolumeFrame(out, grid);
}
