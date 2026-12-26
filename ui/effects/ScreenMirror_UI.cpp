// SPDX-License-Identifier: GPL-2.0-or-later

#include "ScreenMirror_Internal.h"
#include "CaptureZonesWidget.h"
#include "DisplayPlaneCaptureCombo.h"
#include "DisplayPlaneCaptureUi.h"
#include "EffectSliderPromote.h"
#include "PluginUiUtils.h"
#include "ScreenCaptureSize.h"
#include "ScreenMirrorMonitorPanel.h"
#include "ui_ScreenMirrorPanel.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QStackedWidget>
#include <QString>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <map>
#include <memory>
#include <string>

void ScreenMirror::SetupCustomUI(QWidget* parent)
{
    for(std::pair<const std::string, MonitorSettings>& monitor : monitor_settings)
    {
        monitor.second.widgets = MonitorSettings::Widgets();
    }

    QWidget* const container = new QWidget();
    Ui::ScreenMirrorPanel ui;
    ui.setupUi(container);
    no_displays_label     = ui.noDisplaysLabel;
    display_combo         = ui.displayCombo;
    source_combo          = ui.sourceCombo;
    display_enabled_check = ui.enabledCheck;
    add_display_button    = ui.addButton;
    remove_display_button = ui.removeButton;
    display_status_label  = ui.displayStatusLabel;
    display_stack         = ui.displayStack;
    capture_quality_combo = ui.qualityCombo;
    capture_backend_combo = ui.backendCombo;

    PluginUiApplyItalicSecondaryLabel(no_displays_label);
    PluginUiApplyItalicSecondaryLabel(display_status_label);

    display_combo->setToolTip(tr("Which display the settings below are for."));
    source_combo->setToolTip(DisplayPlaneCaptureUi::ComboToolTip());
    ui.sourceRefreshButton->setToolTip(DisplayPlaneCaptureUi::RefreshToolTip());
    for(QComboBox* combo : {ui.displayCombo, ui.sourceCombo, ui.qualityCombo, ui.backendCombo})
    {
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(8);
        combo->setSizePolicy(QSizePolicy::Expanding, combo->sizePolicy().verticalPolicy());
    }
    add_display_button->setMenu(new QMenu(add_display_button));
    connect(display_combo, &QComboBox::currentIndexChanged, this, &ScreenMirror::ShowDisplay);
    connect(source_combo, &QComboBox::currentIndexChanged, this, [this](int) {
        if(DisplayPlane3D* const plane = FindDisplayPlaneByName(ShownDisplay()))
        {
            ApplyCaptureComboToPlane(plane, source_combo);
            DisplayPlaneManager::instance()->NotifyEdited();
            RefreshMonitorStatus();
        }
    });
    connect(ui.sourceRefreshButton, &QPushButton::clicked, this, [this]() {
        const DisplayPlane3D* const plane = FindDisplayPlaneByName(ShownDisplay());
        FillDisplayPlaneCaptureCombo(source_combo, plane ? plane->GetCaptureSourceId() : std::string());
    });
    connect(display_enabled_check, &QCheckBox::toggled, this, [this](bool on) {
        const std::map<std::string, MonitorSettings>::iterator it = monitor_settings.find(ShownDisplay());
        if(it != monitor_settings.end())
        {
            it->second.enabled = on;
            ShowDisplay();
            OnParameterChanged();
        }
    });
    connect(remove_display_button, &QPushButton::clicked, this, [this]() {
        RemoveDisplay(ShownDisplay());
        RefreshMonitorStatus();
        OnParameterChanged();
    });
    connect(display_stack, &QStackedWidget::currentChanged, display_stack,
            [stack = ui.displayStack]() { PluginUiHideOtherPages(stack); });

    capture_quality_combo->addItem(tr("Low (320\u00d7180)"));
    capture_quality_combo->addItem(tr("Medium (480\u00d7270)"));
    capture_quality_combo->addItem(tr("High (640\u00d7360)"));
    capture_quality_combo->addItem(tr("Ultra (960\u00d7540)"));
    capture_quality_combo->addItem(tr("Maximum (1280\u00d7720)"));
    capture_quality_combo->addItem(tr("1080p (1920\u00d71080)"));
    capture_quality_combo->setCurrentIndex(capture_quality);
    capture_quality_combo->setToolTip(tr(
        "Size of the captured picture, for every display (never bigger than the display itself). Each light shows "
        "one dot of it: a small picture has calmer colours and is lighter on the computer, a big one follows "
        "small details."));
    connect(capture_quality_combo, &QComboBox::currentIndexChanged, this, [this](int index) {
        capture_quality = index;
        OnParameterChanged();
    });

    capture_backend_combo->addItem(tr("Auto (recommended)"));
    capture_backend_combo->addItem(tr("DXGI only"));
    capture_backend_combo->addItem(tr("GDI only"));
    capture_backend_combo->setCurrentIndex(capture_backend_mode);
    capture_backend_combo->setToolTip(tr(
        "How Windows hands over the picture, for every display; it looks the same either way. DXGI is the fast way. "
        "Auto uses it and changes to GDI when Windows refuses it, as on an HDR display."));
    connect(capture_backend_combo, &QComboBox::currentIndexChanged, this, [this](int index) {
        capture_backend_mode = index;
        OnParameterChanged();
    });
#ifndef _WIN32
    ui.captureForm->setRowVisible(ui.backendCombo, false);
#endif

    display_tile = PluginCardSection::WrapGroupBox(ui.displayGroup, tr("Display"));
    display_tile->setOnEveryTab(true);
    display_tile->addHelp(DisplayPlaneCaptureUi::ScreenMirrorAssignHint());
    PluginCardSection::WrapGroupBox(ui.captureGroup, tr("Capture"))->setTab(tr("Screen"));

    /* Captures start, stop and change size on their own. */
    QTimer* const status_timer = new QTimer(display_status_label);
    connect(status_timer, &QTimer::timeout, this, &ScreenMirror::UpdateStatusText);
    status_timer->start(500);

    RefreshMonitorStatus();

    AddWidgetToParent(container, parent);
}

/** The display the page is about; empty without one. */
std::string ScreenMirror::ShownDisplay() const
{
    return display_combo ? display_combo->currentData().toString().toStdString() : std::string();
}

/** The tiles and the basics of the display picked. */
void ScreenMirror::ShowDisplay()
{
    const std::string plane_name = ShownDisplay();
    const std::map<std::string, MonitorSettings>::iterator it = monitor_settings.find(plane_name);
    const DisplayPlane3D* const plane = FindDisplayPlaneByName(plane_name);
    if(!plane || it == monitor_settings.end() || !it->second.widgets.page)
    {
        return;
    }
    display_stack->setCurrentWidget(it->second.widgets.page);
    it->second.widgets.page->setEnabled(it->second.enabled);
    {
        const QSignalBlocker blocker(display_enabled_check);
        display_enabled_check->setChecked(it->second.enabled);
    }
    if(source_combo->count() == 0 || CaptureComboSourceId(source_combo) != plane->GetCaptureSourceId())
    {
        FillDisplayPlaneCaptureCombo(source_combo, plane->GetCaptureSourceId());
    }
    UpdateStatusText();
}

/** Up-to-date names and buttons, and no pages of displays that are gone. */
void ScreenMirror::SyncDisplayPicker()
{
    {
        const QSignalBlocker blocker(display_combo);
        for(int i = display_combo->count() - 1; i >= 0; --i)
        {
            const std::string plane_name = display_combo->itemData(i).toString().toStdString();
            const std::map<std::string, MonitorSettings>::iterator settings_it = monitor_settings.find(plane_name);
            if(settings_it != monitor_settings.end() && FindDisplayPlaneByName(plane_name))
            {
                continue;
            }
            if(settings_it != monitor_settings.end())
            {
                RemoveDisplayPage(settings_it->second);
            }
            display_combo->removeItem(i);
        }
    }

    FillAddDisplayMenu();
    const bool any_to_add = !add_display_button->menu()->isEmpty();
    add_display_button->setEnabled(any_to_add);
    add_display_button->setToolTip(any_to_add
        ? tr("Let another display light the room too.")
        : tr("Every display plane in the room is here already."));
    const bool can_remove = display_combo->count() > 1;
    remove_display_button->setEnabled(can_remove);
    remove_display_button->setToolTip(can_remove
        ? tr("Take this display and its settings out of the effect. The display plane stays in the room.")
        : tr("The effect needs one display. Untick Enabled to switch it off."));

    const bool any_display = display_combo->count() > 0;
    no_displays_label->setVisible(!any_display);
    display_tile->setVisible(any_display);
    ShowDisplay();
}

/** The displays of the room that aren't in the effect. */
void ScreenMirror::FillAddDisplayMenu()
{
    QMenu* const menu = add_display_button->menu();
    menu->clear();
    for(const DisplayPlane3D* plane : DisplayPlaneManager::instance()->GetDisplayPlanes())
    {
        if(plane && monitor_settings.count(plane->GetName()) == 0)
        {
            const std::string plane_name = plane->GetName();
            connect(menu->addAction(QString::fromStdString(plane_name)), &QAction::triggered, this,
                    [this, plane_name]() { AddDisplay(plane_name); },
                    Qt::QueuedConnection); /* adding fills this menu again */
        }
    }
}

void ScreenMirror::AddDisplay(const std::string& plane_name)
{
    monitor_settings.emplace(plane_name, MonitorSettings());
    RefreshMonitorStatus();
    display_combo->setCurrentIndex(display_combo->findData(QString::fromStdString(plane_name)));
    OnParameterChanged();
}

/** Its settings go, and its page if there is one. */
void ScreenMirror::RemoveDisplay(const std::string& plane_name)
{
    const std::map<std::string, MonitorSettings>::iterator it = monitor_settings.find(plane_name);
    if(it == monitor_settings.end())
    {
        return;
    }
    if(display_combo)
    {
        const QSignalBlocker blocker(display_combo);
        display_combo->removeItem(display_combo->findData(QString::fromStdString(plane_name)));
    }
    RemoveDisplayPage(it->second);
    const MonitorSettings* const settings = &it->second;
    sample_tick_.erase(std::remove_if(sample_tick_.begin(), sample_tick_.end(),
                                      [settings](const SampleMonitor& monitor) { return monitor.settings == settings; }),
                       sample_tick_.end());
    monitor_settings.erase(it);
}

void ScreenMirror::RemoveDisplayPage(MonitorSettings& settings)
{
    QWidget* const page = settings.widgets.page;
    settings.widgets = MonitorSettings::Widgets();
    if(page)
    {
        delete page; /* now, not later: it works on `settings` */
        emit DisplaysChanged();
    }
}

/** After the display planes changed: a page for each one added, with the controls that have something to work on. */
void ScreenMirror::RefreshMonitorStatus()
{
    if(!display_stack)
    {
        return;
    }

    EnsureOneDisplay();
    for(DisplayPlane3D* plane : DisplayPlaneManager::instance()->GetDisplayPlanes())
    {
        const std::map<std::string, MonitorSettings>::iterator settings_it =
            plane ? monitor_settings.find(plane->GetName()) : monitor_settings.end();
        if(settings_it == monitor_settings.end())
        {
            continue;
        }
        MonitorSettings::Widgets& w = settings_it->second.widgets;
        if(!w.page)
        {
            w.page = new QWidget();
            QVBoxLayout* const page_layout = new QVBoxLayout(w.page);
            page_layout->setContentsMargins(0, 0, 0, 0);
            page_layout->addWidget(new ScreenMirrorMonitorPanel(this, settings_it->second, *plane, w.page));
            display_stack->addWidget(w.page);
            PluginUiHideOtherPages(display_stack);
            const QString name = QString::fromStdString(plane->GetName());
            display_combo->addItem(name, name);
            emit DisplaysChanged();
        }

        const bool has_capture_source = !plane->GetCaptureSourceId().empty();
        for(const SliderSetting& s : kSliderSettings)
        {
            SetEffectSliderEnabled(w.*s.slider, has_capture_source);
        }
        SetEffectDoubleSpinEnabled(w.wave_time_to_edge, has_capture_source);
        w.scale_invert->setEnabled(has_capture_source);
        w.black_bar_link_vertical->setEnabled(has_capture_source);
        w.black_bar_link_horizontal->setEnabled(has_capture_source);
        w.screen_preview->setEnabled(has_capture_source);
        w.zones->setEnabled(has_capture_source);
        w.zones->Refresh();
    }
    SyncDisplayPicker();
}

/** What the capture of the display picked is really doing. */
void ScreenMirror::UpdateStatusText()
{
    const std::string plane_name = ShownDisplay();
    const std::map<std::string, MonitorSettings>::const_iterator it = monitor_settings.find(plane_name);
    const DisplayPlane3D* const plane = FindDisplayPlaneByName(plane_name);
    if(!display_status_label || !plane || it == monitor_settings.end())
    {
        return;
    }
    const std::string source_id = plane->GetCaptureSourceId();
    QString text;
    if(!it->second.enabled)
    {
        text = tr("Off: this display lights nothing.");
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
        text = tr("Capturing at %1\u00d7%2").arg(frame->width).arg(frame->height);
        if(*frame->way)
        {
            text += tr(" with %1").arg(QString::fromLatin1(frame->way));
        }
    }
    else if(capture_backend_mode == 1)
    {
        text = tr("No picture with DXGI. Try Auto or GDI under Screen.");
    }
    else
    {
        text = tr("No picture of this screen yet.");
    }
    display_status_label->setText(text);
}
