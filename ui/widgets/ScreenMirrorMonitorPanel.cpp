// SPDX-License-Identifier: GPL-2.0-or-later

#include "ScreenMirrorMonitorPanel.h"
#include "CaptureZonesWidget.h"
#include "DisplayPlaneCaptureCombo.h"
#include "DisplayPlaneCaptureUi.h"
#include "EffectSliderPromote.h"
#include "EffectSliderRow.h"
#include "PluginCardSection.h"
#include "ScreenMirror_Internal.h"
#include "ui_ScreenMirrorMonitorSettings.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <string>

static void MoveFormRowTo(QFormLayout* src, QWidget* field, QFormLayout* dest)
{
    const QFormLayout::TakeRowResult taken = src->takeRow(field);
    dest->addRow(taken.labelItem ? taken.labelItem->widget() : nullptr, field);
    delete taken.labelItem;
    delete taken.fieldItem;
}

ScreenMirrorMonitorPanel::ScreenMirrorMonitorPanel(ScreenMirror* effect, ScreenMirror::MonitorSettings& settings,
                                                   const DisplayPlane3D& plane, QWidget* parent)
    : QWidget(parent)
    , ui(new Ui::ScreenMirrorMonitorSettings)
    , effect_(effect)
    , settings_(settings)
{
    typedef ScreenMirror::MonitorSettings::Widgets Widgets;
    ui->setupUi(this);
    for(QFormLayout* form : {ui->reachForm, ui->brightnessForm, ui->blackBarsForm, ui->previewForm})
    {
        AlignFormCaptions(form);
    }
    const QString percent = QStringLiteral("%");
    Widgets& w = settings.widgets;

    WireCapture(plane);

    WireRow(ui->scaleRow, &Widgets::scale,
            tr("Ambilight fill radius as % of room corner distance from this display plane's centre (not Room light "
               "reach mm). Start near 55%; raise only if far walls stay dark. Edge softness / Falloff curve shape "
               "the fade."),
            percent);
    w.scale_invert = ui->scaleInvertCheck;
    WireCheck(ui->scaleInvertCheck, settings.scale_inverted,
              tr("On (default): bright near this display plane's centre, darker with distance. "
                 "Off: far LEDs stay brighter."));
    WireRow(ui->falloffCurveRow, &Widgets::falloff_curve,
            tr("Shapes distance falloff from this display's centre: 50% = gradual, 100% = linear, 200% = sharper edge."),
            percent);
    WireRow(ui->softnessRow, &Widgets::softness,
            tr("Flat bright core inside Ambilight reach before fading (0\u2013100%; 0 = pure gradient, high values "
               "fill most of the reach and look like a room wash \u2014 keep low unless you want that)."),
            percent);
    WireRow(ui->brightnessRow, &Widgets::brightness,
            tr("Overall output level (0\u2013100%). 100% = full. For more punch, raise Vibrance."), percent);
    WireRow(ui->brightnessThresholdRow, &Widgets::brightness_threshold,
            tr("Floor for dim pixels (0-255). 0 = off, higher = only brighter content passes at full strength. "
               "Strong reds, greens and blues are kept."));
    WireRow(ui->whiteRolloffRow, &Widgets::white_rolloff,
            tr("Takes grey and white out of the picture (0-125%; 70-80% suits most). 100% = all of it, "
               "101-125% = extra colour on top."),
            percent);
    WireRow(ui->vibranceRow, &Widgets::vibrance,
            tr("Saturation (0-200%). 100% = no change, below = more muted, above = more vivid."), percent);
    WireGains();
    WireRow(ui->smoothingRow, &Widgets::smoothing, tr("Smooths changes over time to reduce flicker (0-500 ms)."),
            QStringLiteral(" ms"));

    WireRow(ui->blackBarTopRow, &Widgets::black_bar_top, tr("Crop from the top edge (0\u201349%)."), percent);
    WireRow(ui->blackBarBottomRow, &Widgets::black_bar_bottom, tr("Crop from the bottom edge (0\u201349%)."), percent);
    WireRow(ui->blackBarLeftRow, &Widgets::black_bar_left, tr("Crop from the left edge (0\u201349%)."), percent);
    WireRow(ui->blackBarRightRow, &Widgets::black_bar_right, tr("Crop from the right edge (0\u201349%)."), percent);
    w.black_bar_link_vertical = ui->blackBarLinkVerticalCheck;
    w.black_bar_link_horizontal = ui->blackBarLinkHorizontalCheck;
    ui->blackBarLinkVerticalCheck->setChecked(settings.black_bar_link_vertical);
    ui->blackBarLinkHorizontalCheck->setChecked(settings.black_bar_link_horizontal);
    WireLinkedBars(ui->blackBarTopRow, ui->blackBarBottomRow, ui->blackBarLinkVerticalCheck);
    WireLinkedBars(ui->blackBarLeftRow, ui->blackBarRightRow, ui->blackBarLinkHorizontalCheck);

    w.calibration_pattern = ui->calibrationPatternCheck;
    WireCheck(ui->calibrationPatternCheck, settings.show_calibration_pattern,
              tr("Drive LEDs from a red / green / blue / yellow test image (same as the zone preview). "
                 "Brightness, threshold, Ambilight reach / falloff, vibrance, and related sliders all apply."));
    connect(ui->calibrationPatternCheck, &QCheckBox::toggled, effect, [check = ui->calibrationPatternCheck]() {
        SyncCalibrationChrome(check);
    });
    w.screen_preview = ui->screenPreviewCheck;
    WireCheck(ui->screenPreviewCheck, settings.show_screen_preview,
              tr("Show captured screen on display planes in the 3D viewport. Turn off to save CPU/GPU."));

    w.zones = new CaptureZonesWidget(settings, plane.GetName(), ui->captureZonesHost);
    w.propagation_speed = w.zones->PropagationSpeedSlider();
    w.wave_time_to_edge = w.zones->WaveTimeSpin();
    connect(w.zones, &CaptureZonesWidget::valueChanged, effect, &ScreenMirror::OnParameterChanged);

    ArrangeTiles();
    SyncCalibrationChrome(ui->calibrationPatternCheck);
}

ScreenMirrorMonitorPanel::~ScreenMirrorMonitorPanel()
{
    delete ui;
}

void ScreenMirrorMonitorPanel::WireCapture(const DisplayPlane3D& plane)
{
    ui->captureCaption->setText(DisplayPlaneCaptureUi::Caption());
    ApplyRightAlignedCaption(ui->captureCaption, ui->captureCaption->sizeHint().width());
    ui->captureRefreshButton->setToolTip(DisplayPlaneCaptureUi::RefreshToolTip());

    QComboBox* const combo = ui->captureCombo;
    settings_.widgets.capture_combo = combo;
    combo->setToolTip(DisplayPlaneCaptureUi::ComboToolTip());
    combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    combo->setMinimumContentsLength(8);
    FillDisplayPlaneCaptureCombo(combo, plane.GetCaptureSourceId());

    /* By name: the plane may be deleted while this page is open. */
    const std::string plane_name = plane.GetName();
    connect(combo, &QComboBox::currentIndexChanged, effect_, [effect = effect_, plane_name, combo](int) {
        if(DisplayPlane3D* const chosen = FindDisplayPlaneByName(plane_name))
        {
            ApplyCaptureComboToPlane(chosen, combo);
            DisplayPlaneManager::instance()->NotifyEdited();
            effect->RefreshMonitorStatus();
        }
    });
    connect(ui->captureRefreshButton, &QPushButton::clicked, this, [plane_name, combo]() {
        const DisplayPlane3D* const chosen = FindDisplayPlaneByName(plane_name);
        FillDisplayPlaneCaptureCombo(combo, chosen ? chosen->GetCaptureSourceId() : std::string());
    });
}

/** A row that shows and sets the setting of that slider (kSliderSettings). */
void ScreenMirrorMonitorPanel::WireRow(EffectSliderRow* row, SliderOf slider, const QString& tooltip, const QString& suffix)
{
    for(const SliderSetting& s : kSliderSettings)
    {
        if(s.slider == slider)
        {
            row->configure(s.low, s.high, (int)std::lround(settings_.*s.value * s.scale), tooltip);
        }
    }
    row->setSuffix(suffix);
    settings_.widgets.*slider = row->slider();
    connect(row->spinBox(), &QSpinBox::valueChanged, effect_, &ScreenMirror::OnParameterChanged);
}

void ScreenMirrorMonitorPanel::WireCheck(QCheckBox* box, bool checked, const QString& tooltip)
{
    box->setChecked(checked);
    box->setToolTip(tooltip);
    connect(box, &QCheckBox::toggled, effect_, &ScreenMirror::OnParameterChanged);
}

void ScreenMirrorMonitorPanel::WireGains()
{
    typedef ScreenMirror::MonitorSettings::Widgets Widgets;
    QHBoxLayout* const layout = new QHBoxLayout(ui->ledTrimHost);
    layout->setContentsMargins(0, 0, 0, 0);
    const auto add = [this, layout](const QString& title, SliderOf slider) {
        EffectSliderRow* const channel = new EffectSliderRow(ui->ledTrimHost);
        channel->setCaptionText(title);
        WireRow(channel, slider,
                tr("Per-channel multiplier for this display (50-200%). 100% = neutral. "
                   "Lower green slightly if oranges read yellow on the strip."),
                QStringLiteral("%"));
        layout->addWidget(channel, 1);
    };
    add(QStringLiteral("R"), &Widgets::gain_r);
    add(QStringLiteral("G"), &Widgets::gain_g);
    add(QStringLiteral("B"), &Widgets::gain_b);
}

/** Two opposite bars that keep the same size while `link` is ticked. */
void ScreenMirrorMonitorPanel::WireLinkedBars(EffectSliderRow* a, EffectSliderRow* b, QCheckBox* link)
{
    const auto follow = [this, link](EffectSliderRow* from, EffectSliderRow* to) {
        connect(from->spinBox(), &QSpinBox::valueChanged, this, [link, to](int value) {
            if(link->isChecked())
            {
                to->spinBox()->setValue(value);
            }
        });
    };
    follow(a, b);
    follow(b, a);
    connect(link, &QCheckBox::toggled, this, [this, a, b](bool on) {
        if(on)
        {
            const int value = std::max(a->spinBox()->value(), b->spinBox()->value());
            a->spinBox()->setValue(value);
            b->spinBox()->setValue(value);
        }
        effect_->OnParameterChanged();
    });
}

/** Every box becomes a tile on one of the card's tabs, in the order people reach for them. */
void ScreenMirrorMonitorPanel::ArrangeTiles()
{
    QGroupBox* const colour_box = new QGroupBox(this);
    QFormLayout* const colour_form = new QFormLayout(colour_box);
    AlignFormCaptions(colour_form);
    MoveFormRowTo(ui->reachForm, ui->falloffCurveRow, colour_form);
    MoveFormRowTo(ui->brightnessForm, ui->brightnessThresholdRow, colour_form);
    MoveFormRowTo(ui->brightnessForm, ui->whiteRolloffRow, colour_form);
    MoveFormRowTo(ui->brightnessForm, ui->vibranceRow, colour_form);
    MoveFormRowTo(ui->brightnessForm, ui->ledTrimHost, colour_form);
    ui->brightnessCaption->setText(tr("Display brightness:"));

    const CaptureZonesWidget* const zones = settings_.widgets.zones;
    const QString screen_tab = tr("Screen");
    struct Tile
    {
        QGroupBox* box;
        QString title;
        QString tab;
    };
    const Tile order[] = {
        {ui->reachGroup,      tr("Reach"),                 QString()},
        {ui->brightnessGroup, tr("Picture"),               QString()},
        {zones->WaveGroup(),  tr("Wave"),                  QString()},
        {colour_box,          tr("Colour fine-tuning"),    QString()},
        {ui->blackBarsGroup,  tr("Black bars"),            screen_tab},
        {zones->ZonesGroup(), tr("Capture zones"),         screen_tab},
        {ui->previewGroup,    tr("Preview & calibration"), screen_tab},
    };
    for(const Tile& tile : order)
    {
        ui->mainLayout->addWidget(tile.box);
        if(PluginCardSection* const section = PluginCardSection::WrapGroupBox(tile.box, tile.title))
        {
            section->setTab(tile.tab);
        }
    }
    ui->captureZonesHost->hide(); /* its boxes live in the tiles now */
}
