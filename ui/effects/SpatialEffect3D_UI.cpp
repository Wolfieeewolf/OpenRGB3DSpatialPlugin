// SPDX-License-Identifier: GPL-2.0-or-later

#include "SpatialEffect3D.h"

#include "EffectColorPanel.h"
#include "EffectColorWheelDialog.h"
#include "EffectControlsRoot.h"
#include "EffectCustomHost.h"
#include "EffectMotionPanel.h"
#include "EffectOutputPanel.h"
#include "EffectRoomOutputPanel.h"
#include "EffectSliderPromote.h"
#include "EffectSliderRow.h"
#include "EffectSurfacesPanel.h"
#include "EffectUiRows.h"
#include "PluginCardSection.h"
#include "PluginUiUtils.h"
#include "StratumBandPanel.h"
#include "StripKernelColormapPanel.h"

#include <QColor>
#include <QComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QMenu>
#include <QSignalBlocker>

#include <algorithm>
#include <cmath>

void SpatialEffect3D::CreateCommonEffectControls(QWidget* parent)
{
    EffectControlsRoot* controls_root = new EffectControlsRoot();
    effect_controls_group = controls_root;
    QVBoxLayout* main_layout = controls_root->mainLayout();

    EffectMotionPanel* motion_pattern_group = new EffectMotionPanel(effect_speed,
                                                       effect_brightness,
                                                       effect_frequency,
                                                       effect_detail,
                                                       effect_size,
                                                       effect_fps);
    motion_pattern_group->setToolTip(
        QStringLiteral("How fast and how large the pattern moves; use the Effect Stack for zone and global/local bounds."));

    speed_slider = motion_pattern_group->speedSlider();
    speed_label = motion_pattern_group->speedLabel();
    brightness_slider = motion_pattern_group->brightnessSlider();
    brightness_label = motion_pattern_group->brightnessLabel();
    frequency_slider = motion_pattern_group->frequencySlider();
    frequency_label = motion_pattern_group->frequencyLabel();
    detail_slider = motion_pattern_group->detailSlider();
    detail_label = motion_pattern_group->detailLabel();
    size_slider = motion_pattern_group->sizeSlider();
    size_label = motion_pattern_group->sizeLabel();
    fps_slider = motion_pattern_group->fpsSlider();
    fps_label = motion_pattern_group->fpsLabel();
    path_axis_combo = motion_pattern_group->pathAxisCombo();
    path_axis_combo->setCurrentIndex(std::clamp(effect_path_axis, 0, 2));
    plane_combo = motion_pattern_group->planeCombo();
    plane_combo->setCurrentIndex(std::clamp(effect_plane, 0, 2));
    thickness_slider = motion_pattern_group->thicknessSlider();
    thickness_label = motion_pattern_group->thicknessLabel();
    edge_fade_slider = motion_pattern_group->edgeFadeSlider();
    edge_fade_label = motion_pattern_group->edgeFadeLabel();
    count_slider = motion_pattern_group->countSlider();
    count_label = motion_pattern_group->countLabel();
    SyncEffectSliderValue(thickness_slider, (int)effect_band_thickness);
    SyncEffectSliderValue(edge_fade_slider, (int)effect_edge_fade);
    SyncEffectSliderValue(count_slider, (int)effect_instance_count);

    /* Card tiles (Documentation/UI-Cards.md): the effect's own settings first, on the Look tab. */
    custom_effect_settings_host = new EffectCustomHost();
    PluginUiAddSectionBlock(main_layout, QStringLiteral("Settings"),
                   QStringLiteral("Parameters unique to this effect (styles, shapes, audio options)."),
                   custom_effect_settings_host,
                   &effect_specific_section);

    PluginUiAddSectionBlock(main_layout, QStringLiteral("Motion"),
                   QStringLiteral("How fast and how large the pattern moves."),
                   motion_pattern_group,
                   &motion_section);

    CreateColorControls();
    PluginUiAddSectionBlock(main_layout, QStringLiteral("Colours"),
                   QStringLiteral("Base colors (Rainbow/Stops) plus optional pattern-kernel color modifiers."),
                   color_controls_group,
                   &colors_patterns_section);
    PluginCardSection::SetTabFor(colors_patterns_section, QStringLiteral("Colour"));

    PluginCardSection* advanced = new PluginCardSection(QStringLiteral("Advanced"));
    /* No tile of its own: its sections are tiles on the Colour and Room tabs. */
    advanced->setFlat(true);
    main_layout->addWidget(advanced);
    effect_advanced_section = advanced;
    QVBoxLayout* advanced_body = advanced->body();

    surfaces_group = new EffectSurfacesPanel(effect_surface_mask, this);
    PluginUiAddSectionBlock(advanced_body, QStringLiteral("Surfaces"),
                            QStringLiteral("Optional: only light LEDs near the selected room shells (floor, ceiling, walls). "
                                           "All checked = no surface filter. "
                                           "To run the effect on part of the room (strips, desk, one wall), set zone and bounds on this layer in the Effect Stack."),
                            surfaces_group,
                            &surfaces_section);
    PluginCardSection::SetTabFor(surfaces_section, QStringLiteral("Room"));

    EffectOutputPanel* output_shaping_group = new EffectOutputPanel(effect_intensity,
                                                       effect_sharpness,
                                                       effect_smoothing,
                                                       effect_sampling_resolution);
    output_shaping_group->setToolTip(
        QStringLiteral("Final contrast and level before colors; pair with Brightness above."));

    intensity_slider = output_shaping_group->intensitySlider();
    intensity_label = output_shaping_group->intensityLabel();
    sharpness_slider = output_shaping_group->sharpnessSlider();
    sharpness_label = output_shaping_group->sharpnessLabel();
    smoothing_slider = output_shaping_group->smoothingSlider();
    smoothing_label = output_shaping_group->smoothingLabel();
    sampling_resolution_slider = output_shaping_group->samplingResolutionSlider();
    sampling_resolution_label = output_shaping_group->samplingResolutionLabel();

    PluginUiAddSectionBlock(advanced_body, QStringLiteral("Output"),
                   QStringLiteral("Final contrast and level before colors; pair with Brightness at the top of the card."),
                   output_shaping_group,
                   &output_shaping_section);
    PluginCardSection::SetTabFor(output_shaping_section, QStringLiteral("Colour"));

    band_modulation_settings_host = new EffectCustomHost();
    PluginUiAddSectionBlock(advanced_body, QStringLiteral("Height bands"),
                   QStringLiteral("Floor / mid / ceiling: blend pattern speed, tightness, and phase, plus optional per-band "
                                  "room scroll, phase drift, or roll so calm effects still move across the room."),
                   band_modulation_settings_host,
                   &band_modulation_section);
    PluginCardSection::SetTabFor(band_modulation_section, QStringLiteral("Room"));

    ConnectCommonEffectControlSignals();

    EnsureHeightBandsPanel();
    EnsureStripColormapPanel();

    AddWidgetToParent(effect_controls_group, parent);
}

QWidget* SpatialEffect3D::TakeQuickControls(QWidget* parent)
{
    if(!motion_section || !brightness_slider)
    {
        return nullptr;
    }
    const EffectInfo3D info = GetEffectInfo();
    QWidget* quick = new QWidget(parent);
    QFormLayout* form = new QFormLayout(quick);
    form->setContentsMargins(0, 0, 0, 0);
    form->setSpacing(4);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);

    const auto move_row = [form](QSlider* slider, const QString& caption_text)
    {
        if(!slider)
        {
            return;
        }
        QWidget* row = qobject_cast<EffectSliderRow*>(slider->parentWidget()) ? slider->parentWidget() : slider;
        QLabel* caption = nullptr;
        if(QWidget* host = row->parentWidget())
        {
            for(QLabel* label : host->findChildren<QLabel*>(Qt::FindDirectChildrenOnly))
            {
                if(label->text() == caption_text)
                {
                    caption = label;
                    break;
                }
            }
        }
        /* SetControlGroupVisibility finds the caption by this text beside the row. */
        form->addRow(caption ? caption : new QLabel(caption_text), row);
    };
    move_row(brightness_slider, QStringLiteral("Brightness:"));
    if(info.show_speed_control)
    {
        move_row(speed_slider, QStringLiteral("Speed:"));
    }

    const bool motion_left = info.show_frequency_control
        || info.show_detail_control || info.show_size_control || info.show_fps_control
        || info.show_thickness_control || info.show_edge_fade_control || info.show_count_control
        || info.show_path_axis_control || info.show_plane_control;
    motion_section->setVisible(motion_left);
    return quick;
}

void SpatialEffect3D::MountSettingsUi(QWidget* parent, SpatialEffectSettingsLayout layout)
{
    if(!parent)
    {
        return;
    }

    setParent(parent);

    switch(layout)
    {
    case SpatialEffectSettingsLayout::Full:
        CreateCommonEffectControls(parent);
        break;
    case SpatialEffectSettingsLayout::CustomOnly:
        break;
    }

    QWidget* custom_host = GetCustomSettingsHost();
    SetupCustomUI(custom_host ? custom_host : parent);
}

void SpatialEffect3D::ConnectCommonEffectControlSignals()
{
    connect(speed_slider, &QSlider::valueChanged, this, &SpatialEffect3D::OnParameterChanged);
    connect(brightness_slider, &QSlider::valueChanged, this, &SpatialEffect3D::OnParameterChanged);
    connect(frequency_slider, &QSlider::valueChanged, this, &SpatialEffect3D::OnParameterChanged);
    connect(thickness_slider, &QSlider::valueChanged, this, &SpatialEffect3D::OnParameterChanged);
    connect(edge_fade_slider, &QSlider::valueChanged, this, &SpatialEffect3D::OnParameterChanged);
    connect(count_slider, &QSlider::valueChanged, this, &SpatialEffect3D::OnParameterChanged);
    connect(path_axis_combo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &SpatialEffect3D::OnParameterChanged);
    connect(plane_combo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &SpatialEffect3D::OnParameterChanged);
    connect(detail_slider, &QSlider::valueChanged, this, &SpatialEffect3D::OnParameterChanged);
    connect(size_slider, &QSlider::valueChanged, this, &SpatialEffect3D::OnParameterChanged);
    connect(fps_slider, &QSlider::valueChanged, this, &SpatialEffect3D::OnParameterChanged);
    connect(intensity_slider, &QSlider::valueChanged, this, &SpatialEffect3D::OnParameterChanged);
    connect(sharpness_slider, &QSlider::valueChanged, this, &SpatialEffect3D::OnParameterChanged);
    connect(smoothing_slider, &QSlider::valueChanged, this, &SpatialEffect3D::OnParameterChanged);
    connect(sampling_resolution_slider, &QSlider::valueChanged, this, &SpatialEffect3D::OnParameterChanged);

    ApplyControlVisibility();

    connect(brightness_slider, &QSlider::valueChanged, brightness_label, [this](int value) {
        brightness_label->setText(QString::number(value));
        effect_brightness = value;
    });
    connect(frequency_slider, &QSlider::valueChanged, frequency_label, [this](int value) {
        frequency_label->setText(QString::number(value));
        effect_frequency = value;
    });
    connect(detail_slider, &QSlider::valueChanged, detail_label, [this](int value) {
        detail_label->setText(QString::number(value));
        effect_detail = value;
    });
    connect(size_slider, &QSlider::valueChanged, size_label, [this](int value) {
        size_label->setText(QString::number(value));
        effect_size = value;
    });
    connect(fps_slider, &QSlider::valueChanged, fps_label, [this](int value) {
        fps_label->setText(QString::number(value));
        effect_fps = value;
    });
    connect(intensity_slider, &QSlider::valueChanged, intensity_label, [this](int value) {
        intensity_label->setText(QString::number(value));
        effect_intensity = value;
    });
    connect(sharpness_slider, &QSlider::valueChanged, sharpness_label, [this](int value) {
        sharpness_label->setText(QString::number(value));
        effect_sharpness = value;
    });
    connect(smoothing_slider, &QSlider::valueChanged, smoothing_label, [this](int value) {
        smoothing_label->setText(QString::number(value));
        effect_smoothing = (unsigned int)value;
    });
    connect(sampling_resolution_slider, &QSlider::valueChanged, sampling_resolution_label, [this](int value) {
        sampling_resolution_label->setText(QString::number(value));
        effect_sampling_resolution = (unsigned int)std::clamp(value, 0, 100);
    });
}

QWidget* SpatialEffect3D::CustomSettingsPanelWidget() const
{
    if(!custom_effect_settings_host || !custom_effect_settings_host->layout())
    {
        return nullptr;
    }
    QLayout* layout = custom_effect_settings_host->layout();
    if(layout->count() < 1)
    {
        return nullptr;
    }
    if(QLayoutItem* item = layout->itemAt(0))
    {
        return item->widget();
    }
    return nullptr;
}

void SpatialEffect3D::AddWidgetToParent(QWidget* w, QWidget* container)
{
    if(w && container && container->layout())
    {
        container->layout()->addWidget(w);
        if(container == custom_effect_settings_host && effect_specific_section)
        {
            effect_specific_section->setVisible(true);
        }
        else if(container == color_pattern_settings_host && colors_patterns_section)
        {
            colors_patterns_section->setVisible(GetEffectInfo().show_color_controls);
        }
        else if(container == band_modulation_settings_host && band_modulation_section)
        {
            band_modulation_section->setVisible(true);
        }
    }
}

void SpatialEffect3D::AddColorPatternWidget(QWidget* widget)
{
    AddWidgetToParent(widget, color_pattern_settings_host);
    if(!shared_strip_cmap_panel)
    {
        if(StripKernelColormapPanel* panel = qobject_cast<StripKernelColormapPanel*>(widget))
        {
            shared_strip_cmap_panel = panel;
            connect(shared_strip_cmap_panel, &StripKernelColormapPanel::colormapChanged, this, [this]() {
                OnEffectStripColormapChanged();
            });
        }
    }
    SyncColorControlVisibilityForPatternMode();
    if(colors_patterns_section)
    {
        colors_patterns_section->setVisible(GetEffectInfo().show_color_controls);
    }
}

void SpatialEffect3D::EnsureStripColormapPanel()
{
    if(effect_strip_cmap_panel || !color_pattern_settings_host)
    {
        return;
    }
    effect_strip_cmap_panel = new StripKernelColormapPanel(color_pattern_settings_host);
    SyncEffectStripColormapPanelFromModel();
    AddColorPatternWidget(effect_strip_cmap_panel);
}

void SpatialEffect3D::OnEffectStripColormapChanged()
{
    if(effect_strip_cmap_panel)
    {
        effect_strip_cmap_on = effect_strip_cmap_panel->useStripColormap();
        effect_strip_cmap_kernel = effect_strip_cmap_panel->kernelId();
        effect_strip_cmap_rep = effect_strip_cmap_panel->kernelRepeats();
        effect_strip_cmap_unfold = effect_strip_cmap_panel->unfoldMode();
        effect_strip_cmap_dir = effect_strip_cmap_panel->directionDeg();
        effect_strip_cmap_color_from_ = effect_strip_cmap_panel->colorFrom();
    }
    SyncColorControlVisibilityForPatternMode();
    emit ParametersChanged();
}

void SpatialEffect3D::SyncEffectStripColormapPanelFromModel()
{
    if(effect_strip_cmap_panel)
    {
        effect_strip_cmap_panel->mirrorStateFromEffect(effect_strip_cmap_on,
                                                       effect_strip_cmap_kernel,
                                                       effect_strip_cmap_rep,
                                                       effect_strip_cmap_unfold,
                                                       effect_strip_cmap_dir,
                                                       effect_strip_cmap_color_from_);
    }
}

void SpatialEffect3D::AddBandModulationWidget(QWidget* widget)
{
    AddWidgetToParent(widget, band_modulation_settings_host);
    if(band_modulation_section)
    {
        band_modulation_section->setVisible(true);
    }
}

void SpatialEffect3D::EnsureHeightBandsPanel()
{
    if(!GetEffectInfo().supports_height_bands || effect_stratum_panel || !band_modulation_settings_host)
    {
        return;
    }
    effect_stratum_panel = new StratumBandPanel(band_modulation_settings_host);
    effect_stratum_panel->setLayoutMode(effect_stratum_layout_mode);
    effect_stratum_panel->setTuning(effect_stratum_tuning_);
    AddBandModulationWidget(effect_stratum_panel);
    connect(effect_stratum_panel, &StratumBandPanel::bandParametersChanged, this,
            &SpatialEffect3D::OnEffectStratumBandChanged);
}

void SpatialEffect3D::OnEffectStratumBandChanged()
{
    if(effect_stratum_panel)
    {
        effect_stratum_layout_mode = effect_stratum_panel->layoutMode();
        effect_stratum_tuning_ = effect_stratum_panel->tuning();
    }
    emit ParametersChanged();
}

void SpatialEffect3D::SyncEffectStratumPanelFromModel()
{
    if(effect_stratum_panel)
    {
        effect_stratum_panel->setLayoutMode(effect_stratum_layout_mode);
        effect_stratum_panel->setTuning(effect_stratum_tuning_);
    }
}

void SpatialEffect3D::SyncColorControlVisibilityForPatternMode()
{
    /* Pattern + Color from Pattern: hide effect colour chrome (kernel palette).
       Pattern + Color from Effect, or Effect Colors: show Look/Custom/Rainbow stack. */
    const bool use_pattern =
        shared_strip_cmap_panel &&
        shared_strip_cmap_panel->useStripColormap();
    const bool pattern_owns_palette =
        use_pattern &&
        shared_strip_cmap_panel->colorFrom() == StripKernelColormapPanel::ColorFromPattern;

    const bool show_color_chrome = !pattern_owns_palette;
    if(colour_section_caption_)
    {
        colour_section_caption_->setVisible(show_color_chrome);
    }
    if(colour_block_widget_)
    {
        colour_block_widget_->setVisible(show_color_chrome);
    }
    if(color_source_combo)
    {
        color_source_combo->setVisible(show_color_chrome);
    }
    if(color_style_combo)
    {
        color_style_combo->setVisible(show_color_chrome);
    }
    if(reset_look_button)
    {
        reset_look_button->setVisible(show_color_chrome && color_source_ != ColorSourceRainbow);
    }
    if(color_hue_row_)
    {
        color_hue_row_->setVisible(show_color_chrome);
    }
    if(color_sat_row_)
    {
        color_sat_row_->setVisible(show_color_chrome);
    }
    if(color_buttons_widget)
    {
        color_buttons_widget->setVisible(show_color_chrome && color_source_ != ColorSourceRainbow);
    }
    RefreshHuePaletteSwatches();
}

RGBColor SpatialEffect3D::PreviewColorWithHueSat(RGBColor c, float hue_deg, float sat_mul)
{
    /* Match applyHueSat in layers/finish.glsl: fract(h + deg/360), sat *= mul. */
    const int r = (int)RGBGetRValue(c);
    const int g = (int)RGBGetGValue(c);
    const int b = (int)RGBGetBValue(c);
    const QColor qc(r, g, b);
    float h = (float)qc.hueF();
    const float s = (float)qc.saturationF();
    const float v = (float)qc.valueF();
    if(h < 0.0f)
    {
        h = 0.0f;
    }
    float nh = h + hue_deg / 360.0f;
    nh -= std::floor(nh);
    const float ns = std::clamp(s * std::max(sat_mul, 0.0f), 0.0f, 1.0f);
    const QColor out = QColor::fromHsvF((qreal)nh, (qreal)ns, (qreal)v);
    return ((unsigned int)out.blue() << 16)
         | ((unsigned int)out.green() << 8)
         | (unsigned int)out.red();
}

void SpatialEffect3D::RefreshHuePaletteSwatches()
{
    if(!hue_palette_widget_ || !hue_palette_layout_)
    {
        return;
    }

    /* Same visibility as Colour chrome: hide only when Pattern owns the palette. */
    const bool use_pattern =
        shared_strip_cmap_panel &&
        shared_strip_cmap_panel->useStripColormap();
    const bool pattern_owns_palette =
        use_pattern &&
        shared_strip_cmap_panel->colorFrom() == StripKernelColormapPanel::ColorFromPattern;
    const bool tint_active =
        std::fabs(color_hue_shift_deg_) > 0.5f
        || std::fabs(color_sat_mul_ - 1.0f) > 0.01f;
    const bool show =
        !pattern_owns_palette
        && color_source_ != ColorSourceRainbow
        && tint_active;

    hue_palette_widget_->setVisible(show);
    if(!show)
    {
        return;
    }

    while(hue_palette_buttons_.size() > colors.size())
    {
        QPushButton* last = hue_palette_buttons_.back();
        hue_palette_layout_->removeWidget(last);
        hue_palette_buttons_.pop_back();
        last->deleteLater();
    }
    while(hue_palette_buttons_.size() < colors.size())
    {
        const int index = (int)hue_palette_buttons_.size();
        QPushButton* swatch = new QPushButton();
        swatch->setMinimumSize(40, 30);
        swatch->setMaximumSize(40, 30);
        swatch->setFocusPolicy(Qt::NoFocus);
        swatch->setCursor(Qt::ArrowCursor);
        swatch->setToolTip(QStringLiteral(
            "Live preview after Hue/Sat — matches LEDs/overlay (read-only)."));
        swatch->setAccessibleName(QStringLiteral("After Hue stop %1").arg(index + 1));
        const int insert_pos = hue_palette_layout_->count() > 0
            ? hue_palette_layout_->count() - 1
            : 0;
        hue_palette_layout_->insertWidget(insert_pos, swatch);
        hue_palette_buttons_.push_back(swatch);
    }

    for(size_t i = 0; i < colors.size() && i < hue_palette_buttons_.size(); ++i)
    {
        const RGBColor preview = PreviewColorWithHueSat(
            colors[i], color_hue_shift_deg_, color_sat_mul_);
        const int r = (int)RGBGetRValue(preview);
        const int g = (int)RGBGetGValue(preview);
        const int b = (int)RGBGetBValue(preview);
        PluginUiSetRgbSwatchButton(hue_palette_buttons_[i], r, g, b);
        hue_palette_buttons_[i]->setAccessibleName(
            QStringLiteral("After Hue stop %1").arg((int)i + 1));
    }
}

void SpatialEffect3D::CreateColorControls()
{
    EffectColorPanel* color_panel = new EffectColorPanel(color_source_, material_rich_);
    color_controls_group = color_panel;
    color_panel->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(color_panel, &QWidget::customContextMenuRequested, this, &SpatialEffect3D::ShowColorsContextMenu);

    color_source_combo = color_panel->sourceCombo();
    color_style_combo = color_panel->styleCombo();
    reset_look_button = color_panel->resetLookButton();
    colour_block_widget_ = color_panel->colourBlockWidget();
    colour_section_caption_ = color_panel->colourSectionCaption();
    color_buttons_widget = color_panel->colorButtonsWidget();
    color_buttons_layout = color_panel->colorButtonsLayout();
    hue_palette_widget_ = color_panel->huePaletteWidget();
    hue_palette_layout_ = color_panel->huePaletteLayout();
    color_pattern_settings_host = color_panel->patternHostWidget();
    shared_strip_cmap_panel = nullptr;
    add_color_button = color_panel->addColorButton();
    remove_color_button = color_panel->removeColorButton();
    remove_color_button->setEnabled(colors.size() > 1);

    if(QVBoxLayout* tint = color_panel->tintHostLayout())
    {
        color_hue_row_ = EffectUiRows::AppendDoubleSliderRow(
            tint,
            QStringLiteral("Hue:"),
            -180.0,
            180.0,
            (double)color_hue_shift_deg_,
            0,
            1.0,
            QStringLiteral("Hue shift in degrees (spin for fine, slider for coarse). Applies as a tint on Look/Custom; still works on Flat. After Hue strip live-previews the result."));
        if(color_hue_row_)
        {
            color_hue_row_->setSuffix(QStringLiteral("°"));
            color_hue_row_->bindValueChanged(this,
                [this](double v)
                {
                    color_hue_shift_deg_ = (float)v;
                    RefreshHuePaletteSwatches();
                },
                [this]() { emit ParametersChanged(); });
        }
        color_sat_row_ = EffectUiRows::AppendDoubleSliderRow(
            tint,
            QStringLiteral("Sat:"),
            0.0,
            2.0,
            (double)color_sat_mul_,
            2,
            0.05,
            QStringLiteral("Saturation multiplier (1.00 = authored). Spin for fine, slider for coarse. After Hue strip live-previews the result."));
        if(color_sat_row_)
        {
            color_sat_row_->bindValueChanged(this,
                [this](double v)
                {
                    color_sat_mul_ = (float)std::clamp(v, 0.0, 2.0);
                    RefreshHuePaletteSwatches();
                },
                [this]() { emit ParametersChanged(); });
        }
        AlignCaptionLabels({
            color_hue_row_ ? color_hue_row_->captionLabel() : nullptr,
            color_sat_row_ ? color_sat_row_->captionLabel() : nullptr,
            color_panel->huePaletteCaption(),
        });
    }

    for(unsigned int i = 0; i < colors.size(); i++)
    {
        CreateColorButton(colors[i]);
    }

    if(look_colors_.empty() && !colors.empty())
    {
        look_colors_ = colors;
    }

    connect(color_source_combo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &SpatialEffect3D::OnColorSourceChanged);
    connect(color_style_combo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &SpatialEffect3D::OnColorStyleChanged);
    connect(reset_look_button, &QPushButton::clicked, this, &SpatialEffect3D::OnResetLookClicked);
    connect(add_color_button, &QPushButton::clicked, this, &SpatialEffect3D::OnAddColorClicked);
    connect(remove_color_button, &QPushButton::clicked, this, &SpatialEffect3D::OnRemoveColorClicked);
    SyncColorSourceUi();
    SyncColorControlVisibilityForPatternMode();
}

void SpatialEffect3D::CreateColorButton(RGBColor color)
{
    QPushButton* color_button = new QPushButton();
    color_button->setMinimumSize(40, 30);
    color_button->setMaximumSize(40, 30);
    color_button->setToolTip(QStringLiteral(
        "Authored stop (base). Click or Enter/Space when focused to open the OpenRGB colour wheel. "
        "Colors menu → Edit stop. After Hue strip shows Hue/Sat preview."));
    color_button->setAccessibleName(
        QStringLiteral("Color stop %1").arg((int)color_buttons.size() + 1));
    color_button->setFocusPolicy(Qt::StrongFocus);
    int r = RGBGetRValue(color);
    int g = RGBGetGValue(color);
    int b = RGBGetBValue(color);
    PluginUiSetRgbSwatchButton(color_button, r, g, b);

    connect(color_button, &QPushButton::clicked, this, &SpatialEffect3D::OnColorButtonClicked);

    color_buttons.push_back(color_button);

    int insert_pos = color_buttons_layout->count() - 3;
    if(insert_pos < 0)
    {
        insert_pos = 0;
    }
    color_buttons_layout->insertWidget(insert_pos, color_button);
}

void SpatialEffect3D::RemoveLastColorButton()
{
    if(!color_buttons.empty())
    {
        QPushButton* last_button = color_buttons.back();
        color_buttons_layout->removeWidget(last_button);
        color_buttons.pop_back();
        last_button->deleteLater();
    }
}

void SpatialEffect3D::OnColorSourceChanged()
{
    if(!color_source_combo)
    {
        return;
    }
    const int src = std::clamp(color_source_combo->currentIndex(), 0, 2);
    if(src == ColorSourceLook)
    {
        if(!look_colors_.empty())
        {
            SetColors(look_colors_);
        }
        rainbow_mode = false;
    }
    else if(src == ColorSourceRainbow)
    {
        rainbow_mode = true;
    }
    else
    {
        rainbow_mode = false;
    }
    color_source_ = src;
    SyncColorControlVisibilityForPatternMode();
    emit ParametersChanged();
}

void SpatialEffect3D::OnColorStyleChanged()
{
    if(!color_style_combo)
    {
        return;
    }
    /* Flat = index 0, Rich = index 1 */
    material_rich_ = (color_style_combo->currentIndex() == 0) ? 0 : 1;
    emit ParametersChanged();
}

void SpatialEffect3D::OnResetLookClicked()
{
    ResetColorsToLook();
}

void SpatialEffect3D::SyncColorSourceUi()
{
    if(color_source_combo)
    {
        QSignalBlocker blocker(color_source_combo);
        color_source_combo->setCurrentIndex(std::clamp(color_source_, 0, 2));
    }
    if(color_style_combo)
    {
        QSignalBlocker blocker(color_style_combo);
        color_style_combo->setCurrentIndex(material_rich_ != 0 ? 1 : 0);
    }
    if(color_hue_row_)
    {
        color_hue_row_->syncSpinValue(color_hue_shift_deg_);
    }
    if(color_sat_row_)
    {
        color_sat_row_->syncSpinValue(color_sat_mul_);
    }
}

void SpatialEffect3D::ShowColorsContextMenu(const QPoint& pos)
{
    QWidget* panel = qobject_cast<QWidget*>(sender());
    if(!panel)
    {
        return;
    }
    QMenu menu(panel);
    QAction* look_act = menu.addAction(QStringLiteral("Source: Look"));
    QAction* custom_act = menu.addAction(QStringLiteral("Source: Custom"));
    QAction* rainbow_act = menu.addAction(QStringLiteral("Source: Rainbow"));
    menu.addSeparator();
    QAction* flat_act = menu.addAction(QStringLiteral("Style: Flat (Basic)"));
    QAction* rich_act = menu.addAction(QStringLiteral("Style: Rich"));
    menu.addSeparator();
    QAction* add_act = menu.addAction(QStringLiteral("Add stop"));
    QAction* rem_act = menu.addAction(QStringLiteral("Remove stop"));
    QAction* edit_act = menu.addAction(QStringLiteral("Edit stop…"));
    QAction* reset_act = menu.addAction(QStringLiteral("Reset to Look"));
    QAction* hue_hint = menu.addAction(QStringLiteral("After Hue = live preview (read-only)"));
    hue_hint->setEnabled(false);
    edit_act->setEnabled(!colors.empty() && color_source_ != ColorSourceRainbow);
    look_act->setCheckable(true);
    custom_act->setCheckable(true);
    rainbow_act->setCheckable(true);
    flat_act->setCheckable(true);
    rich_act->setCheckable(true);
    look_act->setChecked(color_source_ == ColorSourceLook);
    custom_act->setChecked(color_source_ == ColorSourceCustom);
    rainbow_act->setChecked(color_source_ == ColorSourceRainbow);
    flat_act->setChecked(material_rich_ == 0);
    rich_act->setChecked(material_rich_ != 0);
    rem_act->setEnabled(colors.size() > 1);
    QAction* chosen = menu.exec(panel->mapToGlobal(pos));
    if(chosen == look_act)
    {
        SetColorSource(ColorSourceLook);
    }
    else if(chosen == custom_act)
    {
        SetColorSource(ColorSourceCustom);
    }
    else if(chosen == rainbow_act)
    {
        SetColorSource(ColorSourceRainbow);
    }
    else if(chosen == flat_act)
    {
        SetMaterialRich(0);
    }
    else if(chosen == rich_act)
    {
        SetMaterialRich(1);
    }
    else if(chosen == add_act)
    {
        OnAddColorClicked();
    }
    else if(chosen == rem_act)
    {
        OnRemoveColorClicked();
    }
    else if(chosen == edit_act)
    {
        int index = 0;
        for(size_t i = 0; i < color_buttons.size(); ++i)
        {
            if(color_buttons[i] && color_buttons[i]->hasFocus())
            {
                index = (int)i;
                break;
            }
        }
        EditColorStopAt(index);
    }
    else if(chosen == reset_act)
    {
        ResetColorsToLook();
    }
}

void SpatialEffect3D::ConnectStackRoomOutputPanel(EffectRoomOutputPanel* panel,
                                                  const std::function<void()>& on_changed,
                                                  const std::function<QString(int)>& transform_label)
{
    room_output_panel_ = panel;
    if(!room_output_panel_)
    {
        return;
    }
    room_output_panel_->bind(this,
                             effect_room_output_role_,
                             effect_room_relay_params_,
                             effect_emitter_controller_indices_,
                             effect_receiver_controller_indices_,
                             [this, on_changed]()
                             {
                                 if(on_changed)
                                 {
                                     on_changed();
                                 }
                             },
                             transform_label);
}

void SpatialEffect3D::DisconnectStackRoomOutputPanel()
{
    room_output_panel_ = nullptr;
}

void SpatialEffect3D::OnAddColorClicked()
{
    if(color_source_ == ColorSourceLook || color_source_ == ColorSourceRainbow)
    {
        SetColorSource(ColorSourceCustom);
    }
    RGBColor new_color = GetRainbowColor(colors.size() * 60.0f);
    colors.push_back(new_color);
    CreateColorButton(new_color);

    remove_color_button->setEnabled(colors.size() > 1);
    RefreshHuePaletteSwatches();
    emit ParametersChanged();
}

void SpatialEffect3D::OnRemoveColorClicked()
{
    if(colors.size() > 1)
    {
        if(color_source_ == ColorSourceLook)
        {
            SetColorSource(ColorSourceCustom);
        }
        colors.pop_back();
        RemoveLastColorButton();
        remove_color_button->setEnabled(colors.size() > 1);
        RefreshHuePaletteSwatches();
        emit ParametersChanged();
    }
}

void SpatialEffect3D::OnColorButtonClicked()
{
    QPushButton* clicked_button = qobject_cast<QPushButton*>(sender());
    if(!clicked_button)
    {
        return;
    }

    std::vector<QPushButton*>::iterator it = std::find(color_buttons.begin(), color_buttons.end(), clicked_button);
    if(it == color_buttons.end())
    {
        return;
    }

    EditColorStopAt((int)std::distance(color_buttons.begin(), it));
}

void SpatialEffect3D::EditColorStopAt(int index)
{
    if(index < 0 || index >= (int)colors.size() || index >= (int)color_buttons.size())
    {
        return;
    }

    const int r = colors[index] & 0xFF;
    const int g = (colors[index] >> 8) & 0xFF;
    const int b = (colors[index] >> 16) & 0xFF;
    QColor picked(r, g, b);
    if(!EffectColorWheelDialog::pickColor(
            this,
            picked,
            tr("Colour stop %1").arg(index + 1)))
    {
        return;
    }

    if(color_source_ == ColorSourceLook)
    {
        SetColorSource(ColorSourceCustom);
    }
    colors[index] = ((unsigned int)picked.blue() << 16)
                  | ((unsigned int)picked.green() << 8)
                  | (unsigned int)picked.red();

    PluginUiSetRgbSwatchButton(color_buttons[index], picked.red(), picked.green(), picked.blue());
    RefreshHuePaletteSwatches();
    emit ParametersChanged();
}

void SpatialEffect3D::SetControlGroupVisibility(QSlider* slider, QLabel* value_label, const QString& label_text, bool visible)
{
    if(!slider)
    {
        return;
    }

    /* EffectSliderRow: spin sits above the thin slider. Toggling only the QSlider
       left orphan spins (Thickness / Edge fade / Count looked unlike Speed). Hide
       the whole row; never force the optional valueLabel on. */
    if(EffectSliderRow* row = qobject_cast<EffectSliderRow*>(slider->parentWidget()))
    {
        row->setVisible(visible);
        QWidget* host = row->parentWidget();
        if(host)
        {
            for(QLabel* label : host->findChildren<QLabel*>())
            {
                /* TidyPanel drops the caption's colon, so match with or without it. */
                if(label && label->parentWidget() == host
                   && (label->text() == label_text || label->text() + QLatin1Char(':') == label_text))
                {
                    label->setVisible(visible);
                    break;
                }
            }
        }
        return;
    }

    slider->setVisible(visible);
    if(value_label)
    {
        value_label->setVisible(visible);
    }
    QWidget* parent = slider->parentWidget();
    if(parent)
    {
        const QList<QLabel*> labels = parent->findChildren<QLabel*>();
        for(QLabel* label : labels)
        {
            if(label && label->text() == label_text)
            {
                label->setVisible(visible);
                break;
            }
        }
    }
}

/** A combo and the caption beside it (TidyPanel drops the caption's colon). */
static void SetComboRowVisible(QComboBox* combo, const QString& caption, bool visible)
{
    if(!combo)
    {
        return;
    }
    combo->setVisible(visible);
    if(QWidget* host = combo->parentWidget())
    {
        for(QLabel* label : host->findChildren<QLabel*>())
        {
            if(label->text() == caption || label->text() + QLatin1Char(':') == caption)
            {
                label->setVisible(visible);
                break;
            }
        }
    }
}

void SpatialEffect3D::ShowCommonControl(const std::string& name, bool visible)
{
    if(name == "detail")
    {
        SetControlGroupVisibility(detail_slider, detail_label, "Detail:", visible);
    }
    else if(name == "size")
    {
        SetControlGroupVisibility(size_slider, size_label, "Pattern size:", visible);
    }
    else if(name == "thickness")
    {
        SetControlGroupVisibility(thickness_slider, thickness_label, "Thickness:", visible);
    }
    else if(name == "edge")
    {
        SetControlGroupVisibility(edge_fade_slider, edge_fade_label, "Edge fade:", visible);
    }
    else if(name == "count")
    {
        SetControlGroupVisibility(count_slider, count_label, "Count:", visible);
    }
    else if(name == "path")
    {
        SetComboRowVisible(path_axis_combo, QStringLiteral("Path:"), visible);
    }
    else if(name == "plane")
    {
        SetComboRowVisible(plane_combo, QStringLiteral("Projection:"), visible);
    }
}

void SpatialEffect3D::ApplyControlVisibility()
{
    const EffectInfo3D info = GetEffectInfo();

    SetControlGroupVisibility(speed_slider, speed_label, "Speed:", info.show_speed_control);
    SetControlGroupVisibility(brightness_slider, brightness_label, "Brightness:", info.show_brightness_control);
    SetControlGroupVisibility(frequency_slider, frequency_label, "Frequency:", info.show_frequency_control);
    SetControlGroupVisibility(detail_slider, detail_label, "Detail:", info.show_detail_control);
    SetControlGroupVisibility(size_slider, size_label, "Pattern size:", info.show_size_control);
    SetControlGroupVisibility(fps_slider, fps_label, "FPS:", info.show_fps_control);
    SetControlGroupVisibility(thickness_slider, thickness_label, "Thickness:", info.show_thickness_control);
    SetControlGroupVisibility(edge_fade_slider, edge_fade_label, "Edge fade:", info.show_edge_fade_control);
    SetControlGroupVisibility(count_slider, count_label, "Count:", info.show_count_control);
    SetComboRowVisible(path_axis_combo, QStringLiteral("Path:"), info.show_path_axis_control);
    SetComboRowVisible(plane_combo, QStringLiteral("Projection:"), info.show_plane_control);

    if(color_controls_group)
    {
        color_controls_group->setVisible(info.show_color_controls);
    }
    if(colors_patterns_section && color_pattern_settings_host && color_pattern_settings_host->layout())
    {
        colors_patterns_section->setVisible(info.show_color_controls &&
                                            color_pattern_settings_host->layout()->count() > 0);
    }
    if(band_modulation_section && band_modulation_settings_host && band_modulation_settings_host->layout())
    {
        band_modulation_section->setVisible(band_modulation_settings_host->layout()->count() > 0);
    }
    if(effect_specific_section && custom_effect_settings_host && custom_effect_settings_host->layout())
    {
        effect_specific_section->setVisible(custom_effect_settings_host->layout()->count() > 0);
    }

    if(surfaces_section)
    {
        surfaces_section->setVisible(info.show_surface_control);
    }

    RefreshAdvancedSectionVisibility();
}

void SpatialEffect3D::RefreshAdvancedSectionVisibility()
{
    if(!effect_advanced_section)
    {
        return;
    }

    const auto intended_visible = [](QWidget* section) {
        return section && !section->isHidden();
    };

    effect_advanced_section->setVisible(
        intended_visible(surfaces_section) ||
        intended_visible(output_shaping_section) ||
        intended_visible(band_modulation_section));
}

void SpatialEffect3D::OnParameterChanged()
{
    if(speed_slider)
    {
        SetSpeed((unsigned int)std::max(0, speed_slider->value()));
        if(speed_label)
        {
            speed_label->setText(QString::number(effect_speed));
        }
    }

    if(brightness_slider && brightness_label)
    {
        effect_brightness = brightness_slider->value();
        brightness_label->setText(QString::number(effect_brightness));
    }

    if(frequency_slider && frequency_label)
    {
        effect_frequency = frequency_slider->value();
        frequency_label->setText(QString::number(effect_frequency));
    }

    if(thickness_slider && thickness_label)
    {
        effect_band_thickness = (unsigned int)std::clamp(thickness_slider->value(), 0, 100);
        thickness_label->setText(QString::number(effect_band_thickness) + QStringLiteral("%"));
    }
    if(edge_fade_slider && edge_fade_label)
    {
        effect_edge_fade = (unsigned int)std::clamp(edge_fade_slider->value(), 0, 100);
        edge_fade_label->setText(QString::number(effect_edge_fade) + QStringLiteral("%"));
    }
    if(count_slider && count_label)
    {
        effect_instance_count = (unsigned int)std::clamp(count_slider->value(), 1, 48);
        count_label->setText(QString::number(effect_instance_count));
    }
    if(path_axis_combo)
    {
        effect_path_axis = std::clamp(path_axis_combo->currentIndex(), 0, 2);
    }
    if(plane_combo)
    {
        effect_plane = std::clamp(plane_combo->currentIndex(), 0, 2);
    }

    if(size_slider && size_label)
    {
        effect_size = size_slider->value();
        size_label->setText(QString::number(effect_size));
    }

    if(fps_slider && fps_label)
    {
        effect_fps = fps_slider->value();
        fps_label->setText(QString::number(effect_fps));
    }
    if(intensity_slider)
    {
        effect_intensity = intensity_slider->value();
        if(intensity_label)
        {
            intensity_label->setText(QString::number(effect_intensity));
        }
    }
    if(sharpness_slider)
    {
        effect_sharpness = sharpness_slider->value();
        if(sharpness_label)
        {
            sharpness_label->setText(QString::number(effect_sharpness));
        }
    }
    if(smoothing_slider)
    {
        effect_smoothing = (unsigned int)std::clamp(smoothing_slider->value(), 0, 100);
        if(smoothing_label)
        {
            smoothing_label->setText(QString::number(effect_smoothing));
        }
    }
    if(sampling_resolution_slider)
    {
        const int sv = sampling_resolution_slider->value();
        effect_sampling_resolution = (unsigned int)std::clamp(sv, 0, 100);
        if(sampling_resolution_label)
        {
            sampling_resolution_label->setText(QString::number(effect_sampling_resolution));
        }
    }
    /* No blocker rebuild here: effect sliders never move a blocker, and the relay light
       cache re-keys itself on its own settings. */
    emit ParametersChanged();
}
