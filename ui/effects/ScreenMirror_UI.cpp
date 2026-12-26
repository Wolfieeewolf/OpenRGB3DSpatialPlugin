// SPDX-License-Identifier: GPL-2.0-or-later

#include "ScreenMirror_Internal.h"
#include "CaptureZonesWidget.h"
#include "DisplayPlaneCaptureCombo.h"
#include "DisplayPlaneCaptureUi.h"
#include "EffectSliderPromote.h"
#include "PluginUiUtils.h"
#include "ScreenCaptureSize.h"
#include "ScreenMirrorMonitorPanel.h"
#include "ui_ScreenMirrorCapturePanel.h"
#include "ui_ScreenMirrorEffectShell.h"

#include <QComboBox>
#include <QFont>
#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QSignalBlocker>
#include <QSlider>
#include <QStackedWidget>
#include <QString>
#include <QVBoxLayout>

#include <memory>
#include <string>
#include <utility>

void ScreenMirror::SetupCustomUI(QWidget* parent)
{
    for(std::pair<const std::string, MonitorSettings>& monitor : monitor_settings)
    {
        monitor.second.widgets = MonitorSettings::Widgets();
    }
    monitor_stack = nullptr;

    QWidget* container = new QWidget();
    Ui::ScreenMirrorEffectShell shell_ui;
    shell_ui.setupUi(container);

    QWidget* capture_panel = new QWidget(shell_ui.capturePanelHost);
    Ui::ScreenMirrorCapturePanel capture_ui;
    capture_ui.setupUi(capture_panel);
    /* Card sections instead of titled boxes (Documentation/UI-Cards.md). */
    PluginCardSection::WrapGroupBox(capture_ui.statusGroup, tr("Status"))->setTab(tr("Screen"));
    PluginCardSection::WrapGroupBox(capture_ui.captureGroup, tr("Capture"))->setTab(tr("Screen"));
    capture_ui.statusInfoLabel->setText(DisplayPlaneCaptureUi::ScreenMirrorAssignHint());
    PluginUiApplyItalicSecondaryLabel(capture_ui.statusInfoLabel);
    monitor_status_label = capture_ui.monitorStatusLabel;
    {
        QFont sf = monitor_status_label->font();
        sf.setBold(true);
        sf.setPointSizeF(sf.pointSizeF() * 1.15);
        monitor_status_label->setFont(sf);
    }

    capture_quality_combo = capture_ui.captureQualityCombo;
    capture_quality_combo->addItem("Native (match display)", QVariant(kScreenMirrorQualityNative));
    capture_quality_combo->addItem("Low (320×180)", QVariant(0));
    capture_quality_combo->addItem("Medium (480×270)", QVariant(1));
    capture_quality_combo->addItem("High (640×360)", QVariant(2));
    capture_quality_combo->addItem("Ultra (960×540)", QVariant(3));
    capture_quality_combo->addItem("Maximum (1280×720)", QVariant(4));
    capture_quality_combo->addItem("1080p (1920×1080)", QVariant(5));
    capture_quality_combo->addItem("1440p (2560×1440)", QVariant(6));
    capture_quality_combo->addItem("4K (3840×2160)", QVariant(7));
    capture_quality_combo->setToolTip(tr(
        "Size of the captured picture (never bigger than the display itself). Lights look the same from Low "
        "upwards in most rooms; smaller is lighter on the computer. Native = the display's full size."));
    SelectCaptureQualityCombo(capture_quality);
    {
        int w = 0;
        int h = 0;
        ScreenMirrorQualityToSize(capture_quality, w, h);
        ScreenCaptureManager::Instance().SetDownscaleResolution(w, h);
    }

    capture_backend_combo = capture_ui.captureBackendCombo;
    capture_backend_combo->addItem("Auto (recommended)", QVariant(0));
    capture_backend_combo->addItem("DXGI only", QVariant(1));
    capture_backend_combo->addItem("GDI only", QVariant(2));
    capture_backend_combo->setCurrentIndex(capture_backend_mode);
    capture_backend_combo->setToolTip(tr(
        "Windows only; the picture is the same either way. DXGI is the fast way. Auto uses it and changes to GDI "
        "when Windows refuses it, as on an HDR display."));

    QVBoxLayout* capture_host_layout = new QVBoxLayout(shell_ui.capturePanelHost);
    capture_host_layout->setContentsMargins(0, 0, 0, 0);
    capture_host_layout->addWidget(capture_panel);

    AlignHBoxRowCaptions({capture_ui.qualityRow, capture_ui.backendRow}, 110);

    ScreenCaptureManager::Instance().SetWindowsCaptureBackendMode(capture_backend_mode);
    connect(capture_backend_combo, &QComboBox::currentIndexChanged, this, [this](int index) {
        capture_backend_mode = index;
        ScreenCaptureManager::Instance().SetWindowsCaptureBackendMode(capture_backend_mode);
        OnParameterChanged();
    });
    connect(capture_quality_combo, &QComboBox::currentIndexChanged, this, [this](int) {
        capture_quality = capture_quality_combo->currentData().toInt();
        int w = 0;
        int h = 0;
        ScreenMirrorQualityToSize(capture_quality, w, h);
        ScreenCaptureManager::Instance().SetDownscaleResolution(w, h);
        OnParameterChanged();
    });

    /* No tile of its own: the display picker sits above the per-display tiles, which go on the
       Look and Screen tabs. */
    PluginCardSection::WrapGroupBox(shell_ui.monitorsGroup, tr("Displays"))->setFlat(true);
    monitors_layout = shell_ui.monitorsLayout;

    no_planes_label = new QLabel(tr("No display planes in the room yet. Add one first."));
    no_planes_label->setWordWrap(true);
    PluginUiApplyItalicSecondaryLabel(no_planes_label);
    monitors_layout->addWidget(no_planes_label);

    RefreshMonitorStatus();

    AddWidgetToParent(container, parent);
}

void ScreenMirror::EnsureMonitorPicker()
{
    if(!monitors_layout || monitor_stack)
    {
        return;
    }

    QWidget* picker_row = new QWidget();
    QHBoxLayout* picker_layout = new QHBoxLayout(picker_row);
    picker_layout->setContentsMargins(0, 0, 0, 4);
    picker_layout->setSpacing(8);
    QLabel* picker_label = new QLabel(QStringLiteral("Display:"));
    monitor_select_combo = new QComboBox();
    monitor_select_combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    monitor_select_combo->setToolTip(
        QStringLiteral("Choose which display plane's settings to edit. Only that display's controls are shown."));
    picker_layout->addWidget(picker_label);
    picker_layout->addWidget(monitor_select_combo, 1);

    monitor_stack = new QStackedWidget();
    monitors_layout->addWidget(picker_row);
    monitors_layout->addWidget(monitor_stack);

    connect(monitor_select_combo, &QComboBox::currentIndexChanged, this, [this](int index) {
        if(index < 0)
        {
            return;
        }
        ShowMonitorSettingsPage(monitor_select_combo->itemData(index).toString().toStdString());
    });
}

void ScreenMirror::ShowMonitorSettingsPage(const std::string& plane_name)
{
    if(!monitor_stack || plane_name.empty())
    {
        return;
    }
    std::map<std::string, MonitorSettings>::iterator it = monitor_settings.find(plane_name);
    if(it == monitor_settings.end() || !it->second.widgets.group_box)
    {
        return;
    }
    const int page = monitor_stack->indexOf(it->second.widgets.group_box);
    if(page >= 0)
    {
        monitor_stack->setCurrentIndex(page);
    }
}

/** What the picker calls a display. */
static QString PickerLabel(const DisplayPlane3D& plane)
{
    const QString name = QString::fromStdString(plane.GetName());
    return plane.GetCaptureSourceId().empty() ? name + QStringLiteral(" (No Capture Source)") : name;
}

/** Up-to-date names, and no pages of displays that are gone. */
void ScreenMirror::SyncMonitorPicker()
{
    if(!monitor_select_combo || !monitor_stack)
    {
        return;
    }
    for(int i = monitor_select_combo->count() - 1; i >= 0; --i)
    {
        const std::string plane_name = monitor_select_combo->itemData(i).toString().toStdString();
        const DisplayPlane3D* const plane = FindDisplayPlaneByName(plane_name);
        if(plane)
        {
            monitor_select_combo->setItemText(i, PickerLabel(*plane));
            continue;
        }
        MonitorSettings::Widgets& widgets = monitor_settings[plane_name].widgets;
        if(widgets.group_box)
        {
            monitor_stack->removeWidget(widgets.group_box);
            widgets.group_box->deleteLater();
        }
        widgets = MonitorSettings::Widgets();
        monitor_select_combo->removeItem(i);
    }
}

void ScreenMirror::CreateMonitorSettingsUI(DisplayPlane3D* plane, MonitorSettings& settings)
{
    EnsureMonitorPicker();
    if(!monitor_stack || !monitor_select_combo)
    {
        return;
    }

    const bool has_capture_source = !plane->GetCaptureSourceId().empty();
    QGroupBox* const page = new QGroupBox(QStringLiteral("Enabled"));
    settings.widgets.group_box = page;
    page->setCheckable(true);
    page->setChecked(settings.enabled &&
                     (has_capture_source || settings.show_calibration_pattern || settings.show_screen_preview));
    page->setFlat(true);
    connect(page, &QGroupBox::toggled, this, &ScreenMirror::OnParameterChanged);

    QVBoxLayout* outer = new QVBoxLayout(page);
    outer->setContentsMargins(8, 8, 8, 8);
    outer->setSpacing(6);
    outer->addWidget(new ScreenMirrorMonitorPanel(this, settings, *plane, page));

    monitor_stack->addWidget(page);
    monitor_select_combo->addItem(PickerLabel(*plane), QString::fromStdString(plane->GetName()));
}

/** After the display planes changed: a page for each, with the controls that have something to work on. */
void ScreenMirror::RefreshMonitorStatus()
{
    if(!monitors_layout)
    {
        return;
    }

    bool any_plane = false;
    for(DisplayPlane3D* plane : DisplayPlaneManager::instance()->GetDisplayPlanes())
    {
        if(!plane)
        {
            continue;
        }
        any_plane = true;
        std::map<std::string, MonitorSettings>::iterator settings_it = monitor_settings.find(plane->GetName());
        if(settings_it == monitor_settings.end())
        {
            settings_it = monitor_settings.emplace(plane->GetName(), MonitorSettings()).first;
            settings_it->second.enabled = DefaultMonitorEnabledForPlane(plane);
        }
        MonitorSettings& settings = settings_it->second;
        if(!settings.widgets.group_box)
        {
            CreateMonitorSettingsUI(plane, settings);
        }
        const MonitorSettings::Widgets& w = settings.widgets;
        if(!w.group_box || !w.zones)
        {
            continue;
        }

        const bool has_capture_source = !plane->GetCaptureSourceId().empty();
        w.group_box->setToolTip(has_capture_source
            ? tr("Enable or disable this display's influence on LEDs.")
            : tr("Pick the display this plane should capture."));
        if(CaptureComboSourceId(w.capture_combo) != plane->GetCaptureSourceId())
        {
            FillDisplayPlaneCaptureCombo(w.capture_combo, plane->GetCaptureSourceId());
        }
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
    no_planes_label->setVisible(!any_plane);

    SyncMonitorPicker();
    UpdateStatusText();
}

void ScreenMirror::UpdateStatusText()
{
    if(!monitor_status_label)
    {
        return;
    }
    int total_count = 0;
    int active_count = 0;
    std::shared_ptr<CapturedFrame> live; /* its size shows what the resolution setting does */
    for(DisplayPlane3D* plane : DisplayPlaneManager::instance()->GetDisplayPlanes())
    {
        if(!plane)
        {
            continue;
        }
        ++total_count;
        if(plane->GetCaptureSourceId().empty())
        {
            continue;
        }
        ++active_count;
        if(!live)
        {
            live = ScreenCaptureManager::Instance().GetLatestFrame(plane->GetCaptureSourceId());
        }
    }

    QString status_text;
    if(total_count == 0)
    {
        status_text = tr("No Display Planes configured");
    }
    else if(active_count == 0)
    {
        status_text = tr("Display Planes: %1 (none have capture sources). Pick a display on each plane "
                         "(Monitor 1, Monitor 2, \u2026).").arg(total_count);
    }
    else
    {
        status_text = tr("Display Planes: %1 total, %2 active").arg(total_count).arg(active_count);
        if(live)
        {
            status_text += tr(" \u00b7 capture %1\u00d7%2").arg(live->width).arg(live->height);
        }
    }
    monitor_status_label->setText(status_text);
}

void ScreenMirror::SelectCaptureQualityCombo(int quality)
{
    if(!capture_quality_combo)
    {
        return;
    }
    for(int i = 0; i < capture_quality_combo->count(); ++i)
    {
        if(capture_quality_combo->itemData(i).toInt() == quality)
        {
            QSignalBlocker block(capture_quality_combo);
            capture_quality_combo->setCurrentIndex(i);
            return;
        }
    }
}
