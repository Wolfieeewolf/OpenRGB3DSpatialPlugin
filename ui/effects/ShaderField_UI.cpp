// SPDX-License-Identifier: GPL-2.0-or-later

#include "ShaderField.h"

#include "EffectUiRows.h"
#include "PluginUiUtils.h"
#include "SpatialShaderCatalog.h"

#include <QComboBox>
#include <QDesktopServices>
#include <QLabel>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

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
