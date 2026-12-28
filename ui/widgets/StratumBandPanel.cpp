// SPDX-License-Identifier: GPL-2.0-or-later

#include "StratumBandPanel.h"
#include "EffectSliderPromote.h"
#include "EffectUiRows.h"
#include "PluginSegmented.h"

#include <QComboBox>
#include <QLabel>
#include <QSignalBlocker>
#include <QSlider>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <utility>

static QLabel* MakeHint(const QString& text, QWidget* parent)
{
    QLabel* hint = new QLabel(text, parent);
    hint->setWordWrap(true);
    hint->setForegroundRole(QPalette::PlaceholderText);
    return hint;
}

/* Places in the "Start from" list. */
static constexpr int kOwnSettings = 0;
static constexpr int kExamples = 5;

static EffectStratumBlend::BandTuningPct ExampleTuning(int example)
{
    EffectStratumBlend::BandTuningPct tuning;
    if(example == 2)
    {
        tuning.phase_deg = {{-110, 0, 110}};
    }
    else if(example == 3)
    {
        tuning.motion_kind = {{4, 0, 5}};
        tuning.motion_rate = {{150, 100, 150}};
    }
    else if(example == 4)
    {
        tuning.motion_kind = {{0, 0, 6}};
        tuning.motion_rate = {{100, 100, 200}};
    }
    else if(example == 5)
    {
        tuning.tight = {{250, 100, 40}};
    }
    return tuning;
}

StratumBandPanel::StratumBandPanel(QWidget* parent)
    : QWidget(parent)
{
    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    layout->addWidget(MakeHint(tr("The colours can move in their own way at the floor, in the middle and at the ceiling. "
                                  "They melt into each other in between."), this));
    same_ = new PluginSegmentButton(tr("Same everywhere"), this);
    same_->setToolTip(tr("The effect as it is, at every height"));
    different_ = new PluginSegmentButton(tr("Different by height"), this);
    different_->setToolTip(tr("Set the floor, the middle and the ceiling one by one"));
    layout->addLayout(PluginMakeSegmented({same_, different_}, this));
    PluginSegmentButton* const modes[2] = {same_, different_};
    for(int mode = 0; mode < 2; ++mode)
    {
        connect(modes[mode], &QAbstractButton::clicked, this, [this, mode]() {
            setLayoutMode(mode);
            emit bandParametersChanged();
        });
    }

    rows_ = new QWidget(this);
    layout->addWidget(rows_);
    QVBoxLayout* rows = new QVBoxLayout(rows_);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(6);
    example_ = EffectUiRows::AppendComboRow(rows, tr("Start from:"));
    example_->combo()->setToolTip(tr("Sets all three heights to an example that you can change after"));
    example_->combo()->addItems({tr("My own settings"), tr("All the same"), tr("Layers of colour"),
                                 tr("Ceiling against floor"), tr("Swirling ceiling"), tr("Fine floor, wide ceiling")});
    connect(example_->combo(), &QComboBox::activated, this, &StratumBandPanel::useExample);

    band_buttons_[2] = new PluginSegmentButton(tr("Ceiling"), rows_);
    band_buttons_[1] = new PluginSegmentButton(tr("Middle"), rows_);
    band_buttons_[0] = new PluginSegmentButton(tr("Floor"), rows_);
    rows->addLayout(PluginMakeSegmented({band_buttons_[2], band_buttons_[1], band_buttons_[0]}, this));
    for(int band = 0; band < 3; ++band)
    {
        connect(band_buttons_[band], &QAbstractButton::clicked, this, [this, band]() {
            band_ = band;
            syncWidgetsFromModel();
        });
    }

    movement_ = EffectUiRows::AppendComboRow(rows, tr("Colours:"));
    movement_->combo()->setToolTip(tr("What the colours do at this height"));
    /* Their place in the list is what is saved: SpatialEffect3D::FillOverlayBands. */
    movement_->combo()->addItems({tr("As the effect does"), tr("Change from left to right"), tr("Change from floor to ceiling"),
                                  tr("Change from front to back"), tr("Move on over time"), tr("Move back over time"),
                                  tr("Swirl round the middle")});
    amount_ = EffectUiRows::AppendSliderRow(rows, tr("How much:"), 0, 200, 100, tr("How strong or how fast that is"));
    shift_ = EffectUiRows::AppendSliderRow(rows, tr("Colour shift:"), -180, 180, 0,
                                           tr("Starts this height further along the colours"));
    spread_ = EffectUiRows::AppendSliderRow(rows, tr("Colour spread:"), 25, 300, 100,
                                            tr("Lower: few, wide colours. Higher: many colours close together."));
    speed_ = EffectUiRows::AppendSliderRow(rows, tr("Colour speed:"), 0, 200, 100,
                                           tr("How fast the effect's own colour change runs here. Needs Frequency above 0."));
    amount_->setSuffix(QStringLiteral("%"));
    shift_->setSuffix(QString(QChar(0x00B0)));
    spread_->setSuffix(QStringLiteral("%"));
    speed_->setSuffix(QStringLiteral("%"));
    AlignCaptionLabels({example_->captionLabel(), movement_->captionLabel(), amount_->captionLabel(), shift_->captionLabel(),
                        spread_->captionLabel(), speed_->captionLabel()});

    connect(movement_->combo(), &QComboBox::currentIndexChanged, this, [this](int kind) {
        tuning_.motion_kind[(std::size_t)band_] = kind;
        amount_->setVisible(kind != 0);
        showExample();
        emit bandParametersChanged();
    });
    const std::pair<EffectSliderRow*, std::array<int, 3>*> sliders[] = {{amount_, &tuning_.motion_rate},
                                                                        {shift_, &tuning_.phase_deg},
                                                                        {spread_, &tuning_.tight},
                                                                        {speed_, &tuning_.speed}};
    for(const std::pair<EffectSliderRow*, std::array<int, 3>*>& row : sliders)
    {
        std::array<int, 3>* const values = row.second;
        connect(row.first->slider(), &QSlider::valueChanged, this, [this, values](int value) {
            (*values)[(std::size_t)band_] = value;
            showExample();
            emit bandParametersChanged();
        });
    }
    syncWidgetsFromModel();
}

void StratumBandPanel::useExample(int example)
{
    if(example != kOwnSettings)
    {
        tuning_ = ExampleTuning(example);
        emit bandParametersChanged();
    }
    syncWidgetsFromModel();
}

/* The list says which example is set now, or that it is none of them. */
void StratumBandPanel::showExample()
{
    int example = kExamples;
    while(example != kOwnSettings && !(ExampleTuning(example) == tuning_))
    {
        --example;
    }
    const QSignalBlocker block(example_->combo());
    example_->combo()->setCurrentIndex(example);
}

void StratumBandPanel::setLayoutMode(int m)
{
    layout_mode_ = std::clamp(m, 0, 1);
    syncWidgetsFromModel();
}

void StratumBandPanel::setTuning(const EffectStratumBlend::BandTuningPct& t)
{
    tuning_ = t;
    syncWidgetsFromModel();
}

void StratumBandPanel::syncWidgetsFromModel()
{
    same_->setChecked(layout_mode_ == 0);
    different_->setChecked(layout_mode_ == 1);
    rows_->setVisible(layout_mode_ == 1);
    band_buttons_[band_]->setChecked(true);
    const std::size_t band = (std::size_t)band_;
    {
        const QSignalBlocker block_movement(movement_->combo());
        movement_->combo()->setCurrentIndex(std::clamp(tuning_.motion_kind[band], 0, 6));
    }
    showExample();
    amount_->setVisible(tuning_.motion_kind[band] != 0);
    SyncEffectSliderValue(amount_->slider(), tuning_.motion_rate[band]);
    SyncEffectSliderValue(shift_->slider(), tuning_.phase_deg[band]);
    SyncEffectSliderValue(spread_->slider(), tuning_.tight[band]);
    SyncEffectSliderValue(speed_->slider(), tuning_.speed[band]);
}
