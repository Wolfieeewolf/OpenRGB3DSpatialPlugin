// SPDX-License-Identifier: GPL-2.0-or-later

#include "ShaderField.h"
#include "SpatialShaderCatalog.h"
#include "MediaTextureEffectUtils.h"
#include "PluginUiUtils.h"
#include "OpenRGB3DSpatialPlugin.h"
#include "EffectListManager3D.h"
#include "EffectUiRows.h"
#include "GpuRoomGridOverlay.h"
#include "SpatialOffscreenGlPool.h"

#include <QVBoxLayout>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QPushButton>
#include <QTextStream>
#include <QFileInfo>
#include <QUrl>
#include <algorithm>
#include <cmath>
#include <cstring>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif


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
    shader_engine = new SpatialShaderEngine(this);
    /* Atlas size is for overlay only; LEDs evaluate spatialMain at exact UVs on GPU. */
    shader_engine->setRenderSize(1024, 576);
    connect(shader_engine,
            &SpatialShaderEngine::compileMessage,
            this,
            &ShaderField::OnCompileMessage,
            Qt::QueuedConnection);

    LoadShaderBody();

    connect(this, &SpatialEffect3D::ParametersChanged, this, [this]() {
        last_uniform_sequence = 0;
        last_uniform_time = -1.0f;
    });
}

ShaderField::~ShaderField()
{
    if(shader_engine)
    {
        shader_engine->stop();
    }
}

void ShaderField::EnsureShaderEngineRunning()
{
    if(shader_engine)
    {
        shader_engine->start();
    }
}

void ShaderField::LoadShaderBody()
{
    if(!shader_engine)
    {
        return;
    }
    const QString body = SpatialShaderCatalog::LoadShaderBodyFromPath(spec_.path);
    if(body.trimmed().isEmpty())
    {
        return;
    }
    /* Specs only — user values in extra_raw_ survive a reload (missing ones use the default). */
    extra_specs_ = SpatialShaderCatalog::LoadExtraParamSliders(spec_.path);
    last_uniform_sequence = 0;
    last_uniform_time = -1.0f;
    shader_engine->setFragmentBody(body);
    EnsureShaderEngineRunning();
}

void ShaderField::PrepareGpuFields(std::uint64_t /*render_sequence*/, float time_sec, const GridContext3D& /*grid*/)
{
    true_sample_map_.clear();
    true_samples_ready_ = false;
    if(!shader_engine)
    {
        return;
    }
    shader_engine->start();
    SyncUniforms(time_sec);
    /* Compile programs; LED colours come from BakeTrueGpuVolumeSamples. */
    if(!shader_engine->ensureReady())
    {
        if(compile_log_label && !shader_engine->lastError().isEmpty())
        {
            compile_log_label->setVisible(true);
            compile_log_label->setText(shader_engine->lastError().left(280));
        }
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
    info.show_scale_control = true;
    /* Origin-local SampleVolumeLocalUv01 + stack Spatial Anchor — match Volume UI. */
    info.show_position_offset_control = true;
    info.show_color_controls = false;
    info.supports_height_bands = false;
    info.supports_strip_colormap = false;
    return info;
}

void ShaderField::SetupCustomUI(QWidget* parent)
{
    QWidget* w = new QWidget();
    QVBoxLayout* layout = new QVBoxLayout(w);
    layout->setContentsMargins(0, 0, 0, 0);
    const auto on_changed = [this]() { emit ParametersChanged(); };
    const auto pct_format = [](int v) { return QString::number(v) + QStringLiteral("%"); };

    QLabel* help = new QLabel(
        QStringLiteral(
            "Shader Field paints a moving 2D pattern, then samples it onto LEDs.\n"
            "This look is a .fs file in library/shader-field (spatialMain). "
            "Projection picks which room plane is mapped; Size/Detail/Contrast/Hue drive the shader."),
        w);
    help->setWordWrap(true);
    PluginUiApplyMutedSecondaryLabel(help);
    layout->addWidget(help);

    QVBoxLayout* shader_section = EffectUiRows::AppendCollapsibleSectionBody(layout, QStringLiteral("Shader"));
    QVBoxLayout* shader_layout = shader_section ? shader_section : layout;

    EffectLabeledComboRow* projection_row = EffectUiRows::AppendComboRow(shader_layout, QStringLiteral("Projection:"));
    projection_row->setObjectName(QStringLiteral("projectionRow"));
    projection_combo = projection_row->combo();
    PopulateProjectionCombo();
    SyncProjectionComboToMode();
    projection_combo->setToolTip(QStringLiteral(
        "How the 2D shader pattern maps onto the Spatial Anchor occupancy box "
        "(target bounds AABB × Scale).\n"
        "Planes = wallpaper on that box's floor/ceiling/walls.\n"
        "Sphere / Cylinder / Radial = wrap from the Spatial Anchor.\n"
        "Box unwrap = pick the strongest face like a cube map."));
    connect(projection_combo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &ShaderField::OnProjectionModeChanged);

    EffectSliderRow* contrast_row = EffectUiRows::AppendSliderRow(
        layout,
        QStringLiteral("Contrast:"),
        35,
        250,
        (int)std::lround(contrast * 100.0f),
        QStringLiteral("Sharpens or softens the pattern."));
    contrast_row->setObjectName(QStringLiteral("contrastRow"));
    contrast_slider = contrast_row->slider();
    contrast_row->bindValueChanged(
        this,
        [this](int v) {
            contrast = std::clamp(v / 100.0f, 0.35f, 2.5f);
            last_uniform_sequence = 0;
        },
        pct_format,
        on_changed);

    EffectSliderRow* hue_row = EffectUiRows::AppendSliderRow(
        layout,
        QStringLiteral("Hue shift:"),
        0,
        1000,
        (int)std::lround(hue_shift * 1000.0f),
        QStringLiteral("Static color offset. Frequency also scrolls hue over time."));
    hue_row->setObjectName(QStringLiteral("hueShiftRow"));
    hue_slider = hue_row->slider();
    hue_row->bindValueChanged(
        this,
        [this](int v) {
            hue_shift = std::clamp(v / 1000.0f, 0.0f, 1.0f);
            last_uniform_sequence = 0;
        },
        [this](int) { return QString::number(hue_shift, 'f', 3); },
        on_changed);

    /* The look's own sliders (header `slider:` lines for u_params[4..7]) — same header
       contract Volume uses, saved per effect under "shader_extra". */
    if(extra_specs_.isEmpty())
    {
        extra_specs_ = SpatialShaderCatalog::LoadExtraParamSliders(spec_.path);
    }
    extra_sliders_.clear();
    for(int i = 0; i < std::min(4, (int)extra_specs_.size()); ++i)
    {
        const SpatialShaderCatalog::ExtraParamSlider s = extra_specs_[i];
        EffectSliderRow* row = EffectUiRows::AppendSliderRow(layout,
                                                             s.label,
                                                             std::min(s.min, s.max),
                                                             std::max(s.min, s.max),
                                                             ExtraRaw(s),
                                                             s.tip);
        row->setObjectName(QStringLiteral("extraParamRow_") + s.name);
        extra_sliders_.push_back(row->slider());
        const std::string key = s.name.toStdString();
        const bool pct = s.pct;
        row->bindValueChanged(
            this,
            [this, key](int v) {
                extra_raw_[key] = v;
                last_uniform_sequence = 0;
            },
            [pct](int v) { return pct ? QString::number(v) + QStringLiteral("%") : QString::number(v); },
            on_changed);
    }

    QPushButton* open_folder_button = new QPushButton(QStringLiteral("Open user shaders folder"), w);
    open_folder_button->setObjectName(QStringLiteral("openFolderButton"));
    open_folder_button->setToolTip(QStringLiteral(
        "Opens the library/shader-field folder. Drop .fs files that define spatialMain(). Restart OpenRGB to pick up new files."));
    shader_layout->addWidget(open_folder_button);
    connect(open_folder_button, &QPushButton::clicked, this, &ShaderField::OnOpenShadersFolder);

    compile_log_label = new QLabel(w);
    compile_log_label->setObjectName(QStringLiteral("compileLogLabel"));
    compile_log_label->setWordWrap(true);
    compile_log_label->setVisible(false);
    shader_layout->addWidget(compile_log_label);

    AddWidgetToParent(w, parent);
}

int ShaderField::NormalizeProjectionMode(int mode)
{
    if(mode == PROJ_CUBE_FACE)
    {
        return PROJ_TRIPLANAR;
    }
    return std::clamp(mode, 0, static_cast<int>(PROJ_TRIPLANAR));
}

void ShaderField::PopulateProjectionCombo()
{
    if(!projection_combo)
    {
        return;
    }
    projection_combo->clear();
    /* Display order ≠ enum order; itemData holds stable ProjectionMode ids. */
    struct ProjectionItem
    {
        const char* label;
        int mode;
    };
    const ProjectionItem items[] = {
        {"Floor (X\u2013Z)", PROJ_FLOOR},
        {"Ceiling (X\u2013Z)", PROJ_CEILING},
        {"Front wall (X\u2013Y)", PROJ_FRONT},
        {"Back wall (X\u2013Y)", PROJ_BACK},
        {"Left wall (Z\u2013Y)", PROJ_SIDE_LEFT},
        {"Right wall (Z\u2013Y)", PROJ_SIDE_RIGHT},
        {"Sphere", PROJ_SPHERE},
        {"Cylinder (Y)", PROJ_CYLINDER_Y},
        {"Radial floor", PROJ_RADIAL_XZ},
        {"Box unwrap", PROJ_TRIPLANAR},
    };
    for(const ProjectionItem& item : items)
    {
        projection_combo->addItem(QString::fromUtf8(item.label), item.mode);
    }
}

void ShaderField::SyncProjectionComboToMode()
{
    if(!projection_combo)
    {
        return;
    }
    projection_mode = NormalizeProjectionMode(projection_mode);
    const int idx = projection_combo->findData(projection_mode);
    if(idx >= 0)
    {
        projection_combo->setCurrentIndex(idx);
    }
}

void ShaderField::OnProjectionModeChanged(int index)
{
    if(!projection_combo || index < 0)
    {
        return;
    }
    const QVariant data = projection_combo->itemData(index);
    projection_mode = NormalizeProjectionMode(data.isValid() ? data.toInt() : index);
    emit ParametersChanged();
}

void ShaderField::OnOpenShadersFolder()
{
    SpatialShaderCatalog::EnsureUserShadersFolder();
    const QString path = SpatialShaderCatalog::UserShadersFolderPath();
    if(!path.isEmpty())
    {
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    }
}

void ShaderField::OnCompileMessage(const QString& message)
{
    if(compile_log_label)
    {
        const bool show = !message.isEmpty();
        compile_log_label->setVisible(show);
        compile_log_label->setText(message.left(280));
    }
}

void ShaderField::SyncUniforms(float time)
{
    if(!shader_engine)
    {
        return;
    }
    EnsureShaderEngineRunning();
    SpatialShaderUniforms u;
    /* u_time contract (all engines): Speed-scaled seconds, = wall seconds at Speed 100. */
    u.time_sec = GetMotionSeconds(time);
    const float zoom = std::clamp(GetNormalizedSize(), 0.25f, 3.0f);
    const float detail = std::clamp(GetNormalizedDetail(), 0.05f, 1.0f);
    const float hue = std::fmod(hue_shift + time * GetColorCycleHz() + 1.0f, 1.0f);
    u.params[0] = zoom;
    u.params[1] = std::clamp(contrast, 0.35f, 2.5f);
    u.params[2] = hue;
    u.params[3] = detail;
    const int extra_n = std::min(4, (int)extra_specs_.size());
    for(int i = 0; i < extra_n; ++i)
    {
        const SpatialShaderCatalog::ExtraParamSlider& s = extra_specs_[i];
        const float raw = (float)ExtraRaw(s);
        u.params[4 + i] = s.pct ? raw / 100.0f : raw;
    }
    u.param_count = 4 + extra_n;
    shader_engine->setUniforms(u);
}

/* Mirrored in ViewportShaders VolumeAtlasPoint projectUv() for the room-grid overlay — keep in sync. */
void ShaderField::SampleUv(float nx, float ny, float nz, float& u, float& v) const
{
    const int mode = NormalizeProjectionMode(projection_mode);
    bool wrap_u = false;
    switch(mode)
    {
    case PROJ_FLOOR:
        u = nx;
        v = nz;
        break;
    case PROJ_FRONT:
        u = nx;
        v = ny;
        break;
    /* Walls read like the front wall from inside the room: v = up (Y), u = the viewer's
       right. Facing left (−X) right is −Z; facing right (+X) right is +Z; facing back
       (+Z) right is −X. */
    case PROJ_SIDE_LEFT:
        u = 1.0f - nz;
        v = ny;
        break;
    case PROJ_CEILING:
        u = nx;
        v = 1.0f - nz;
        break;
    case PROJ_BACK:
        u = 1.0f - nx;
        v = ny;
        break;
    case PROJ_SIDE_RIGHT:
        u = nz;
        v = ny;
        break;
    case PROJ_CYLINDER_Y:
    {
        const float rx = nx * 2.0f - 1.0f;
        const float rz = nz * 2.0f - 1.0f;
        u = std::atan2(rz, rx) / (float)(2.0 * M_PI) + 0.5f;
        v = ny;
        wrap_u = true;
        break;
    }
    case PROJ_RADIAL_XZ:
    {
        const float rx = nx * 2.0f - 1.0f;
        const float rz = nz * 2.0f - 1.0f;
        u = std::atan2(rz, rx) / (float)(2.0 * M_PI) + 0.5f;
        /* Normalize by √2 so box corners map to v=1 (fill occupancy), not inscribed disc. */
        v = std::sqrt(rx * rx + rz * rz) / std::sqrt(2.0f);
        wrap_u = true;
        break;
    }
    case PROJ_TRIPLANAR:
    {
        /* PROJ_CUBE_FACE (10) is coerced to TRIPLANAR in NormalizeProjectionMode. */
        const float ax = std::fabs(nx - 0.5f);
        const float ay = std::fabs(ny - 0.5f);
        const float az = std::fabs(nz - 0.5f);
        if(ax >= ay && ax >= az)
        {
            /* Side faces: same orientation as PROJ_SIDE_LEFT / PROJ_SIDE_RIGHT. */
            u = (nx >= 0.5f) ? nz : (1.0f - nz);
            v = ny;
        }
        else if(ay >= ax && ay >= az)
        {
            u = nx;
            v = (ny >= 0.5f) ? (1.0f - nz) : nz;
        }
        else
        {
            u = (nz >= 0.5f) ? (1.0f - nx) : nx;
            v = ny;
        }
        break;
    }
    case PROJ_SPHERE:
    {
        float rx = nx * 2.0f - 1.0f;
        float ry = ny * 2.0f - 1.0f;
        float rz = nz * 2.0f - 1.0f;
        const float len = std::sqrt(rx * rx + ry * ry + rz * rz);
        if(len < 1e-4f)
        {
            u = 0.5f;
            v = 0.5f;
        }
        else
        {
            rx /= len;
            ry /= len;
            rz /= len;
            u = std::atan2(rz, rx) / (float)(2.0 * M_PI) + 0.5f;
            v = std::asin(std::clamp(ry, -1.0f, 1.0f)) / (float)M_PI + 0.5f;
            wrap_u = true;
        }
        break;
    }
    default:
    {
        u = 0.5f;
        v = 0.5f;
        break;
    }
    }

    if(wrap_u)
    {
        u = MediaTextureEffect::Frac01(u);
    }
}

std::uint32_t ShaderField::PackUvKey(float u, float v)
{
    const auto q = [](float x) -> std::uint32_t {
        return (std::uint32_t)std::lround(std::clamp(x, 0.0f, 1.0f) * 65535.0f) & 65535u;
    };
    return (q(u) << 16) | q(v);
}

QVector3D ShaderField::SampleField01(float u, float v) const
{
    const std::uint32_t key = PackUvKey(u, v);
    const std::unordered_map<std::uint32_t, QVector3D>::const_iterator it = true_sample_map_.find(key);
    if(it != true_sample_map_.end())
    {
        return it->second;
    }
    /* After a bake pass, miss = outside unique UV set — fail closed (no N× GL). */
    if(true_samples_ready_)
    {
        return QVector3D(0.0f, 0.0f, 0.0f);
    }
    /* Preview without EffectsRender bake: one GPU UV eval. */
    if(!shader_engine)
    {
        return QVector3D(0.0f, 0.0f, 0.0f);
    }
    const float uv[2] = {u, v};
    float rgb[3] = {0.0f, 0.0f, 0.0f};
    if(!shader_engine->sampleAtUvs(uv, 1, rgb))
    {
        return QVector3D(0.0f, 0.0f, 0.0f);
    }
    return QVector3D(rgb[0], rgb[1], rgb[2]);
}

RGBColor ShaderField::SampleField(float u, float v) const
{
    const QVector3D c = SampleField01(u, v);
    return ToRGBColor((int)(std::clamp(c.x(), 0.0f, 1.0f) * 255.0f + 0.5f),
                      (int)(std::clamp(c.y(), 0.0f, 1.0f) * 255.0f + 0.5f),
                      (int)(std::clamp(c.z(), 0.0f, 1.0f) * 255.0f + 0.5f));
}

void ShaderField::BakeTrueGpuVolumeSamples(const float* sample_xyz,
                                           int count,
                                           float /*time*/,
                                           const GridContext3D& grid,
                                           bool append)
{
    if(!append)
    {
        true_sample_map_.clear();
    }
    true_samples_ready_ = true;
    if(!sample_xyz || count <= 0 || !shader_engine)
    {
        return;
    }

    std::unordered_map<std::uint32_t, int> unique_index;
    unique_index.reserve((size_t)std::max(16, count / 2));
    std::vector<float> uv01;
    uv01.reserve((size_t)count * 2u);

    for(int i = 0; i < count; ++i)
    {
        const float x = sample_xyz[(size_t)i * 3u + 0u];
        const float y = sample_xyz[(size_t)i * 3u + 1u];
        const float z = sample_xyz[(size_t)i * 3u + 2u];
        float nx = 0.5f, ny = 0.5f, nz = 0.5f;
        if(!SampleVolumeLocalUv01(x, y, z, grid, &nx, &ny, &nz))
        {
            continue;
        }
        float u = 0.5f;
        float v = 0.5f;
        SampleUv(nx, ny, nz, u, v);
        if(u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f)
        {
            continue;
        }
        const std::uint32_t key = PackUvKey(u, v);
        if(unique_index.find(key) != unique_index.end() || (append && true_sample_map_.count(key)))
        {
            continue;
        }
        const int idx = (int)unique_index.size();
        unique_index.emplace(key, idx);
        uv01.push_back(u);
        uv01.push_back(v);
    }

    const int unique = (int)unique_index.size();
    if(unique <= 0)
    {
        return;
    }

    std::vector<float> rgb((size_t)unique * 3u, 0.0f);
    if(!shader_engine->sampleAtUvs(uv01.data(), unique, rgb.data()))
    {
        return;
    }
    true_sample_map_.reserve((size_t)unique);
    for(const std::pair<const std::uint32_t, int>& kv : unique_index)
    {
        const int i = kv.second;
        true_sample_map_[kv.first] = QVector3D(rgb[(size_t)i * 3u + 0u],
                                               rgb[(size_t)i * 3u + 1u],
                                               rgb[(size_t)i * 3u + 2u]);
    }
}

RGBColor ShaderField::CalculateColorGrid(float x, float y, float z, float time, const GridContext3D& grid)
{
    const bool same_sequence =
        (grid.render_sequence != 0 && grid.render_sequence == last_uniform_sequence);
    const bool same_preview_time =
        (grid.render_sequence == 0 && std::fabs(time - last_uniform_time) < 1e-4f);
    if(!same_sequence && !same_preview_time)
    {
        last_uniform_sequence = grid.render_sequence;
        last_uniform_time = time;
        SyncUniforms(time);
    }

    float nx = 0.5f, ny = 0.5f, nz = 0.5f;
    if(!SampleVolumeLocalUv01(x, y, z, grid, &nx, &ny, &nz))
    {
        return 0x00000000;
    }
    float u = 0.5f;
    float v = 0.5f;
    SampleUv(nx, ny, nz, u, v);
    if(u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f)
    {
        return 0x00000000;
    }

    return BrightenAudioEffectColor(SampleField(u, v), 1.0f);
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
    last_uniform_sequence = 0;
}

bool ShaderField::TryFillGpuRoomGridOverlayLayer(GpuRoomGridOverlayLayer& out,
                                                 const GridContext3D& grid,
                                                 float /*time_sec*/)
{
    if(!OverlayLayerAbiOk(out))
    {
        return false; /* caller built against another layout — skip, never overwrite */
    }
    if(!shader_engine)
    {
        return false;
    }
    out = GpuRoomGridOverlayLayer{};
    out.kind = GpuRoomGridOverlayLayer::KindProjected2D;
    out.projection = NormalizeProjectionMode(projection_mode);
    if(shader_engine->ensureAtlasTextureReady())
    {
        const unsigned int src = shader_engine->atlasTextureId();
        const int w = shader_engine->atlasTextureWidth();
        const int h = shader_engine->atlasTextureHeight();
        if(src != 0 && w >= 1 && h >= 1)
        {
            out.pool_src_tex = src;
            out.pool_src_w = w;
            out.pool_src_h = h;
            out.pool_src_flip_y = false; /* handoff publishCopy already upright */
            out.tex_w = w;
            out.tex_h = h;
        }
    }
    if(out.pool_src_tex == 0)
    {
        if(SpatialOffscreenGlPool::hostContextReady())
        {
            return false; /* pool warm — fail closed, no CPU dual */
        }
        std::vector<unsigned char> rgba;
        int w = 0;
        int h = 0;
        if(!shader_engine->exportAtlasRgba8(rgba, w, h) || w < 1 || h < 1
           || rgba.size() < (size_t)w * (size_t)h * 4u)
        {
            return false;
        }
        out.tex_w = w;
        out.tex_h = h;
        out.atlas_rgba = std::move(rgba);
    }
    /* Same box as CalculateColorGrid's SampleVolumeLocalUv01. */
    FillOverlayVolumeFrame(out, grid);
    out.sample_room = false;
    return true;
}
