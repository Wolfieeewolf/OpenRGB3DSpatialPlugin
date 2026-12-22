// SPDX-License-Identifier: GPL-2.0-or-later

#include "SpatialEffect3D.h"
#include "PluginCardSection.h"
#include "EffectSliderRow.h"
#include <QFormLayout>
#include "SpatialShaderCatalog.h"

#include "EffectMotionPanel.h"
#include "EffectOutputPanel.h"
#include "EffectGeometryPanel.h"
#include "EffectSurfacesPanel.h"
#include "EffectColorPanel.h"
#include "EffectCustomHost.h"
#include "EffectControlsRoot.h"
#include "EffectUiRows.h"
#include "StripKernelColormapPanel.h"
#include "StratumBandPanel.h"
#include "Colors.h"
#include "EffectStratumBlend.h"
#include "SpatialKernelColormap.h"
#include "PluginUiUtils.h"
#include "PluginLog.h"
#include "ui/widgets/EffectRoomOutputPanel.h"
#include "ui/widgets/EffectSliderPromote.h"
#include "StripPatternSurface.h"
#include "GpuRoomGridOverlay.h"
#include "SpatialOffscreenGlPool.h"
#include "Geometry3DUtils.h"
#include <cstring>
#include <QColor>
#include "EffectColorWheelDialog.h"
#include <QComboBox>
#include <QLabel>
#include <QMenu>
#include <QSignalBlocker>
#include <algorithm>
#include <cmath>
#include <cstdint>

static_assert(GpuRoomGridOverlayLayer::kPatternWidth <= SpatialStripFieldEngine::kMaxWidth,
              "pattern atlas width must fit SpatialStripFieldEngine");

SpatialEffect3D::SpatialEffect3D(QWidget* parent) : QWidget(parent)
{
    effect_speed = 0;
    effect_brightness = 100;
    effect_frequency = 0;
    effect_detail = 0;
    effect_size = 100;
    effect_scale = 100;
    scale_inverted = false;
    effect_bounds_mode = (int)BOUNDS_MODE_GLOBAL;
    effect_fps = 30;
    rainbow_mode = false;
    color_source_ = ColorSourceCustom;
    material_rich_ = 1;
    color_hue_shift_deg_ = 0.0f;
    color_sat_mul_ = 1.0f;
    spatial_mapping_mode = SpatialMappingMode::Off;
    compass_layer_spin_preset = 2;
    rainbow_progress = 0.0f;

    effect_sampler_influence_centi = 100;
    effect_sampler_compass_north_offset_deg = 0;
    effect_compass_discrete_zones = false;

    effect_rotation_yaw = 0.0f;
    effect_rotation_pitch = 0.0f;
    effect_rotation_roll = 0.0f;
    effect_axis_scale_rotation_yaw = 0.0f;
    effect_axis_scale_rotation_pitch = 0.0f;
    effect_axis_scale_rotation_roll = 0.0f;

    /* Default room-fixed hub. Mapped lights (LED_CENTROID) = centre of controllers. */
    reference_mode = REF_MODE_ROOM_CENTER;
    global_reference_point = {0.0f, 0.0f, 0.0f};
    custom_reference_point = {0.0f, 0.0f, 0.0f};
    use_custom_reference = false;

    colors.push_back(COLOR_RED);
    colors.push_back(COLOR_BLUE);

    effect_controls_group = nullptr;
    custom_effect_settings_host = nullptr;
    speed_slider = nullptr;
    brightness_slider = nullptr;
    frequency_slider = nullptr;
    detail_slider = nullptr;
    size_slider = nullptr;
    scale_slider = nullptr;
    scale_invert_check = nullptr;
    fps_slider = nullptr;
    speed_label = nullptr;
    brightness_label = nullptr;
    frequency_label = nullptr;
    detail_label = nullptr;
    size_label = nullptr;
    scale_label = nullptr;
    fps_label = nullptr;

    rotation_yaw_slider = nullptr;
    rotation_pitch_slider = nullptr;
    rotation_roll_slider = nullptr;
    rotation_yaw_label = nullptr;
    rotation_pitch_label = nullptr;
    rotation_roll_label = nullptr;
    rotation_reset_button = nullptr;
    axis_scale_rot_yaw_slider = nullptr;
    axis_scale_rot_pitch_slider = nullptr;
    axis_scale_rot_roll_slider = nullptr;
    axis_scale_rot_yaw_label = nullptr;
    axis_scale_rot_pitch_label = nullptr;
    axis_scale_rot_roll_label = nullptr;
    axis_scale_reset_button = nullptr;
    axis_scale_rot_reset_button = nullptr;

    color_controls_group = nullptr;
    color_pattern_settings_host = nullptr;
    band_modulation_settings_host = nullptr;
    rainbow_mode_check = nullptr;
    color_source_combo = nullptr;
    color_style_combo = nullptr;
    reset_look_button = nullptr;
    color_hue_row_ = nullptr;
    color_sat_row_ = nullptr;
    colour_block_widget_ = nullptr;
    colour_section_caption_ = nullptr;
    color_buttons_widget = nullptr;
    color_buttons_layout = nullptr;
    hue_palette_widget_ = nullptr;
    hue_palette_layout_ = nullptr;
    add_color_button = nullptr;
    remove_color_button = nullptr;
    hue_palette_buttons_.clear();

    start_effect_button = nullptr;
    stop_effect_button = nullptr;

    intensity_slider = nullptr;
    intensity_label = nullptr;
    sharpness_slider = nullptr;
    sharpness_label = nullptr;
    smoothing_slider = nullptr;
    smoothing_label = nullptr;
    sampling_resolution_slider = nullptr;
    sampling_resolution_label = nullptr;
    edge_shape_group = nullptr;
    edge_profile_combo = nullptr;
    edge_thickness_slider = nullptr;
    edge_thickness_label = nullptr;
    glow_level_slider = nullptr;
    glow_level_label = nullptr;
    effect_intensity = 100;
    effect_sharpness = 0;
    effect_smoothing = 0;
    effect_sampling_resolution = 100;
    effect_edge_profile = 2;
    effect_edge_thickness = 50;
    effect_glow_level = 15;

    scale_x_slider = nullptr;
    scale_x_label  = nullptr;
    scale_y_slider = nullptr;
    scale_y_label  = nullptr;
    scale_z_slider = nullptr;
    scale_z_label  = nullptr;
    effect_scale_x = 100;
    effect_scale_y = 100;
    effect_scale_z = 100;

    effect_path_axis = 1;
    effect_plane = 1;
    effect_surface_mask = SURF_ALL;
    effect_offset_x = 0;
    effect_offset_y = 0;
    effect_offset_z = 0;

    position_offset_group = nullptr;
    offset_x_slider = nullptr;
    offset_y_slider = nullptr;
    offset_z_slider = nullptr;
    offset_x_label = nullptr;
    offset_y_label = nullptr;
    offset_z_label = nullptr;

    surfaces_group = nullptr;
    surfaces_section = nullptr;
    output_shaping_section = nullptr;
    geometry_section = nullptr;
    colors_patterns_section = nullptr;
    band_modulation_section = nullptr;
    effect_specific_section = nullptr;
    effect_advanced_section = nullptr;
    path_plane_group = nullptr;
    path_axis_combo = nullptr;
    plane_combo = nullptr;
}

SpatialEffect3D::~SpatialEffect3D()
{
    if(SpatialOffscreenGlPool::hostContextReady())
    {
        SpatialOffscreenGlPool::Session gl;
        if(gl)
        {
            pattern_overlay_handoff_.destroy();
        }
    }
}

void SpatialEffect3D::CreateCommonEffectControls(QWidget* parent, bool include_start_stop)
{
    EffectControlsRoot* controls_root = new EffectControlsRoot();
    effect_controls_group = controls_root;
    QVBoxLayout* main_layout = controls_root->mainLayout();

    /* Play and Stop live on the layer stack; the layer card shows the name. */
    (void)include_start_stop;

    EffectMotionPanel* motion_pattern_group = new EffectMotionPanel(effect_speed,
                                                       effect_brightness,
                                                       effect_frequency,
                                                       effect_detail,
                                                       effect_size,
                                                       effect_scale,
                                                       scale_inverted,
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
    scale_slider = motion_pattern_group->scaleSlider();
    scale_label = motion_pattern_group->scaleLabel();
    scale_invert_check = motion_pattern_group->scaleInvertCheck();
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
                   &effect_specific_section,
                   false);

    PluginUiAddSectionBlock(main_layout, QStringLiteral("Motion"),
                   QStringLiteral("How fast and how large the pattern moves."),
                   motion_pattern_group,
                   &motion_section);

    CreateColorControls();
    PluginUiAddSectionBlock(main_layout, QStringLiteral("Colours"),
                   QStringLiteral("Base colors (Rainbow/Stops) plus optional pattern-kernel color modifiers."),
                   color_controls_group,
                   &colors_patterns_section,
                   false);
    PluginCardSection::SetTabFor(colors_patterns_section, QStringLiteral("Colour"));

    EffectCollapsibleSection* advanced = new EffectCollapsibleSection(
        QStringLiteral("Advanced"),
        QStringLiteral("Surfaces, output shaping, geometry, and height motion bands."));
    /* No tile of its own: its sections are tiles on the Colour and Room tabs. */
    advanced->setFlat(true);
    main_layout->addWidget(advanced);
    effect_advanced_section = advanced;
    QVBoxLayout* advanced_body = advanced->bodyLayout();

    surfaces_group = new EffectSurfacesPanel(effect_surface_mask, this);
    PluginUiAddSectionBlock(advanced_body, QStringLiteral("Surfaces"),
                            QStringLiteral("Optional: only light LEDs near the selected room shells (floor, ceiling, walls). "
                                           "All checked = no surface filter. "
                                           "To run the effect on part of the room (strips, desk, one wall), set zone and bounds on this layer in the Effect Stack."),
                            surfaces_group,
                            &surfaces_section,
                            false);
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
                   &output_shaping_section,
                   false);
    PluginCardSection::SetTabFor(output_shaping_section, QStringLiteral("Colour"));

    EffectGeometryPanel* geometry_group = new EffectGeometryPanel(effect_scale_x,
                                                   effect_scale_y,
                                                   effect_scale_z,
                                                   effect_axis_scale_rotation_yaw,
                                                   effect_axis_scale_rotation_pitch,
                                                   effect_axis_scale_rotation_roll,
                                                   effect_offset_x,
                                                   effect_offset_y,
                                                   effect_offset_z,
                                                   effect_rotation_yaw,
                                                   effect_rotation_pitch,
                                                   effect_rotation_roll);
    geometry_group->setToolTip(
        QStringLiteral("LED sampling uses this order: effect origin (room center or reference, plus center offset below) → "
                       "per-axis scale (X/Y/Z %) → scale-axis rotation → effect rotation (yaw/pitch/roll). "
                       "Overall coverage uses the Scale slider under Motion and pattern. "
                       "Choose zone and global/target bounds for this layer in the Effect Stack."));

    scale_x_slider = geometry_group->scaleXSlider();
    scale_x_label = geometry_group->scaleXLabel();
    scale_y_slider = geometry_group->scaleYSlider();
    scale_y_label = geometry_group->scaleYLabel();
    scale_z_slider = geometry_group->scaleZSlider();
    scale_z_label = geometry_group->scaleZLabel();
    axis_scale_reset_button = geometry_group->axisScaleResetButton();

    axis_scale_rot_yaw_slider = geometry_group->axisScaleRotYawSlider();
    axis_scale_rot_yaw_label = geometry_group->axisScaleRotYawLabel();
    axis_scale_rot_pitch_slider = geometry_group->axisScaleRotPitchSlider();
    axis_scale_rot_pitch_label = geometry_group->axisScaleRotPitchLabel();
    axis_scale_rot_roll_slider = geometry_group->axisScaleRotRollSlider();
    axis_scale_rot_roll_label = geometry_group->axisScaleRotRollLabel();
    axis_scale_rot_reset_button = geometry_group->axisScaleRotResetButton();

    position_offset_group = geometry_group->positionOffsetGroup();
    offset_x_slider = geometry_group->offsetXSlider();
    offset_x_label = geometry_group->offsetXLabel();
    offset_y_slider = geometry_group->offsetYSlider();
    offset_y_label = geometry_group->offsetYLabel();
    offset_z_slider = geometry_group->offsetZSlider();
    offset_z_label = geometry_group->offsetZLabel();

    rotation_yaw_slider = geometry_group->rotationYawSlider();
    rotation_yaw_label = geometry_group->rotationYawLabel();
    rotation_pitch_slider = geometry_group->rotationPitchSlider();
    rotation_pitch_label = geometry_group->rotationPitchLabel();
    rotation_roll_slider = geometry_group->rotationRollSlider();
    rotation_roll_label = geometry_group->rotationRollLabel();
    rotation_reset_button = geometry_group->rotationResetButton();

    PluginUiAddSectionBlock(advanced_body, QStringLiteral("Effect geometry"),
                   QStringLiteral(
                       "LED sampling uses this order: effect origin (room center or reference, plus center offset below) → "
                       "per-axis scale (X/Y/Z %) → scale-axis rotation → effect rotation (yaw/pitch/roll). "
                       "Overall coverage uses the Scale slider under Motion and pattern. "
                       "Choose zone and global/target bounds for this layer in the Effect Stack."),
                   geometry_group,
                   &geometry_section,
                   false);

    band_modulation_settings_host = new EffectCustomHost();
    PluginUiAddSectionBlock(advanced_body, QStringLiteral("Height bands"),
                   QStringLiteral("Floor / mid / ceiling: blend pattern speed, tightness, and phase, plus optional per-band "
                                  "room scroll, phase drift, or roll so calm effects still move across the room."),
                   band_modulation_settings_host,
                   &band_modulation_section,
                   false);
    PluginCardSection::SetTabFor(band_modulation_section, QStringLiteral("Room"));

    ConnectCommonEffectControlSignals(geometry_group);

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
    case SpatialEffectSettingsLayout::FullWithTransport:
        CreateCommonEffectControls(parent, true);
        break;
    case SpatialEffectSettingsLayout::CommonNoTransport:
        CreateCommonEffectControls(parent, false);
        break;
    case SpatialEffectSettingsLayout::CustomOnly:
        break;
    }

    QWidget* custom_host = GetCustomSettingsHost();
    SetupCustomUI(custom_host ? custom_host : parent);
}

void SpatialEffect3D::ConnectCommonEffectControlSignals(EffectGeometryPanel* geometry_panel)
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
    connect(scale_slider, &QSlider::valueChanged, this, &SpatialEffect3D::OnParameterChanged);
    connect(fps_slider, &QSlider::valueChanged, this, &SpatialEffect3D::OnParameterChanged);
    if(scale_invert_check)
    {
        connect(scale_invert_check, &QCheckBox::toggled, this, &SpatialEffect3D::OnParameterChanged);
    }
    connect(rotation_yaw_slider, &QSlider::valueChanged, this, &SpatialEffect3D::OnRotationChanged);
    connect(rotation_pitch_slider, &QSlider::valueChanged, this, &SpatialEffect3D::OnRotationChanged);
    connect(rotation_roll_slider, &QSlider::valueChanged, this, &SpatialEffect3D::OnRotationChanged);
    connect(rotation_reset_button, &QPushButton::clicked, this, &SpatialEffect3D::OnRotationResetClicked);
    connect(axis_scale_reset_button, &QPushButton::clicked, this, &SpatialEffect3D::OnAxisScaleResetClicked);
    connect(axis_scale_rot_reset_button, &QPushButton::clicked, this, &SpatialEffect3D::OnAxisScaleRotationResetClicked);
    if(geometry_panel)
    {
        connect(geometry_panel->offsetCenterResetButton(), &QPushButton::clicked, this, [this]() {
            effect_offset_x = effect_offset_y = effect_offset_z = 0;
            if(offset_x_slider)
            {
                offset_x_slider->setValue(0);
            }
            if(offset_y_slider)
            {
                offset_y_slider->setValue(0);
            }
            if(offset_z_slider)
            {
                offset_z_slider->setValue(0);
            }
            if(offset_x_label)
            {
                offset_x_label->setText(QStringLiteral("0%"));
            }
            if(offset_y_label)
            {
                offset_y_label->setText(QStringLiteral("0%"));
            }
            if(offset_z_label)
            {
                offset_z_label->setText(QStringLiteral("0%"));
            }
            emit ParametersChanged();
        });
    }
    connect(intensity_slider, &QSlider::valueChanged, this, &SpatialEffect3D::OnParameterChanged);
    connect(sharpness_slider, &QSlider::valueChanged, this, &SpatialEffect3D::OnParameterChanged);
    connect(smoothing_slider, &QSlider::valueChanged, this, &SpatialEffect3D::OnParameterChanged);
    connect(sampling_resolution_slider, &QSlider::valueChanged, this, &SpatialEffect3D::OnParameterChanged);
    connect(scale_x_slider, &QSlider::valueChanged, this, &SpatialEffect3D::OnParameterChanged);
    connect(offset_x_slider, &QSlider::valueChanged, this, &SpatialEffect3D::OnParameterChanged);
    connect(offset_y_slider, &QSlider::valueChanged, this, &SpatialEffect3D::OnParameterChanged);
    connect(offset_z_slider, &QSlider::valueChanged, this, &SpatialEffect3D::OnParameterChanged);
    connect(scale_y_slider, &QSlider::valueChanged, this, &SpatialEffect3D::OnParameterChanged);
    connect(scale_z_slider, &QSlider::valueChanged, this, &SpatialEffect3D::OnParameterChanged);
    connect(axis_scale_rot_yaw_slider, &QSlider::valueChanged, this, &SpatialEffect3D::OnParameterChanged);
    connect(axis_scale_rot_pitch_slider, &QSlider::valueChanged, this, &SpatialEffect3D::OnParameterChanged);
    connect(axis_scale_rot_roll_slider, &QSlider::valueChanged, this, &SpatialEffect3D::OnParameterChanged);

    ApplyControlVisibility();

    connect(rotation_yaw_slider, &QSlider::valueChanged, rotation_yaw_label, [this](int value) {
        rotation_yaw_label->setText(QString::number(value) + "°");
        effect_rotation_yaw = (float)value;
    });
    connect(rotation_pitch_slider, &QSlider::valueChanged, rotation_pitch_label, [this](int value) {
        rotation_pitch_label->setText(QString::number(value) + "°");
        effect_rotation_pitch = (float)value;
    });
    connect(rotation_roll_slider, &QSlider::valueChanged, rotation_roll_label, [this](int value) {
        rotation_roll_label->setText(QString::number(value) + "°");
        effect_rotation_roll = (float)value;
    });
    connect(axis_scale_rot_yaw_slider, &QSlider::valueChanged, axis_scale_rot_yaw_label, [this](int value) {
        axis_scale_rot_yaw_label->setText(QString::number(value) + "°");
        effect_axis_scale_rotation_yaw = (float)value;
    });
    connect(axis_scale_rot_pitch_slider, &QSlider::valueChanged, axis_scale_rot_pitch_label, [this](int value) {
        axis_scale_rot_pitch_label->setText(QString::number(value) + "°");
        effect_axis_scale_rotation_pitch = (float)value;
    });
    connect(axis_scale_rot_roll_slider, &QSlider::valueChanged, axis_scale_rot_roll_label, [this](int value) {
        axis_scale_rot_roll_label->setText(QString::number(value) + "°");
        effect_axis_scale_rotation_roll = (float)value;
    });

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
    connect(scale_slider, &QSlider::valueChanged, scale_label, [this](int value) {
        scale_label->setText(QString::number(value));
        effect_scale = value;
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
    connect(scale_x_slider, &QSlider::valueChanged, scale_x_label, [this](int value) {
        scale_x_label->setText(QString::number(value) + "%");
        effect_scale_x = (unsigned int)value;
    });
    connect(scale_y_slider, &QSlider::valueChanged, scale_y_label, [this](int value) {
        scale_y_label->setText(QString::number(value) + "%");
        effect_scale_y = (unsigned int)value;
    });
    connect(scale_z_slider, &QSlider::valueChanged, scale_z_label, [this](int value) {
        scale_z_label->setText(QString::number(value) + "%");
        effect_scale_z = (unsigned int)value;
    });
    connect(offset_x_slider, &QSlider::valueChanged, offset_x_label, [this](int value) {
        offset_x_label->setText(QString::number(value) + "%");
        effect_offset_x = value;
    });
    connect(offset_y_slider, &QSlider::valueChanged, offset_y_label, [this](int value) {
        offset_y_label->setText(QString::number(value) + "%");
        effect_offset_y = value;
    });
    connect(offset_z_slider, &QSlider::valueChanged, offset_z_label, [this](int value) {
        offset_z_label->setText(QString::number(value) + "%");
        effect_offset_z = value;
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

void SpatialEffect3D::LoadEffectStripColormapSettings(const nlohmann::json& settings)
{
    effect_strip_cmap_on = false;
    effect_strip_cmap_kernel = 0;
    effect_strip_cmap_rep = 4.0f;
    effect_strip_cmap_unfold = 0;
    effect_strip_cmap_dir = 0.0f;
    effect_strip_cmap_color_from_ = 0;

    StripColormapLoadCanonical(settings,
                               effect_strip_cmap_on,
                               effect_strip_cmap_kernel,
                               effect_strip_cmap_rep,
                               effect_strip_cmap_unfold,
                               effect_strip_cmap_dir,
                               effect_strip_cmap_color_from_);

    SyncEffectStripColormapPanelFromModel();
}

void SpatialEffect3D::SaveEffectStripColormapSettings(nlohmann::json& j) const
{
    bool on = effect_strip_cmap_on;
    int kern = effect_strip_cmap_kernel;
    float rep = effect_strip_cmap_rep;
    int unfold = effect_strip_cmap_unfold;
    float dir = effect_strip_cmap_dir;
    int color_from = effect_strip_cmap_color_from_;
    if(effect_strip_cmap_panel)
    {
        on = effect_strip_cmap_panel->useStripColormap();
        kern = effect_strip_cmap_panel->kernelId();
        rep = effect_strip_cmap_panel->kernelRepeats();
        unfold = effect_strip_cmap_panel->unfoldMode();
        dir = effect_strip_cmap_panel->directionDeg();
        color_from = effect_strip_cmap_panel->colorFrom();
    }
    StripColormapSaveCanonical(j, on, kern, rep, unfold, dir, color_from);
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

void SpatialEffect3D::LoadEffectStratumSettings(const nlohmann::json& settings)
{
    effect_stratum_layout_mode = 0;
    effect_stratum_tuning_ = {};

    EffectStratumBlend::LoadBandTuningJson(settings, effect_stratum_layout_mode, effect_stratum_tuning_);
    SyncEffectStratumPanelFromModel();
}

void SpatialEffect3D::SaveEffectStratumSettings(nlohmann::json& j) const
{
    int mode = effect_stratum_layout_mode;
    EffectStratumBlend::BandTuningPct tuning = effect_stratum_tuning_;
    if(effect_stratum_panel)
    {
        mode = effect_stratum_panel->layoutMode();
        tuning = effect_stratum_panel->tuning();
    }
    EffectStratumBlend::SaveBandTuningJson(j, mode, tuning);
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
    /* Match VolumeDisplayFinish410 applyHueSat: fract(h + deg/360), sat *= mul. */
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

    rainbow_mode_check = nullptr;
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
        if(slider == scale_slider && scale_invert_check)
        {
            scale_invert_check->setVisible(visible);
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
    if(slider == scale_slider && scale_invert_check)
    {
        scale_invert_check->setVisible(visible);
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
    /* Coverage is the Placement box now (Documentation/UI-Cards.md); the slider stays hidden
       so its saved value still loads. */
    SetControlGroupVisibility(scale_slider, scale_label, "Scale:", false);
    SetControlGroupVisibility(fps_slider, fps_label, "FPS:", info.show_fps_control);
    SetControlGroupVisibility(thickness_slider, thickness_label, "Thickness:", info.show_thickness_control);
    SetControlGroupVisibility(edge_fade_slider, edge_fade_label, "Edge fade:", info.show_edge_fade_control);
    SetControlGroupVisibility(count_slider, count_label, "Count:", info.show_count_control);
    if(path_axis_combo)
    {
        path_axis_combo->setVisible(info.show_path_axis_control);
        const QList<QLabel*> labels = path_axis_combo->parentWidget()
            ? path_axis_combo->parentWidget()->findChildren<QLabel*>()
            : QList<QLabel*>();
        for(QLabel* label : labels)
        {
            if(label->text() == QStringLiteral("Path:"))
            {
                label->setVisible(info.show_path_axis_control);
                break;
            }
        }
    }
    if(plane_combo)
    {
        plane_combo->setVisible(info.show_plane_control);
        const QList<QLabel*> labels = plane_combo->parentWidget()
            ? plane_combo->parentWidget()->findChildren<QLabel*>()
            : QList<QLabel*>();
        for(QLabel* label : labels)
        {
            if(label->text() == QStringLiteral("Projection:"))
            {
                label->setVisible(info.show_plane_control);
                break;
            }
        }
    }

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
    if(geometry_section)
    {
        /* Position, size and rotation are edited in Placement; skew on the gizmo. */
        geometry_section->setVisible(false);
    }
    if(position_offset_group)
    {
        position_offset_group->setVisible(info.show_position_offset_control);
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
        intended_visible(geometry_section) ||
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

    if(scale_slider && scale_label)
    {
        effect_scale = scale_slider->value();
        scale_label->setText(QString::number(effect_scale));
    }

    if(scale_invert_check)
    {
        scale_inverted = scale_invert_check->isChecked();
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
    if(edge_profile_combo)
    {
        effect_edge_profile = std::clamp(edge_profile_combo->currentIndex(), 0, 4);
    }
    if(offset_x_slider)
    {
        effect_offset_x = offset_x_slider->value();
    }
    if(offset_y_slider)
    {
        effect_offset_y = offset_y_slider->value();
    }
    if(offset_z_slider)
    {
        effect_offset_z = offset_z_slider->value();
    }
    if(offset_x_label)
    {
        offset_x_label->setText(QString::number(effect_offset_x) + "%");
    }
    if(offset_y_label)
    {
        offset_y_label->setText(QString::number(effect_offset_y) + "%");
    }
    if(offset_z_label)
    {
        offset_z_label->setText(QString::number(effect_offset_z) + "%");
    }
    emit ParametersChanged();
}

void SpatialEffect3D::OnRotationChanged()
{
    if(rotation_yaw_slider)
    {
        effect_rotation_yaw = (float)rotation_yaw_slider->value();
        if(rotation_yaw_label)
        {
            rotation_yaw_label->setText(QString::number((int)effect_rotation_yaw) + "°");
        }
    }
    if(rotation_pitch_slider)
    {
        effect_rotation_pitch = (float)rotation_pitch_slider->value();
        if(rotation_pitch_label)
        {
            rotation_pitch_label->setText(QString::number((int)effect_rotation_pitch) + "°");
        }
    }
    if(rotation_roll_slider)
    {
        effect_rotation_roll = (float)rotation_roll_slider->value();
        if(rotation_roll_label)
        {
            rotation_roll_label->setText(QString::number((int)effect_rotation_roll) + "°");
        }
    }
    emit ParametersChanged();
}

void SpatialEffect3D::OnRotationResetClicked()
{
    effect_rotation_yaw = 0.0f;
    effect_rotation_pitch = 0.0f;
    effect_rotation_roll = 0.0f;
    
    if(rotation_yaw_slider)
    {
        rotation_yaw_slider->setValue(0);
    }
    if(rotation_pitch_slider)
    {
        rotation_pitch_slider->setValue(0);
    }
    if(rotation_roll_slider)
    {
        rotation_roll_slider->setValue(0);
    }
    
    emit ParametersChanged();
}

void SpatialEffect3D::OnAxisScaleResetClicked()
{
    effect_scale_x = 100;
    effect_scale_y = 100;
    effect_scale_z = 100;

    if(scale_x_slider)
    {
        scale_x_slider->setValue(100);
    }
    if(scale_y_slider)
    {
        scale_y_slider->setValue(100);
    }
    if(scale_z_slider)
    {
        scale_z_slider->setValue(100);
    }
    if(scale_x_label)
    {
        scale_x_label->setText("100%");
    }
    if(scale_y_label)
    {
        scale_y_label->setText("100%");
    }
    if(scale_z_label)
    {
        scale_z_label->setText("100%");
    }

    emit ParametersChanged();
}

void SpatialEffect3D::OnAxisScaleRotationResetClicked()
{
    effect_axis_scale_rotation_yaw = 0.0f;
    effect_axis_scale_rotation_pitch = 0.0f;
    effect_axis_scale_rotation_roll = 0.0f;

    if(axis_scale_rot_yaw_slider)
    {
        axis_scale_rot_yaw_slider->setValue(0);
    }
    if(axis_scale_rot_pitch_slider)
    {
        axis_scale_rot_pitch_slider->setValue(0);
    }
    if(axis_scale_rot_roll_slider)
    {
        axis_scale_rot_roll_slider->setValue(0);
    }
    if(axis_scale_rot_yaw_label)
    {
        axis_scale_rot_yaw_label->setText("0°");
    }
    if(axis_scale_rot_pitch_label)
    {
        axis_scale_rot_pitch_label->setText("0°");
    }
    if(axis_scale_rot_roll_label)
    {
        axis_scale_rot_roll_label->setText("0°");
    }

    emit ParametersChanged();
}

void SpatialEffect3D::PrepareStripColormapAssist(std::uint64_t render_sequence, float time_sec)
{
    if(!UseEffectStripColormap())
    {
        return;
    }

    if(!strip_cmap_body_ready_)
    {
        strip_cmap_assist_.setFragmentBody(SpatialPatternKernelShader());
        strip_cmap_assist_.setWidth(GpuRoomGridOverlayLayer::kPatternWidth);
        strip_cmap_body_ready_ = true;
    }

    const float freq_norm = std::clamp(0.35f + GetNormalizedFrequency() * 1.2f, 0.25f, 2.5f);
    const float detail_norm = std::clamp(0.35f + GetNormalizedDetail() * 1.2f, 0.25f, 2.5f);
    float phase_eff = 0.0f;
    float time_eff = 0.0f;
    float kernel_rep_eff = 1.0f;
    /* Frame clock — per-LED phase still drives unfold s01 in SampleEffectStripColormap01. */
    const float phase01_frame = std::fmod(time_sec * (0.12f + 0.18f * freq_norm) + 1000.0f, 1.0f);
    StripColormapClockScale(freq_norm, detail_norm, GetEffectStripColormapRepeats(),
                            phase01_frame, time_sec, phase_eff, time_eff, kernel_rep_eff);

    if(GetEffectStripColormapUnfold() == (int)StripPatternSurface::UnfoldMode::StaticRoomPlane)
    {
        phase_eff = 0.0f;
        time_eff = 0.0f;
    }

    const float vp[4] = {
        (float)SpatialPatternKernelClamp(GetEffectStripColormapKernel()),
        phase_eff,
        kernel_rep_eff,
        time_eff
    };
    if(!strip_cmap_assist_.prepare(render_sequence, time_sec, vp, 4))
    {
        static bool logged_once = false;
        if(!logged_once)
        {
            logged_once = true;
            const QString err = strip_cmap_assist_.lastError();
            const QByteArray err_bytes = err.isEmpty() ? QByteArray("ensureReady failed") : err.toUtf8();
            LOG_WARNING("[OpenRGB3DSpatialPlugin] Strip colormap assist unavailable: %s",
                        err_bytes.constData());
        }
    }
}

float SpatialEffect3D::SampleEffectStripColormap01(float kernel_rep,
                                                   int unfold_mode,
                                                   float dir_deg,
                                                   float phase01,
                                                   float time_sec,
                                                   const GridContext3D& grid,
                                                   float feature_size,
                                                   const Vector3D& origin,
                                                   const Vector3D& rot) const
{
    if(!UseEffectStripColormap())
    {
        return 0.0f;
    }

    const float freq_norm = std::clamp(0.35f + GetNormalizedFrequency() * 1.2f, 0.25f, 2.5f);
    const float detail_norm = std::clamp(0.35f + GetNormalizedDetail() * 1.2f, 0.25f, 2.5f);
    float phase_eff = 0.0f;
    float time_eff = 0.0f;
    [[maybe_unused]] float kernel_rep_eff = 1.0f;
    /* Kernel motion follows Speed like every other engine (Speed-scaled seconds). */
    StripColormapClockScale(freq_norm, detail_norm, kernel_rep, phase01, GetMotionSeconds(time_sec),
                            phase_eff, time_eff, kernel_rep_eff);

    /* Same box as SampleVolumeLocalUv01 (Scale, per-axis Effect scale, rotation via rot). */
    float hx = 1.0f, hy = 1.0f, hz = 1.0f;
    GetVolumeHalfExtents(grid, hx, hy, hz);
    float lx = 0.0f, ly = 0.0f, lz = 0.0f;
    StripColormapLocalAxes(hx, hy, hz, feature_size, origin, rot, lx, ly, lz);

    float phase_use = phase_eff;
    float time_use = time_eff;
    const float s01 = StripColormapComputeS01(unfold_mode, dir_deg, phase_eff, time_eff,
                                              lx, ly, lz, phase_use, time_use);

    /* Fail closed: strip kernels are GPU-only (shared pool). No CPU sine dual. */
    return std::clamp(strip_cmap_assist_.sample01(s01), 0.0f, 1.0f);
}

RGBColor SpatialEffect3D::ResolveEffectStripKernelColor(int kernel_id, float palette01, float time) const
{
    /* Animated palettes scroll hue over time; that is a colour cycle, so Frequency drives it. */
    return ResolveStripKernelFinalColor(kernel_id, palette01, GetColorCycleSeconds(time));
}

RGBColor SpatialEffect3D::ResolvePatternColor(float time,
                                              const GridContext3D& grid,
                                              const Vector3D& origin,
                                              const Vector3D& rotated_pos) const
{
    /* Strip sample is encoded kernel k as (k+1)/2 — pattern motion / shade. */
    const float k01 = SampleEffectStripColormap01(GetEffectStripColormapRepeats(),
                                                  GetEffectStripColormapUnfold(),
                                                  GetEffectStripColormapDirectionDeg(),
                                                  0.0f,
                                                  time,
                                                  grid,
                                                  GetNormalizedSize(),
                                                  origin,
                                                  rotated_pos);

    if(!UseEffectStripColormapEffectColors())
    {
        /* Color from Pattern: kernel palette at k (legacy behaviour). */
        return ResolveEffectStripKernelColor(GetEffectStripColormapKernel(), k01, time);
    }

    /* Color from Effect: Look/Custom/Rainbow at spatial strip position, Hue/Sat, Flat/Rich. */
    const float freq_norm = std::clamp(0.35f + GetNormalizedFrequency() * 1.2f, 0.25f, 2.5f);
    const float detail_norm = std::clamp(0.35f + GetNormalizedDetail() * 1.2f, 0.25f, 2.5f);
    float phase_eff = 0.0f;
    float time_eff = 0.0f;
    float kernel_rep_eff = 1.0f;
    StripColormapClockScale(freq_norm, detail_norm, GetEffectStripColormapRepeats(), 0.0f,
                            GetMotionSeconds(time), phase_eff, time_eff, kernel_rep_eff);
    float hx = 1.0f, hy = 1.0f, hz = 1.0f;
    GetVolumeHalfExtents(grid, hx, hy, hz);
    float lx = 0.0f, ly = 0.0f, lz = 0.0f;
    StripColormapLocalAxes(hx, hy, hz, GetNormalizedSize(), origin, rotated_pos, lx, ly, lz);
    float phase_use = phase_eff;
    float time_use = time_eff;
    const float s01 = StripColormapComputeS01(GetEffectStripColormapUnfold(),
                                              GetEffectStripColormapDirectionDeg(),
                                              phase_eff, time_eff, lx, ly, lz,
                                              phase_use, time_use);

    RGBColor base = GetRainbowMode() ? GetRainbowColor(s01 * 360.0f) : GetColorAtPosition(s01);
    base = PreviewColorWithHueSat(base, GetColorHueShiftDeg(), GetColorSatMul());

    const float shade = std::clamp(k01, 0.0f, 1.0f);
    auto lerpf = [](float a, float b, float t) { return a + (b - a) * t; };
    int r = (int)RGBGetRValue(base);
    int g = (int)RGBGetGValue(base);
    int b = (int)RGBGetBValue(base);
    if(GetMaterialRich() == 0)
    {
        /* Flat: colour × intensity from kernel. */
        const float lum = lerpf(0.12f, 1.0f, shade);
        r = (int)std::lround(std::clamp((float)r * lum, 0.0f, 255.0f));
        g = (int)std::lround(std::clamp((float)g * lum, 0.0f, 255.0f));
        b = (int)std::lround(std::clamp((float)b * lum, 0.0f, 255.0f));
    }
    else
    {
        /* Rich: same-hue shade/lift from kernel (no white wash). */
        const float lum = lerpf(0.38f, 1.0f, std::pow(shade, 0.72f));
        const float tip = lerpf(1.0f, 1.28f, shade * 0.35f);
        r = (int)std::lround(std::clamp((float)r * lum * tip, 0.0f, 255.0f));
        g = (int)std::lround(std::clamp((float)g * lum * tip, 0.0f, 255.0f));
        b = (int)std::lround(std::clamp((float)b * lum * tip, 0.0f, 255.0f));
    }
    return ToRGBColor(r, g, b);
}

void SpatialEffect3D::FillOverlayPattern(GpuRoomGridOverlayLayer& out, float time) const
{
    out.pattern_on = false;
    out.pattern_pool_src_tex = 0;
    if(!UseEffectStripColormap())
    {
        return;
    }
    constexpr int n = GpuRoomGridOverlayLayer::kPatternWidth;
    if(!strip_cmap_assist_.copyStrip01(out.pattern_strip, n))
    {
        return;
    }
    const int kernel = GetEffectStripColormapKernel();
    const float cycle_sec = GetColorCycleSeconds(time);
    out.pattern_color_from = GetEffectStripColormapColorFrom();
    out.pattern_material_rich = GetMaterialRich();
    for(int i = 0; i < n; ++i)
    {
        const float t = (float)i / (float)n;
        RGBColor c;
        if(UseEffectStripColormapEffectColors())
        {
            c = GetRainbowMode() ? GetRainbowColor(t * 360.0f) : GetColorAtPosition(t);
            c = PreviewColorWithHueSat(c, GetColorHueShiftDeg(), GetColorSatMul());
        }
        else
        {
            /* Entry i = palette position i/n (the palette wraps, so never sample 1.0). */
            c = ResolveStripKernelFinalColor(kernel, t, cycle_sec);
        }
        out.pattern_lut[i][0] = (float)RGBGetRValue(c) / 255.0f;
        out.pattern_lut[i][1] = (float)RGBGetGValue(c) / 255.0f;
        out.pattern_lut[i][2] = (float)RGBGetBValue(c) / 255.0f;
    }
    out.pattern_unfold = GetEffectStripColormapUnfold();
    out.pattern_dir_deg = GetEffectStripColormapDirectionDeg();
    out.pattern_feature = std::max(0.05f, GetNormalizedSize());

    /* EffectPhaseOnly uses one strip position for the whole room: same clock and formula as
       SampleEffectStripColormap01 (phase 0, Speed-scaled seconds). */
    const float freq_norm = std::clamp(0.35f + GetNormalizedFrequency() * 1.2f, 0.25f, 2.5f);
    const float detail_norm = std::clamp(0.35f + GetNormalizedDetail() * 1.2f, 0.25f, 2.5f);
    float phase_eff = 0.0f;
    float time_eff = 0.0f;
    float rep_eff = 1.0f;
    StripColormapClockScale(freq_norm, detail_norm, GetEffectStripColormapRepeats(), 0.0f,
                            GetMotionSeconds(time), phase_eff, time_eff, rep_eff);
    float phase_use = 0.0f;
    float time_use = 0.0f;
    out.pattern_phase_s01 = StripColormapComputeS01((int)StripPatternSurface::UnfoldMode::EffectPhaseOnly, 0.0f,
                                                    phase_eff, time_eff, 0.0f, 0.0f, 0.0f, phase_use, time_use);

    /* Pool warm → durable handoff only (fail closed). Pool cold → viewport uploads floats. */
    if(SpatialOffscreenGlPool::hostContextReady())
    {
        SpatialOffscreenGlPool::Session gl;
        if(!gl)
        {
            return;
        }
        std::vector<float> texels((size_t)n * 2u * 4u, 0.0f);
        for(int x = 0; x < n; ++x)
        {
            texels[(size_t)x * 4u] = out.pattern_strip[x];
            float* pal = &texels[((size_t)n + (size_t)x) * 4u];
            pal[0] = out.pattern_lut[x][0];
            pal[1] = out.pattern_lut[x][1];
            pal[2] = out.pattern_lut[x][2];
            pal[3] = 1.0f;
        }
        pattern_overlay_handoff_.releaseDeferred();
        if(!pattern_overlay_handoff_.publishFromRgba32f(texels.data(), n, 2))
        {
            return;
        }
        out.pattern_pool_src_tex = pattern_overlay_handoff_.textureId();
    }
    out.pattern_on = true;
}

void SpatialEffect3D::FillOverlayVolumeFrame(GpuRoomGridOverlayLayer& out, const GridContext3D& grid)
{
    out.brightness = (float)GetBrightness() / 100.0f;
    out.volume_tools = effect_volume_tools_unlocked;
    out.volume_shape = effect_volume_tools_unlocked ? effect_volume_shape : (int)VOLUME_SHAPE_BOX;
    out.shear_xy = effect_shear_xy;
    out.shear_xz = effect_shear_xz;
    out.shear_yz = effect_shear_yz;

    const Vector3D origin = GetEffectOriginGrid(grid);
    out.origin[0] = origin.x;
    out.origin[1] = origin.y;
    out.origin[2] = origin.z;
    out.room_min[0] = grid.min_x;
    out.room_min[1] = grid.min_y;
    out.room_min[2] = grid.min_z;
    out.room_max[0] = grid.max_x;
    out.room_max[1] = grid.max_y;
    out.room_max[2] = grid.max_z;

    float hx = 1.0f, hy = 1.0f, hz = 1.0f;
    GetVolumeHalfExtents(grid, hx, hy, hz);
    out.half_ext[0] = hx;
    out.half_ext[1] = hy;
    out.half_ext[2] = hz;

    Rotation3D rot;
    rot.x = effect_rotation_pitch;
    rot.y = effect_rotation_yaw;
    rot.z = effect_rotation_roll;
    float m[9];
    Geometry3D::ComputeRotationMatrix(rot, m);
    /* Row-major R memcpy'd into QMatrix3x3.data() yields GLSL R^T * v (VolumeWorldDeltaToLocal). */
    std::memcpy(out.rot_inv, m, sizeof(m));
}
