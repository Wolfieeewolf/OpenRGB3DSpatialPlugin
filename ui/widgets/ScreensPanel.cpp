// SPDX-License-Identifier: GPL-2.0-or-later

#include "ScreensPanel.h"
#include "CaptureZonesWidget.h"
#include "DisplayPlane3D.h"
#include "DisplayPlaneCaptureCombo.h"
#include "DisplayPlaneCaptureUi.h"
#include "DisplayPlaneManager.h"
#include "EffectDoubleSliderRow.h"
#include "EffectSliderPromote.h"
#include "EffectSliderRow.h"
#include "PluginCardSection.h"
#include "PluginUiUtils.h"
#include "ui_ScreensPanel.h"

#include <QAction>
#include <QDoubleSpinBox>
#include <QMenu>
#include <QSignalBlocker>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <memory>

ScreensPanel::ScreensPanel(Screens& screens, QWidget* parent)
    : QWidget(parent)
    , ui(new Ui::ScreensPanel)
    , screens_(screens)
{
    ui->setupUi(this);
    PluginUiApplyItalicSecondaryLabel(ui->noDisplaysLabel);
    PluginUiApplyItalicSecondaryLabel(ui->displayStatusLabel);
    for(QFormLayout* form : {ui->displayForm, ui->blackBarsForm, ui->previewForm, ui->captureForm})
    {
        AlignFormCaptions(form);
    }
    for(QComboBox* combo : {ui->displayCombo, ui->sourceCombo, ui->backendCombo})
    {
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(8);
        combo->setSizePolicy(QSizePolicy::Expanding, combo->sizePolicy().verticalPolicy());
    }

    ui->displayCombo->setToolTip(tr("Which display the settings here and under Screen are for."));
    ui->sourceCombo->setToolTip(DisplayPlaneCaptureUi::ComboToolTip());
    ui->sourceRefreshButton->setToolTip(DisplayPlaneCaptureUi::RefreshToolTip());
    ui->addButton->setMenu(new QMenu(ui->addButton));
    connect(ui->displayCombo, &QComboBox::currentIndexChanged, this, &ScreensPanel::ShowDisplay);
    connect(ui->sourceCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if(DisplayPlane3D* const plane = Screens::PlaneNamed(ShownName()))
        {
            ApplyCaptureComboToPlane(plane, ui->sourceCombo);
            DisplayPlaneManager::instance()->NotifyEdited();
            ShowDisplay();
        }
    });
    connect(ui->sourceRefreshButton, &QPushButton::clicked, this, [this]() {
        const DisplayPlane3D* const plane = Screens::PlaneNamed(ShownName());
        FillDisplayPlaneCaptureCombo(ui->sourceCombo, plane ? plane->GetCaptureSourceId() : std::string());
    });
    connect(ui->removeButton, &QPushButton::clicked, this, [this]() {
        screens_.displays.erase(ShownName());
        Refresh();
        emit edited();
    });

    WireSlider(ui->reachRow, &Screens::Display::reach, 100.0f, 0, 100,
               tr("How far the light of this display goes. At 100 it gets to the farthest corner."));
    WireSlider(ui->brightnessRow, &Screens::Display::brightness, 100.0f, 0, 100, tr("How bright this display lights the room."));
    ui->waveRow->configure(0.0, 10.0, 0.0, 1, 0.1,
                           tr("What happens on the screen rolls out into the room like a wave. This is how many seconds it "
                              "takes from the middle of the screen to the farthest light. 0 is everywhere at once."));
    ui->waveRow->setSuffix(QStringLiteral(" s"));
    connect(ui->waveRow->spinBox(), &QDoubleSpinBox::valueChanged, this, [this](double now) {
        if(Screens::Display* const display = showing_ ? nullptr : Shown())
        {
            display->wave_sec = (float)now;
            Edited();
        }
    });
    WireSlider(ui->blackBarTopRow, &Screens::Display::bar_top, 1.0f, 0, 49, tr("What to cut off at the top."));
    WireSlider(ui->blackBarBottomRow, &Screens::Display::bar_bottom, 1.0f, 0, 49, tr("What to cut off at the bottom."));
    WireSlider(ui->blackBarLeftRow, &Screens::Display::bar_left, 1.0f, 0, 49, tr("What to cut off on the left."));
    WireSlider(ui->blackBarRightRow, &Screens::Display::bar_right, 1.0f, 0, 49, tr("What to cut off on the right."));
    WireCheck(ui->enabledCheck, &Screens::Display::enabled, ui->enabledCheck->toolTip());
    WireCheck(ui->blackBarLinkVerticalCheck, &Screens::Display::link_vertical, ui->blackBarLinkVerticalCheck->toolTip());
    WireCheck(ui->blackBarLinkHorizontalCheck, &Screens::Display::link_horizontal, ui->blackBarLinkHorizontalCheck->toolTip());
    WireCheck(ui->testPictureCheck, &Screens::Display::test_picture,
              tr("Red, green, blue and yellow corners in place of the screen, to see which light shows what."));
    WireCheck(ui->screenPreviewCheck, &Screens::Display::preview,
              tr("The display in the 3D view shows what is captured. Off is lighter on the computer."));
    WireLinkedBars(ui->blackBarTopRow, ui->blackBarBottomRow, ui->blackBarLinkVerticalCheck);
    WireLinkedBars(ui->blackBarLeftRow, ui->blackBarRightRow, ui->blackBarLinkHorizontalCheck);

    zones_ = new CaptureZonesWidget(ui->previewHost);
    QVBoxLayout* const zones_layout = new QVBoxLayout(ui->previewHost);
    zones_layout->setContentsMargins(0, 0, 0, 0);
    zones_layout->addWidget(zones_);
    ui->addZoneButton->setAccessibleName(tr("Add capture zone"));
    ui->removeZoneButton->setAccessibleName(tr("Remove selected capture zone"));
    connect(ui->addZoneButton, &QPushButton::clicked, zones_, &CaptureZonesWidget::AddZone);
    connect(ui->removeZoneButton, &QPushButton::clicked, zones_, &CaptureZonesWidget::RemoveZone);
    connect(zones_, &CaptureZonesWidget::edited, this, &ScreensPanel::Edited);

    ui->backendCombo->addItems({tr("Auto (recommended)"), tr("DXGI only"), tr("GDI only")});
    ui->backendCombo->setToolTip(tr(
        "How Windows hands over the picture, for every display; it looks the same either way. DXGI is the fast way. "
        "Auto uses it and changes to GDI when Windows refuses it, as on an HDR display."));
    connect(ui->backendCombo, &QComboBox::currentIndexChanged, this, [this](int index) {
        if(!showing_)
        {
            screens_.capture_way = index;
            emit edited();
        }
    });

    ArrangeTiles();

    /* Captures start, stop and change size on their own. */
    QTimer* const status_timer = new QTimer(this);
    connect(status_timer, &QTimer::timeout, this, &ScreensPanel::ShowStatus);
    status_timer->start(500);
    Refresh();
}

ScreensPanel::~ScreensPanel()
{
    delete ui;
}

void ScreensPanel::ArrangeTiles()
{
    PluginCardSection* const display = PluginCardSection::WrapGroupBox(ui->displayGroup, tr("Display"));
    display->setOnEveryTab(true);
    display->addHelp(DisplayPlaneCaptureUi::ScreenMirrorAssignHint());
    const QString tab = tr("Screen");
    PluginCardSection::WrapGroupBox(ui->blackBarsGroup, tr("Black bars"))->setTab(tab);
    PluginCardSection::WrapGroupBox(ui->zonesGroup, tr("Capture zones"))->setTab(tab);
    PluginCardSection::WrapGroupBox(ui->previewGroup, tr("Preview"))->setTab(tab);
    PluginCardSection* const capture = PluginCardSection::WrapGroupBox(ui->captureGroup, tr("Capture"));
    capture->setTab(tab);
#ifndef _WIN32
    capture->setVisible(false);
#endif
}

void ScreensPanel::Edited()
{
    if(showing_)
    {
        return;
    }
    ShowDisplay();
    emit edited();
}

void ScreensPanel::WireSlider(EffectSliderRow* row, float Screens::Display::* value, float scale, int low, int high,
                              const QString& tip)
{
    row->configure(low, high, low, tip);
    row->setSuffix(QStringLiteral("%"));
    sliders_.push_back({row, value, scale});
    connect(row->spinBox(), &QSpinBox::valueChanged, this, [this, value, scale](int now) {
        if(Screens::Display* const display = showing_ ? nullptr : Shown())
        {
            display->*value = (float)now / scale;
            Edited();
        }
    });
}

void ScreensPanel::WireCheck(QCheckBox* box, bool Screens::Display::* value, const QString& tip)
{
    box->setToolTip(tip);
    checks_.push_back({box, value});
    connect(box, &QCheckBox::toggled, this, [this, value](bool on) {
        if(Screens::Display* const display = showing_ ? nullptr : Shown())
        {
            display->*value = on;
            Edited();
        }
    });
}

/** Two opposite bars that keep the same size while `link` is ticked. */
void ScreensPanel::WireLinkedBars(EffectSliderRow* a, EffectSliderRow* b, QCheckBox* link)
{
    const auto follow = [this, link](EffectSliderRow* from, EffectSliderRow* to) {
        connect(from->spinBox(), &QSpinBox::valueChanged, this, [this, link, to](int value) {
            if(link->isChecked() && !showing_)
            {
                to->spinBox()->setValue(value);
            }
        });
    };
    follow(a, b);
    follow(b, a);
    connect(link, &QCheckBox::toggled, this, [this, a, b](bool on) {
        if(on && !showing_)
        {
            const int value = std::max(a->spinBox()->value(), b->spinBox()->value());
            a->spinBox()->setValue(value);
            b->spinBox()->setValue(value);
        }
    });
}

std::string ScreensPanel::ShownName() const
{
    return ui->displayCombo->currentData().toString().toStdString();
}

Screens::Display* ScreensPanel::Shown() const
{
    const std::map<std::string, Screens::Display>::iterator it = screens_.displays.find(ShownName());
    return it == screens_.displays.end() ? nullptr : &it->second;
}

void ScreensPanel::Refresh()
{
    screens_.EnsureOne();
    {
        /* The displays added that the room has. */
        const QSignalBlocker blocker(ui->displayCombo);
        const QVariant shown = ui->displayCombo->currentData();
        ui->displayCombo->clear();
        for(const DisplayPlane3D* plane : DisplayPlaneManager::instance()->GetDisplayPlanes())
        {
            if(plane && screens_.displays.count(plane->GetName()) != 0)
            {
                const QString name = QString::fromStdString(plane->GetName());
                ui->displayCombo->addItem(name, name);
            }
        }
        ui->displayCombo->setCurrentIndex(std::max(ui->displayCombo->findData(shown), ui->displayCombo->count() > 0 ? 0 : -1));
    }

    FillAddMenu();
    const bool any_to_add = !ui->addButton->menu()->isEmpty();
    const bool full = ui->displayCombo->count() >= GpuField::kMaxScreens;
    ui->addButton->setEnabled(any_to_add && !full);
    ui->addButton->setToolTip(full         ? tr("Four displays are the most one effect can show.")
                              : any_to_add ? tr("Let another display light the room too.")
                                           : tr("Every display plane in the room is here already."));
    const bool can_remove = ui->displayCombo->count() > 1;
    ui->removeButton->setEnabled(can_remove);
    ui->removeButton->setToolTip(can_remove
        ? tr("Take this display and its settings out of the effect. The display plane stays in the room.")
        : tr("The effect needs one display. Untick Enabled to switch it off."));
    const bool any_display = ui->displayCombo->count() > 0;
    ui->noDisplaysLabel->setVisible(!any_display);
    for(QWidget* box : {ui->displayGroup, ui->blackBarsGroup, ui->zonesGroup, ui->previewGroup})
    {
        box->setEnabled(any_display);
    }
    ShowDisplay();
}

/** The displays of the room that aren't in the effect. */
void ScreensPanel::FillAddMenu()
{
    QMenu* const menu = ui->addButton->menu();
    menu->clear();
    for(const DisplayPlane3D* plane : DisplayPlaneManager::instance()->GetDisplayPlanes())
    {
        if(!plane || screens_.displays.count(plane->GetName()) != 0)
        {
            continue;
        }
        const QString name = QString::fromStdString(plane->GetName());
        connect(menu->addAction(name), &QAction::triggered, this, [this, name]() {
            screens_.displays.emplace(name.toStdString(), Screens::Display());
            Refresh();
            ui->displayCombo->setCurrentIndex(ui->displayCombo->findData(name));
            emit edited();
        }, Qt::QueuedConnection); /* adding fills this menu again */
    }
}

/** The settings of the display picked. */
void ScreensPanel::ShowDisplay()
{
    showing_ = true;
    Screens::Display* const display = Shown();
    const DisplayPlane3D* const plane = Screens::PlaneNamed(ShownName());
    ui->backendCombo->setCurrentIndex(screens_.capture_way);
    zones_->SetDisplay(display, ShownName());
    if(display && plane)
    {
        for(const SliderOf& slider : sliders_)
        {
            slider.row->syncSliderValue((int)std::lround(display->*slider.value * slider.scale));
        }
        ui->waveRow->syncSpinValue(display->wave_sec);
        for(const CheckOf& check : checks_)
        {
            check.box->setChecked(display->*check.value);
        }
        if(ui->sourceCombo->count() == 0 || CaptureComboSourceId(ui->sourceCombo) != plane->GetCaptureSourceId())
        {
            FillDisplayPlaneCaptureCombo(ui->sourceCombo, plane->GetCaptureSourceId());
        }
        ui->reachRow->setEnabled(display->enabled);
        ui->brightnessRow->setEnabled(display->enabled);
        ui->waveRow->setEnabled(display->enabled);
        ui->addZoneButton->setEnabled(zones_->CanAddZone());
        ui->removeZoneButton->setEnabled(zones_->CanRemoveZone());
    }
    showing_ = false;
    ShowStatus();
}

/** What the capture of the display picked is really doing. */
void ScreensPanel::ShowStatus()
{
    const Screens::Display* const display = Shown();
    const DisplayPlane3D* const plane = Screens::PlaneNamed(ShownName());
    if(!display || !plane)
    {
        ui->displayStatusLabel->clear();
        return;
    }
    const std::string source_id = plane->GetCaptureSourceId();
    QString text;
    if(!display->enabled)
    {
        text = tr("Off: this display lights nothing.");
    }
    else if(display->test_picture)
    {
        text = tr("Shows the test picture.");
    }
    else if(source_id.empty())
    {
        text = tr("Pick which screen it shows.");
    }
    else if(!ScreenCaptureManager::Instance().IsCaptureSessionActive())
    {
        text = tr("Captures when the effect plays.");
    }
    else if(const std::shared_ptr<CapturedFrame> frame = ScreenCaptureManager::Instance().GetLatestFrame(source_id))
    {
        text = *frame->way ? tr("Capturing with %1").arg(QString::fromLatin1(frame->way)) : tr("Capturing");
    }
    else if(screens_.capture_way == 1)
    {
        text = tr("No picture with DXGI. Try Auto or GDI under Screen.");
    }
    else
    {
        text = tr("No picture of this screen yet.");
    }
    ui->displayStatusLabel->setText(text);
}
