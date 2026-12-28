// SPDX-License-Identifier: GPL-2.0-or-later

#include "OpenRGB3DSpatialTab.h"
#include "ViewportOverlay.h"
#include "DeviceLedSender.h"
#include "AudioInputPanel.h"
#include "ReactiveInputManager.h"
#include "ScreenCaptureManager.h"
#include "EffectControlsHostPanel.h"
#include "EffectGlobalSettingsPanel.h"
#include "EffectLibraryPanel.h"
#include "ActionsPanel.h"
#include "TriggersPanel.h"
#include "Action.h"
#include "ActionApplier.h"
#include "ActionPlayer.h"
#include "ActionScript.h"
#include "EffectStackPanel.h"
#include "GridSettingsPanel.h"
#include "ObjectCreatorTabPanel.h"
#include "SceneTransformPanel.h"
#include "ui/widgets/EffectRoomOutputPanel.h"
#include "ZonesPanel.h"
#include "PluginSettingsPaths.h"
#include "SpatialControllerCardList.h"
#include "ui_OpenRGB3DSpatialTab.h"
#include "PluginCard.h"
#include "PluginChipButton.h"
#include "EffectPlacementSection.h"
#include "EffectSliderPromote.h"
#include <QScopedValueRollback>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QHideEvent>
#include <QMenu>
#include <QPushButton>
#include <QShowEvent>
#include <QScrollArea>
#include <QSizePolicy>
#include <QPointer>
#include <QVBoxLayout>
#include <QSlider>
#include "LEDViewport3D.h"
#include "PluginUiUtils.h"
#include "PluginLog.h"
#include "CustomControllerDialog.h"
#include "DisplayPlaneManager.h"
#include "ScenePropManager.h"
#include "ScreenMirror.h"
#include "SpatialLighting/SpatialLightingSceneProvider.h"
#include "ZoneGrid3D.h"
#include <algorithm>
#include <exception>
#include <map>
#include <QList>
#include <QSignalBlocker>
#include <QFont>
#include <QDesktopServices>
#include <QTabBar>
#include "PluginTabBar.h"
#include "Gizmo3D.h"
#include <QFormLayout>
#include "PluginCardSection.h"
#include <QTimer>
#include <QUrl>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/stat.h>
#include <sys/types.h>
#endif
#include <QVariant>
#include <QTabWidget>
#include <set>
#include <filesystem>
#include "Zone3D.h"

static constexpr const char* kContentPackCategories[] = {"Volume", "Audio", "Media", "Shader Field"};

static void EnsureContentPackCategories(std::map<std::string, std::vector<EffectRegistration3D>>& categorized)
{
    for(const char* name : kContentPackCategories)
    {
        categorized.emplace(name, std::vector<EffectRegistration3D>{});
    }
}

static bool IsContentPackCategory(const QString& category)
{
    for(const char* name : kContentPackCategories)
    {
        if(category.compare(QString::fromUtf8(name), Qt::CaseInsensitive) == 0)
        {
            return true;
        }
    }
    return false;
}

static void ResolveEffectLibraryItem(QListWidgetItem* item, QString& out_class, QString& out_ui)
{
    if(!item)
    {
        out_class.clear();
        out_ui.clear();
        return;
    }
    out_class = item->data(Qt::UserRole).toString();
    out_ui = item->data(Qt::UserRole + 2).toString();
    if(out_ui.isEmpty())
    {
        out_ui = item->text();
    }
}

/* The card look everywhere (Documentation/UI-Cards.md): titled boxes in the side columns become
   tiles, the Setup tabs get the flat tab bar, and captions / help text follow the card rules.
   Safe to run again; panels that build boxes later are picked up the next time. */
void OpenRGB3DSpatialTab::ApplyCardStyle()
{
    PluginTabWidgetAccess::Adopt(ui->settingsTabs);
    PluginUiFitStackToCurrent(ui->settingsTabs);
    /* Each page is one big titled box in a scroll area: the tab already names it. */
    for(QScrollArea* scroll : ui->settingsTabs->findChildren<QScrollArea*>())
    {
        if(QGroupBox* page = qobject_cast<QGroupBox*>(scroll->widget()))
        {
            if(!page->isCheckable())
            {
                page->setTitle(QString());
                page->setFlat(true);
            }
        }
    }
    for(QWidget* root : {static_cast<QWidget*>(ui->leftModeTabs), static_cast<QWidget*>(ui->settingsTabs)})
    {
        PluginCardSection::TileGroupBoxes(root);
        PluginCardSection::TidyPanel(root);
    }
    if(!card_style_timer_)
    {
        /* Setup panels swap their editors (scene object, Object Creator): tidy what appears. */
        card_style_timer_ = new QTimer(this);
        card_style_timer_->setInterval(1000);
        connect(card_style_timer_, &QTimer::timeout, this, [this]() {
            if(isVisible() && ui->settingsTabs->isVisible())
            {
                PluginCardSection::TileGroupBoxes(ui->settingsTabs);
                PluginCardSection::TidyPanel(ui->settingsTabs);
            }
        });
        card_style_timer_->start();
    }
}

OpenRGB3DSpatialTab::OpenRGB3DSpatialTab(OpenRGBPluginAPIInterface* rm, QWidget *parent) :
    QWidget(parent),
    resource_manager(rm)
{
    qRegisterMetaType<SpatialControllerEntryKey>("SpatialControllerEntryKey");

    zone_manager = std::make_unique<ZoneManager3D>();

    ui = new Ui::OpenRGB3DSpatialTab();
    ui->setupUi(this);
    viewport = ui->ledViewport;

    bindUiPanels();
    BuildWizardSettingsTab();
    ApplyCardStyle();
    LoadDefaultLedSpacingFromSettings();
    LoadDevices();

    QTimer::singleShot(0, this, [this]() {
        RunDeferredStartupTasks();
        RestorePendingSession();
        ApplyCardStyle();
    });

    effect_timer = new QTimer(this);
    /* PreciseTimer so FPS 30–120 actually ticks; CoarseTimer coalesces (~15 ms) and feels stuck. */
    effect_timer->setTimerType(Qt::PreciseTimer);
    connect(effect_timer, &QTimer::timeout, this, &OpenRGB3DSpatialTab::effectTimerTimeout);
}

void OpenRGB3DSpatialTab::RunDeferredStartupTasks()
{
    if(deferred_startup_done_)
    {
        return;
    }
    deferred_startup_done_ = true;

    LoadCustomControllers();
    UpdateDisplayPlanesList();
    UpdateEffectZoneCombo();
    UpdateEffectOriginCombo();

    /* A device hidden / unhidden in OpenRGB (reported by its update callback on any thread):
       refresh the plugin's device list on the window thread. */
    QPointer<OpenRGB3DSpatialTab> self(this);
    DeviceLedSender::SetDeviceListChangedHandler([self]() {
        QMetaObject::invokeMethod(qApp, [self]() {
            if(self)
            {
                self->UpdateAvailableControllersList();
            }
        }, Qt::QueuedConnection);
    });

    /* Action / trigger / Movie Sync frames light Emitter + relay receivers too. */
    Action::SetPostPaintHook([this](std::unordered_set<RGBControllerInterface*>& touched) {
        ApplyRoomRelayReceivers(&touched);
    });
}

OpenRGB3DSpatialTab::~OpenRGB3DSpatialTab()
{
    /* Qt destroys the panels after this tab's own members, so they must let go of it now. */
    ui->objectCreatorTabPanel->triggersPanel()->releaseTab();
    ui->objectCreatorTabPanel->actionsPanel()->releaseTab();
    for(QObject* child : findChildren<QObject*>())
    {
        child->disconnect(this);
    }

    DeviceLedSender::SetDeviceListChangedHandler({});
    Action::SetPostPaintHook({});
    ui->audioInputPanel->shutDown();

    if(effect_timer)
    {
        effect_timer->stop();
    }
    effect_running = false;
    DeviceLedSender::Shutdown();
    SyncScreenCaptureSession();
    ScreenCaptureManager::Instance().SetScreenShareTokenSaver(nullptr);
    SyncReactiveInputSession();

    SavePluginUiSettings();

    /* These outlive the tab: the next one must not find this one's lights, screens and objects. */
    DisplayPlaneManager::instance()->SetEditCallback({});
    DisplayPlaneManager::instance()->SetDisplayPlanes({});
    ScenePropManager::instance()->SetSceneProps({});
    SpatialLightingSceneProvider::instance()->SetControllers(nullptr);

    delete effect_timer;

    delete ui;
}

void OpenRGB3DSpatialTab::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    if(!setup_wizard_offer_checked_ && deferred_startup_done_)
    {
        setup_wizard_offer_checked_ = true;
        QTimer::singleShot(0, this, [this]() { MaybeOfferSetupWizard(); });
    }
    viewport->SetViewportPaintingEnabled(true);
    /* Unfreeze: rebuild overlay if layers were kept frozen while the tab was hidden. */
    RefreshRoomGridOverlayPreview();
}

void OpenRGB3DSpatialTab::hideEvent(QHideEvent* event)
{
    QWidget::hideEvent(event);
    ui->objectCreatorTabPanel->actionsPanel()->stopPreview();
    /* Freeze paints only — keep GPU overlay layers for when we come back. */
    viewport->SetViewportPaintingEnabled(false);
}

void OpenRGB3DSpatialTab::PrepareActionPreview()
{
    stopEffectClicked();
    Action::SetDirectMode(resource_manager->GetRGBControllers());
}

Action::ApplySpatialContext OpenRGB3DSpatialTab::ActionRoomContext(const GridContext3D& grid, const Vector3D& anchor) const
{
    Action::ApplySpatialContext out;
    // The room as a clip at 100% size fills it from the anchor.
    const EffectGridAxisHalfExtents he = MakeEffectGpuAtlasHalfExtents(grid, anchor, 1.0f);
    out.has_world_bounds = true;
    out.min_x = anchor.x - he.hw;
    out.max_x = anchor.x + he.hw;
    out.min_y = anchor.y - he.hh;
    out.max_y = anchor.y + he.hh;
    out.min_z = anchor.z - he.hd;
    out.max_z = anchor.z + he.hd;
    out.has_room_grid = true;
    out.grid_min_x = grid.min_x;
    out.grid_max_x = grid.max_x;
    out.grid_min_y = grid.min_y;
    out.grid_max_y = grid.max_y;
    out.grid_min_z = grid.min_z;
    out.grid_max_z = grid.max_z;
    out.anchor_x = anchor.x;
    out.anchor_y = anchor.y;
    out.anchor_z = anchor.z;
    out.reference_points.reserve(reference_points.size());
    for(const std::unique_ptr<VirtualReferencePoint3D>& rp : reference_points)
    {
        if(rp)
        {
            const Vector3D pos = rp->GetPosition();
            out.reference_points.push_back({rp->GetName(), pos.x, pos.y, pos.z});
        }
    }
    return out;
}

Action::ApplySpatialContext OpenRGB3DSpatialTab::ActionRoomContext() const
{
    const GridContext3D room = RoomGrid();
    return ActionRoomContext(room, {room.center_x, room.center_y, room.center_z});
}

void OpenRGB3DSpatialTab::ClearActionPreview(SpatialEffect3D* layer_effect)
{
    ApplyActionPreviewFrame(Action::Pack(), 0, layer_effect);
}

void OpenRGB3DSpatialTab::ApplyActionPreviewFrame(const Action::Player& player)
{
    Action::SetGpuAnimMs(player.ElapsedMs()); /* does not start again with each round of a loop */
    ApplyActionPreviewFrame(player.GetPack(), player.LocalMs());
    Action::SetGpuAnimMs(-1);
}

void OpenRGB3DSpatialTab::ApplyActionPreviewFrame(const Action::Pack& pack, int local_ms, SpatialEffect3D* layer_effect)
{
    Action::script::SetDirectory(PluginSettingsPaths::ActionToolboxDir(resource_manager));

    Action::ApplySpatialContext spatial;
    if(!layer_effect)
    {
        spatial = ActionRoomContext();
    }
    else
    {
        int zone_index = -1;
        for(const std::unique_ptr<EffectInstance3D>& layer : effect_stack)
        {
            if(layer->effect.get() == layer_effect || (layer_effect == current_effect_ui && layer.get() == SelectedLayer()))
            {
                zone_index = layer->zone_index;
                break;
            }
        }

        // Clips sample the layer's own grid around its Spatial Anchor, like an effect.
        const GridContext3D room_grid = MakeRoomGridWithMappedLightsAnchor();
        const std::unique_ptr<GridContext3D> own_grid = MakeLayerGrid(*layer_effect, zone_manager.get(), controller_transforms,
                                                                      zone_index, ControllersUnderVirtuals(controller_transforms),
                                                                      room_grid);
        const GridContext3D& grid = own_grid ? *own_grid : room_grid;
        spatial = ActionRoomContext(grid, layer_effect->GetEffectOriginGrid(grid));
        spatial.layer_zone_index = zone_index;
    }

    /* Room-grid overlay: RoomBox field clips export the GPU field they painted with.
       Real light reads the LEDs' own colours in the viewport: skip the field export. */
    const bool want_overlay = viewport->GetShowRoomGridOverlay()
        && viewport->GetRoomGridOverlayMode() != LEDViewport3D::OverlayRealLight;
    std::vector<GpuRoomGridOverlayLayer> action_layers;
    Action::ApplyPackFrame(pack, local_ms, resource_manager->GetRGBControllers(), &controller_transforms,
                           zone_manager.get(), &spatial, want_overlay ? &action_layers : nullptr);

    if(want_overlay)
    {
        if(action_layers.empty())
        {
            viewport->ClearGpuRoomGridOverlayLayers();
        }
        else
        {
            viewport->SetGpuRoomGridOverlayLayers(std::move(action_layers));
        }
    }
    viewport->UpdateColors();
}

void OpenRGB3DSpatialTab::InitLedViewport()
{
    viewport->SetControllerTransforms(&controller_transforms);
    viewport->SetGridSnapEnabled(false);
    viewport->SetRotateSnapEnabled(false);
    viewport->SetReferencePoints(&reference_points);
    viewport->SetDisplayPlanes(&display_planes);
    viewport->SetSceneProps(&scene_props_);
    viewport->SetGridScaleMM(kWorldUnitMm);
    viewport->SetRoomDimensions(manual_room_width, manual_room_depth, manual_room_height);
    viewport_overlay_ = new ViewportOverlay(viewport);
    viewport->SetScreenPreviewQuery([this](const std::string& screen, bool test_picture) {
        return std::any_of(effect_stack.begin(), effect_stack.end(),
                           [&screen, test_picture](const std::unique_ptr<EffectInstance3D>& layer) {
                               const ScreenMirror* mirror = dynamic_cast<const ScreenMirror*>(layer->effect.get());
                               return mirror && layer->enabled
                                   && (test_picture ? mirror->ShouldShowCalibrationPattern(screen)
                                                    : mirror->ShouldShowScreenPreview(screen));
                           });
    });
    viewport->ResetCameraToDefault();

    connect(viewport, &LEDViewport3D::SceneObjectSelected, this, &OpenRGB3DSpatialTab::viewportObjectSelected);
    connect(viewport, &LEDViewport3D::SceneObjectMoved, this, &OpenRGB3DSpatialTab::viewportObjectMoved);
    connect(viewport, &LEDViewport3D::GizmoDragMoved, this, &OpenRGB3DSpatialTab::viewportObjectDragged);
    /* While our effects are stopped, show what OpenRGB or another plugin puts on the devices. */
    QTimer* device_colours_timer = new QTimer(this);
    device_colours_timer->setInterval(50);
    connect(device_colours_timer, &QTimer::timeout, this, [this]() {
        if(DeviceLedSender::TakeLedsChanged() && !effect_running && !DeviceLedSender::IsPaused() && viewport->isVisible())
        {
            viewport->UpdateColors();
        }
    });
    device_colours_timer->start();
    QTimer* game_start_timer = new QTimer(this);
    connect(game_start_timer, &QTimer::timeout, this, &OpenRGB3DSpatialTab::PlayWhenGameStarts);
    game_start_timer->start(250);
    connect(viewport, &LEDViewport3D::ControllerDeleteRequested, this, [this](int index) {
        RemoveFromScene({SceneObjectKind::Device, index});
    });
    connect(viewport, &LEDViewport3D::RoomViewportSelected, this, [this](bool) {
        UpdateSelectionInfo();
    });
    connect(viewport, &LEDViewport3D::EffectVolumeChanged, this, &OpenRGB3DSpatialTab::viewportEffectVolumeChanged);
    /* Queued: the view must finish starting or unfreezing before the overlay is baked again. */
    connect(viewport, &LEDViewport3D::ViewportPaintingResumed, this, &OpenRGB3DSpatialTab::RefreshRoomGridOverlayPreview,
            Qt::QueuedConnection);

    viewport->installViewportKeyboardShortcuts(this);
}

void OpenRGB3DSpatialTab::bindUiPanels()
{
    /* Wide enough for "Motion and pattern" / "Remove layer" without clipping. */
    const int kLeftPanelMinWidth = 300;
    const int kRightPanelMinWidth = 360;
    const int kLeftPanelStartWidth = 320;
    const int kRightPanelStartWidth = 380;

    ui->leftModeTabs->setMinimumWidth(kLeftPanelMinWidth);
    ui->leftModeTabs->setMinimumHeight(0);
    ui->leftModeTabs->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    ui->rightStacked->setMinimumWidth(kRightPanelMinWidth);
    ui->rightStacked->setMinimumHeight(0);
    ui->rightStacked->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    ui->mainSplitter->setStretchFactor(0, 0);
    ui->mainSplitter->setStretchFactor(1, 1);
    ui->mainSplitter->setStretchFactor(2, 0);
    ui->mainSplitter->setCollapsible(0, false);
    ui->mainSplitter->setCollapsible(1, false);
    ui->mainSplitter->setCollapsible(2, false);
    /* First layout pass: the .ui minimum for the sides is too narrow. */
    QTimer::singleShot(0, this, [this, kLeftPanelStartWidth, kRightPanelStartWidth]() {
        const int total = ui->mainSplitter->width();
        if(total < 600)
        {
            return;
        }
        const int center = std::max(200, total - kLeftPanelStartWidth - kRightPanelStartWidth);
        ui->mainSplitter->setSizes({kLeftPanelStartWidth, center, kRightPanelStartWidth});
    });

    /* Side columns must scroll inside the window — never grow the splitter past it. */
    PluginUiConfigureEmbeddedScrollArea(ui->runScroll);
    PluginUiConfigureEmbeddedScrollArea(ui->setupScroll);
    PluginUiConfigureEmbeddedScrollArea(ui->effectsDetailScroll);
    PluginUiConfigureEmbeddedScrollArea(ui->gridSettingsTabScroll);
    PluginUiConfigureEmbeddedScrollArea(ui->sceneObjectEditTabScroll);
    PluginUiConfigureEmbeddedScrollArea(ui->objectCreatorTabScroll);
    /* Run column: library + layers share height; no dead spacer eating the layers list. */
    ui->runContentLayout->setStretch(ui->runContentLayout->indexOf(ui->effectLibraryPanel), 2);
    ui->runContentLayout->setStretch(ui->runContentLayout->indexOf(ui->effectStackPanel), 3);
    ui->runContentLayout->setStretch(ui->runContentLayout->indexOf(ui->runContentSpacer), 0);
    /* Right detail: shrink-to-viewport so section borders/sliders aren't clipped
       when the vertical scrollbar steals width. */
    ui->detailContentLayout->setContentsMargins(4, 4, 4, 4);
    ui->effectsDetailScroll->setFrameShape(QFrame::NoFrame);
    ui->effectsDetailScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    ui->effectsDetailScroll->setWidgetResizable(true);
    ui->effectsDetailScroll->widget()->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
    ui->effectsDetailScroll->widget()->setMinimumWidth(0);
    ui->effectsDetailScroll->viewport()->setAutoFillBackground(true);
    ui->effectsDetailScroll->viewport()->setMinimumWidth(0);
    ui->effectControlsHostPanel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
    ui->effectControlsHostPanel->setMinimumWidth(0);
    /* The selected layer's card: header, quick sliders, then its sections
       (Documentation/UI-Cards.md). The panels below move into its body. */
    layer_card_ = new PluginCard(ui->detailContentWidget);
    layer_card_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Maximum);
    layer_card_->setMinimumWidth(0);
    layer_play_ = new PluginChipButton(layer_card_);
    layer_card_->setHeaderWidget(layer_play_);
    connect(layer_play_, &QAbstractButton::clicked, this, &OpenRGB3DSpatialTab::LayerPlayClicked);
    const int at = std::max(0, ui->detailContentLayout->indexOf(ui->effectGlobalSettingsPanel));
    ui->detailContentLayout->insertWidget(at, layer_card_);
    /* Zone and Spatial anchor: used by every effect and changed often, so they sit under the
       quick sliders, always in view. */
    QWidget* where_row = new QWidget(layer_card_);
    QFormLayout* where_form = new QFormLayout(where_row);
    where_form->setContentsMargins(0, 0, 0, 0);
    where_form->setHorizontalSpacing(kCaptionGap);
    where_form->setVerticalSpacing(4);
    where_form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
    effectZoneLabel()->setText(tr("Lights"));
    where_form->addRow(effectZoneLabel(), effectZoneCombo());
    originLabel()->setText(tr("Centre"));
    where_form->addRow(originLabel(), effectOriginCombo());
    AlignCaptionLabels({effectZoneLabel(), originLabel()});
    for(QComboBox* combo : {effectZoneCombo(), effectOriginCombo()})
    {
        combo->setSizePolicy(QSizePolicy::Expanding, combo->sizePolicy().verticalPolicy());
        combo->setMinimumWidth(0);
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    }
    layer_card_->body()->addWidget(where_row);

    /* Tabs: one page of tiles at a time instead of folding sections. */
    layer_tabs_ = new PluginTabBar(layer_card_);
    layer_card_->body()->addWidget(layer_tabs_);
    connect(layer_tabs_, &QTabBar::currentChanged, this, [this](int index) {
        if(index >= 0)
        {
            layer_tab_choice_ = layer_tabs_->tabText(index);
        }
        ApplyLayerTab();
    });
    layer_content_ = new QWidget(layer_card_);
    QVBoxLayout* content_layout = new QVBoxLayout(layer_content_);
    content_layout->setContentsMargins(0, 0, 0, 0);
    content_layout->setSpacing(6);
    layer_card_->body()->addWidget(layer_content_);
    placement_ = new EffectPlacementSection(layer_card_);
    layer_card_->body()->addWidget(placement_);
    /* Zone, spatial anchor, bounds, shape and room output get their own tile under the
       box, on the same tab. */
    anchor_tile_ = new PluginCardSection(tr("Size and shape"), layer_card_);
    anchor_tile_->setHeaderToolTip(tr("How much of the room the effect fills, and the shape of its box."));
    layer_card_->body()->addWidget(anchor_tile_);
    ui->detailContentLayout->removeWidget(ui->effectGlobalSettingsPanel);
    anchor_tile_->body()->addWidget(ui->effectGlobalSettingsPanel);
    ui->effectGlobalSettingsPanel->setTitle(QString());
    ui->effectGlobalSettingsPanel->setFlat(true);
    PluginCardSection::HideGroupBoxFrame(ui->effectGlobalSettingsPanel);
    ui->effectGlobalSettingsPanel->layout()->setContentsMargins(0, 0, 0, 0);
    connect(placement_, &EffectPlacementSection::boxEdited, this, &OpenRGB3DSpatialTab::PlacementBoxEdited);
    connect(placement_, &EffectPlacementSection::fillRoomRequested, this, &OpenRGB3DSpatialTab::PlacementFillRoom);
    connect(placement_, &PluginCardSection::resetRequested, this, &OpenRGB3DSpatialTab::PlacementFillRoom);
    connect(placement_, &EffectPlacementSection::fitToZoneRequested, this, &OpenRGB3DSpatialTab::PlacementFitToZone);
    connect(placement_, &EffectPlacementSection::placeBoxRequested, this, &OpenRGB3DSpatialTab::PlacementPlaceBox);
    /* Move / Size / Turn and the 3D gizmo's move / scale / rotate are one choice. */
    connect(placement_, &EffectPlacementSection::toolChanged, this, [this](int tool) {
        const int mode = tool == EffectPlacementSection::Size ? GIZMO_MODE_SCALE
                       : tool == EffectPlacementSection::Turn ? GIZMO_MODE_ROTATE
                                                              : GIZMO_MODE_MOVE;
        viewport->SetGizmoMode(mode);
    });
    connect(viewport, &LEDViewport3D::GizmoModeChanged, this, [this](int mode) {
        if(mode == GIZMO_MODE_MOVE)        placement_->setTool(EffectPlacementSection::Move);
        else if(mode == GIZMO_MODE_SCALE)  placement_->setTool(EffectPlacementSection::Size);
        else if(mode == GIZMO_MODE_ROTATE) placement_->setTool(EffectPlacementSection::Turn);
    });
    for(QWidget* w : {static_cast<QWidget*>(ui->effectControlsHostPanel),
                      static_cast<QWidget*>(ui->audioInputPanel)})
    {
        const bool was_hidden = w->isHidden();
        ui->detailContentLayout->removeWidget(w);
        content_layout->addWidget(w);
        w->setHidden(was_hidden);
    }
    layer_card_->hide();
    /* Engine states (mod linked, capturing...) change on their own. */
    QTimer* card_timer = new QTimer(this);
    card_timer->setInterval(1000);
    connect(card_timer, &QTimer::timeout, this, [this]() {
        if(layer_card_->isVisible())
        {
            RefreshLayerCard();
            RefreshLayerTabs();
            if(placement_->isVisible() && !viewport->IsGizmoDragging())
            {
                RefreshPlacement();
            }
        }
    });
    card_timer->start();
    /* Maximum: never take leftover height (that goes to detailContentSpacer). */
    ui->effectGlobalSettingsPanel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Maximum);
    ui->effectGlobalSettingsPanel->setMinimumWidth(0);
    ui->settingsTabs->setMinimumHeight(0);
    ui->settingsTabs->setMaximumHeight(QWIDGETSIZE_MAX);
    ui->settingsTabs->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    ui->runContentSpacer->changeSize(0, 0, QSizePolicy::Ignored, QSizePolicy::Minimum);
    /* Expanding: the scroll area sizes its content to at least the viewport height;
       this spacer must soak up the slack or the panels above stretch (Room output gap). */
    ui->detailContentSpacer->changeSize(0, 0, QSizePolicy::Ignored, QSizePolicy::Expanding);

    ui->effectLibraryPanel->bindTab(this);
    ui->effectStackPanel->bindTab(this);
    connect(this, &OpenRGB3DSpatialTab::GridLayoutChanged, this, &OpenRGB3DSpatialTab::SyncSpatialLightingSceneForUi);
    DisplayPlaneManager::instance()->SetEditCallback([this]() {
        SetLayoutDirty();
        UpdateDisplayPlanesList();
        NotifyDisplayPlaneChanged();
    });

    ui->availableControllersPanel->bindTab(this, ControllerListPanel::Mode::Available);
    ui->controllersInScenePanel->bindTab(this, ControllerListPanel::Mode::InScene);
    // Equal stretch so Available Controllers is not squeezed under Controllers in Scene.
    ui->setupContentLayout->setStretch(0, 1);
    ui->setupContentLayout->setStretch(1, 1);
    ui->middlePanelLayout->setStretch(0, 1);   /* the 3D view takes the column */

    const nlohmann::json startup_settings = GetPluginSettings();
    if(ReactiveInputManager* reactive_input = ReactiveInputManager::instance())
    {
        reactive_input->setInputAllowed(startup_settings.value("ReactiveInputAllowed", true));
        connect(reactive_input, &ReactiveInputManager::inputAllowedChanged, this, [this](bool allowed) {
            nlohmann::json settings = GetPluginSettings();
            settings["ReactiveInputAllowed"] = allowed;
            SetPluginSettings(settings);
            SyncReactiveInputSession();
        });
    }
    /* Wayland: remembers which monitors the user shared, so the portal asks only once. */
    ScreenCaptureManager::Instance().SetScreenShareRestoreToken(
        startup_settings.value("ScreenShareRestoreToken", std::string()));
    ScreenCaptureManager::Instance().SetScreenShareTokenSaver([this](const std::string& token) {
        nlohmann::json settings = GetPluginSettings();
        settings["ScreenShareRestoreToken"] = token;
        SetPluginSettings(settings);
    });
    try
    {
        if(startup_settings.contains("Ui") && startup_settings["Ui"].contains("ShowUndetectedAvailableControllers"))
        {
            ui->availableControllersPanel->setShowUndetectedControllers(
                startup_settings["Ui"]["ShowUndetectedAvailableControllers"].get<bool>());
        }
    }
    catch(const std::exception&)
    {
    }

    InitLedViewport();

    viewport->SetViewportPaintingEnabled(isVisible());

    BindSettingsPanels();

    ui->effectGlobalSettingsPanel->bindTab(this);
    SetupStackRoomOutputPanel();
    ui->audioInputPanel->bindTab(this);

    LoadStackPresets();
    UpdateEffectStackList();
    UpdateStartStopAllButtons();

    ui->effectControlsHostPanel->updateGeometry();

    connect(ui->leftModeTabs, &QTabWidget::currentChanged, this,
            [this](int index) {
                ui->rightStacked->setCurrentIndex(index);
                SavePluginUiSettings();
            });
    try
    {
        if(startup_settings.contains("Ui") && startup_settings["Ui"].contains("LeftModeTab"))
        {
            const int count = ui->leftModeTabs->count();
            if(count > 0)
            {
                int idx = startup_settings["Ui"]["LeftModeTab"].get<int>();
                idx       = std::max(0, std::min(count - 1, idx));
                const QSignalBlocker block(ui->leftModeTabs);
                ui->leftModeTabs->setCurrentIndex(idx);
                ui->rightStacked->setCurrentIndex(idx);
            }
        }
        else
        {
            ui->rightStacked->setCurrentIndex(ui->leftModeTabs->currentIndex());
        }
    }
    catch(const std::exception& e)
    {
        LOG_WARNING("[OpenRGB3DSpatialPlugin] Failed to restore left/right tab sync: %s", e.what());
        ui->rightStacked->setCurrentIndex(ui->leftModeTabs->currentIndex());
    }

    ui->mainSplitter->setSizes({kLeftPanelStartWidth, 400, kRightPanelStartWidth});
}

void OpenRGB3DSpatialTab::PopulateEffectLibraryCategories()
{
    bool restore_signals = effectCategoryCombo()->blockSignals(true);
    effectCategoryCombo()->clear();
    effectCategoryCombo()->addItem(tr("All effects"), QVariant());

    std::map<std::string, std::vector<EffectRegistration3D>> categorized = EffectListManager3D::get()->GetCategorizedEffects();
    EnsureContentPackCategories(categorized);
    for(std::map<std::string, std::vector<EffectRegistration3D>>::const_iterator cit = categorized.begin();
        cit != categorized.end();
        ++cit)
    {
        effectCategoryCombo()->addItem(QString::fromStdString(cit->first), QString::fromStdString(cit->first));
    }
    effectCategoryCombo()->blockSignals(restore_signals);
    effectCategoryCombo()->setCurrentIndex(0);
    UpdateEffectLibraryGameFilterVisibility();
    PopulateEffectLibrary();
}

void OpenRGB3DSpatialTab::UpdateEffectLibraryGameFilterVisibility()
{
    effectLibraryGameCombo()->setVisible(effectCategoryCombo()->currentData().toString() == QStringLiteral("Game"));
}

void OpenRGB3DSpatialTab::PopulateEffectLibraryGames()
{
    QComboBox* game_combo = effectLibraryGameCombo();

    const QString preserve_game_id = game_combo->currentData().toString();
    const bool restore_signals = game_combo->blockSignals(true);
    game_combo->clear();
    game_combo->addItem(tr("Select game"), QVariant());

    const std::vector<std::pair<std::string, std::string>> games =
        EffectListManager3D::get()->GetRegisteredGames();
    for(const std::pair<std::string, std::string>& game : games)
    {
        game_combo->addItem(QString::fromStdString(game.second), QString::fromStdString(game.first));
    }

    int select_index = preserve_game_id.isEmpty() ? -1 : game_combo->findData(preserve_game_id);
    if(select_index < 0)
    {
        select_index = games.empty() ? 0 : 1;
    }
    game_combo->setCurrentIndex(select_index);
    game_combo->blockSignals(restore_signals);
}

EffectInstance3D* OpenRGB3DSpatialTab::SelectedLayer() const
{
    const int row = effectStackList()->currentRow();
    return row >= 0 && row < (int)effect_stack.size() ? effect_stack[(size_t)row].get() : nullptr;
}

bool OpenRGB3DSpatialTab::PrepareStackForPlayback()
{
    bool any_on = false;
    for(const std::unique_ptr<EffectInstance3D>& layer : effect_stack)
    {
        if(layer->enabled)
        {
            ApplyStackOriginComboToEffect(layer->effect.get());
            any_on = true;
        }
    }
    return any_on;
}

bool OpenRGB3DSpatialTab::SetControllersToCustomMode()
{
    std::set<RGBControllerInterface*> controllers;
    for(const std::unique_ptr<ControllerTransform>& transform : controller_transforms)
    {
        if(transform->controller)
        {
            controllers.insert(transform->controller);
        }
        if(transform->virtual_controller)
        {
            for(const GridLEDMapping& mapping : transform->virtual_controller->GetMappings())
            {
                if(mapping.controller)
                {
                    controllers.insert(mapping.controller);
                }
            }
        }
    }
    if(controllers.empty())
    {
        return false;
    }
    if(!DeviceLedSender::IsPaused())
    {
        for(RGBControllerInterface* controller : controllers)
        {
            controller->SetCustomMode();
        }
        return true;
    }

    /* OpenRGB is removing or rescanning devices: the scene may still hold one it is about to
       delete, so none is touched now. This runs behind the scene rebuild and
       DeviceLedSender::Resume(). During a full rescan it still runs paused and does nothing;
       the devices re-attached when detection ends get custom mode from
       ConnectWaitingDevices(). */
    QMetaObject::invokeMethod(this, [this]() {
        if(effect_running && !DeviceLedSender::IsPaused())
        {
            SetControllersToCustomMode();
        }
    }, Qt::QueuedConnection);
    return true;
}

void OpenRGB3DSpatialTab::PopulateEffectLibrary()
{
    UpdateEffectLibraryGameFilterVisibility();

    bool restore_signals = effectLibraryList()->blockSignals(true);
    effectLibraryList()->clear();

    /* Empty: all of them. */
    const QString selected_category = effectCategoryCombo()->currentData().toString();
    const QString search = effectLibrarySearch()->text().trimmed();

    std::map<std::string, std::vector<EffectRegistration3D>> categorized = EffectListManager3D::get()->GetCategorizedEffects();
    EnsureContentPackCategories(categorized);
    std::vector<std::string> shown_categories;
    if(selected_category.isEmpty())
    {
        for(const std::pair<const std::string, std::vector<EffectRegistration3D>>& entry : categorized)
        {
            shown_categories.push_back(entry.first);
        }
    }
    else if(categorized.count(selected_category.toStdString()) > 0)
    {
        shown_categories.push_back(selected_category.toStdString());
    }
    if(shown_categories.empty())
    {
        effectLibraryList()->blockSignals(restore_signals);
        return;
    }
    const bool content_pack_category = !selected_category.isEmpty() && IsContentPackCategory(selected_category);

    struct LibRow
    {
        QString text;
        QString class_name;
        QString category;
        QString source; /* game label */
    };
    std::vector<LibRow> rows;
    const bool game_category = selected_category == QStringLiteral("Game");

    QString selected_game_id;
    if(game_category)
    {
        QComboBox* game_combo = effectLibraryGameCombo();
        if(!search.isEmpty())
        {
            for(int i = 1; i < game_combo->count(); ++i)
            {
                if(game_combo->itemText(i).contains(search, Qt::CaseInsensitive))
                {
                    /* Block signals — setCurrentIndex would re-enter
                       effectLibraryGameChanged → PopulateEffectLibrary and
                       duplicate library cards. */
                    QSignalBlocker block(*game_combo);
                    game_combo->setCurrentIndex(i);
                    break;
                }
            }
        }
        selected_game_id = game_combo->currentData().toString();
    }

    for(const std::string& category_name : shown_categories)
    {
        for(const EffectRegistration3D& reg : categorized[category_name])
        {
            const QString text = QString::fromStdString(reg.ui_name);
            const QString game = QString::fromStdString(reg.game_label);
            if(game_category
               && (selected_game_id.isEmpty() || QString::fromStdString(reg.game_id) != selected_game_id))
            {
                continue;
            }
            if(text.contains(search, Qt::CaseInsensitive) || game.contains(search, Qt::CaseInsensitive))
            {
                rows.push_back({text, QString::fromStdString(reg.class_name), QString::fromStdString(category_name), game});
            }
        }
    }

    std::sort(rows.begin(), rows.end(), [](const LibRow& a, const LibRow& b) {
        return QString::localeAwareCompare(a.text, b.text) < 0;
    });

    for(const LibRow& r : rows)
    {
        QListWidgetItem* item = new QListWidgetItem();
        if(r.category.compare(QStringLiteral("Audio"), Qt::CaseInsensitive) == 0)
        {
            item->setToolTip(tr(
                "Adds this audio-reactive effect as its own stack layer. "
                "Use Audio Input below to start capture; set Low/High Hz in the effect settings."));
        }
        else if(!r.source.isEmpty())
        {
            item->setToolTip(tr("Adds this game effect as its own stack layer. Configure it in the panel on the right."));
        }
        else
        {
            item->setToolTip(tr("%1 effect. Press +, double-click or Enter to add it as a layer.").arg(r.category));
        }
        item->setData(Qt::UserRole, r.class_name);
        item->setData(Qt::UserRole + 1, r.category);
        item->setData(Qt::UserRole + 2, r.text);
        item->setData(Qt::UserRole + 3, r.source);
        item->setText(r.text);
        effectLibraryList()->addItem(item);
    }

    if(rows.empty() && content_pack_category)
    {
        QListWidgetItem* item = new QListWidgetItem();
        item->setFlags(Qt::ItemIsEnabled);
        item->setData(Qt::UserRole, QString());
        item->setToolTip(tr(
            "Install OpenRGB3DSpatialPresets into AppData effects/, then restart OpenRGB."));

        QFrame* card = new QFrame();
        PluginUiApplyControllerCardChrome(card, false);
        QVBoxLayout* col = new QVBoxLayout(card);
        col->setContentsMargins(8, 8, 8, 8);
        col->setSpacing(6);
        QLabel* title = new QLabel(
            search.isEmpty()
                ? tr("No %1 looks installed yet.").arg(selected_category)
                : tr("No %1 looks match this search.").arg(selected_category),
            card);
        title->setWordWrap(true);
        QLabel* body = new QLabel(
            tr("Copy the presets pack into AppData effects/, then restart OpenRGB."),
            card);
        body->setWordWrap(true);
        PluginUiApplyMutedSecondaryLabel(body);

        QHBoxLayout* btn_row = new QHBoxLayout();
        btn_row->setContentsMargins(0, 0, 0, 0);
        btn_row->setSpacing(8);
        QPushButton* open_presets = new QPushButton(tr("Open presets repo"), card);
        open_presets->setToolTip(tr("Open OpenRGB3DSpatialPresets on GitHub."));
        open_presets->setAccessibleName(tr("Open OpenRGB3DSpatialPresets repository"));
        QPushButton* open_folder = new QPushButton(tr("Open effects folder"), card);
        open_folder->setToolTip(tr("Open the plugin AppData effects folder."));
        open_folder->setAccessibleName(tr("Open plugin effects folder in file manager"));
        connect(open_presets, &QPushButton::clicked, this, []() {
            QDesktopServices::openUrl(QUrl(QStringLiteral(
                "https://github.com/Wolfieeewolf/OpenRGB3DSpatialPresets")));
        });
        connect(open_folder, &QPushButton::clicked, this, [this]() {
            const filesystem::path effects = PluginSettingsPaths::EffectsDir(resource_manager);
            std::error_code failed;
            filesystem::create_directories(effects, failed);
            QDesktopServices::openUrl(QUrl::fromLocalFile(FilePaths::ToQString(effects)));
        });
        btn_row->addWidget(open_presets, 0);
        btn_row->addWidget(open_folder, 0);
        btn_row->addStretch(1);

        card->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(card, &QWidget::customContextMenuRequested, this,
                [card, open_presets, open_folder](const QPoint& pos) {
                    QMenu menu(card);
                    menu.addAction(tr("Open presets repo"), open_presets, &QPushButton::click);
                    menu.addAction(tr("Open effects folder"), open_folder, &QPushButton::click);
                    menu.exec(card->mapToGlobal(pos));
                });

        col->addWidget(title);
        col->addWidget(body);
        col->addLayout(btn_row);
        item->setSizeHint(card->sizeHint().expandedTo(QSize(0, 96)));
        effectLibraryList()->addItem(item);
        effectLibraryList()->setItemWidget(item, card);
    }

    effectLibraryList()->blockSignals(restore_signals);
    effectLibraryList()->setCurrentRow(-1);
}

void OpenRGB3DSpatialTab::effectLibrarySearchChanged(const QString&)
{
    PopulateEffectLibrary();
}

void OpenRGB3DSpatialTab::effectLibraryCategoryChanged(int)
{
    UpdateEffectLibraryGameFilterVisibility();
    if(effectCategoryCombo()->currentData().toString() == QStringLiteral("Game"))
    {
        PopulateEffectLibraryGames();
    }
    PopulateEffectLibrary();
}

void OpenRGB3DSpatialTab::effectLibraryGameChanged(int)
{
    PopulateEffectLibrary();
}

void OpenRGB3DSpatialTab::effectLibraryAddItem(QListWidgetItem* item)
{
    if(!item)
    {
        return;
    }
    QString class_name;
    QString ui_name;
    ResolveEffectLibraryItem(item, class_name, ui_name);
    if(class_name.isEmpty())
    {
        return;
    }

    std::unique_ptr<EffectInstance3D> layer = std::make_unique<EffectInstance3D>();
    layer->name                  = ui_name.toStdString();
    layer->effect_class_name     = class_name.toStdString();
    layer->blend_mode            = BlendMode::ADD;   /* shows together with the layers above it */
    layer->volume_tools_unlocked = effectLibraryAddsBox();
    if(!layer->CreateEffect())
    {
        LOG_ERROR("[OpenRGB3DSpatialPlugin] Could not make the effect %s", layer->effect_class_name.c_str());
        return;
    }
    effect_stack.push_back(std::move(layer));
    ShowLayers((int)effect_stack.size() - 1);
    SetLayoutDirty();
}

bool OpenRGB3DSpatialTab::effectLibraryAddsBox() const
{
    const nlohmann::json settings = GetPluginSettings();
    const nlohmann::json::const_iterator found = settings.find("effect_library_unlock_volume_on_add");
    return found != settings.end() && found->is_boolean() && found->get<bool>();
}

void OpenRGB3DSpatialTab::setEffectLibraryAddsBox(bool checked)
{
    nlohmann::json settings = GetPluginSettings();
    settings["effect_library_unlock_volume_on_add"] = checked;
    SetPluginSettings(settings);
}

void OpenRGB3DSpatialTab::gridSnapToggled(bool enabled)
{
    viewport->SetGridSnapEnabled(enabled);
    SetLayoutDirty();
}

void OpenRGB3DSpatialTab::rotateSnapToggled(bool enabled)
{
    viewport->SetRotateSnapEnabled(enabled);
    SetLayoutDirty();
}

void OpenRGB3DSpatialTab::roomGuideLabelsToggled(bool enabled)
{
    viewport->SetShowRoomGuideLabels(enabled);
    SavePluginUiSettings();
}

void OpenRGB3DSpatialTab::UpdateEffectOriginCombo()
{
    QVariant desired_selection = effectOriginCombo()->currentData();
    bool restore_signals = effectOriginCombo()->blockSignals(true);
    effectOriginCombo()->clear();

    effectOriginCombo()->addItem(tr("Middle of the room"), QVariant(-1));
    effectOriginCombo()->addItem(tr("Middle of my lights"), QVariant(-4));
    effectOriginCombo()->addItem(tr("Middle of this layer's lights"), QVariant(-2));
    effectOriginCombo()->addItem(tr("No anchor (world 0,0,0)"), QVariant(-3));

    for(size_t i = 0; i < reference_points.size(); i++)
    {
        VirtualReferencePoint3D* ref_point = reference_points[i].get();
        if(!ref_point)
        {
            continue;
        }

        QString name = QString::fromStdString(ref_point->GetName());
        QString type = QString(VirtualReferencePoint3D::GetTypeName(ref_point->GetType()));
        QString display = QString("%1 (%2)").arg(name, type);
        effectOriginCombo()->addItem(display, QVariant((int)i));
    }

    /* Default Spatial Anchor: the User reference point (where you sit), so effects and
       game lighting read from your seat. Room box when there is no User point. */
    int default_data = -1;
    for(size_t i = 0; i < reference_points.size(); i++)
    {
        if(reference_points[i] && reference_points[i]->GetType() == REF_POINT_USER)
        {
            default_data = (int)i;
            break;
        }
    }
    int restore_index = origin_explicit_ ? effectOriginCombo()->findData(desired_selection) : -1;
    if(restore_index < 0)
    {
        restore_index = effectOriginCombo()->findData(QVariant(default_data));
    }
    if(restore_index < 0)
    {
        restore_index = effectOriginCombo()->findData(QVariant(-1));
    }
    if(restore_index < 0)
    {
        restore_index = 0;
    }
    effectOriginCombo()->setCurrentIndex(restore_index);
    effectOriginCombo()->blockSignals(restore_signals);
}

void OpenRGB3DSpatialTab::effectZoneChanged(int index)
{
    EffectInstance3D* layer = SelectedLayer();
    if(layer && index >= 0)
    {
        layer->zone_index = effectZoneCombo()->itemData(index).toInt();
        UpdateEffectStackList();
        RefreshEffectDisplay();
        SetLayoutDirty();
    }
}

void OpenRGB3DSpatialTab::LayerSettingsChanged(EffectInstance3D& layer)
{
    if(&layer == SelectedLayer() && current_effect_ui)
    {
        const QScopedValueRollback<bool> updating(stack_settings_updating, true);
        current_effect_ui->ApplySavedSettings(layer.effect->SaveSettings());
        current_effect_ui->SetVolumeToolsUnlocked(layer.volume_tools_unlocked);
    }
    RefreshEffectDisplay();
    SetLayoutDirty();
}

void OpenRGB3DSpatialTab::effectOriginChanged(int index)
{
    if(index < 0)
    {
        return;
    }
    origin_explicit_ = true;

    EffectInstance3D* layer = SelectedLayer();
    if(layer)
    {
        ApplyStackOriginComboToEffect(layer->effect.get());
        if(layer->volume_tools_unlocked)
        {
            /* A box keeps the place it was made at: make it again around the new anchor. */
            layer->effect->ClearVolumeWorldOrigin();
            SyncLayerBoxInView();
            RefreshPlacement();
        }
        LayerSettingsChanged(*layer);
    }
}

void OpenRGB3DSpatialTab::effectBoundsChanged(int index)
{
    EffectInstance3D* layer = SelectedLayer();
    if(layer && index >= 0)
    {
        layer->effect->SetEffectBoundsMode(effectBoundsCombo()->itemData(index).toInt());
        ShowAnchorIfUsed();
        LayerSettingsChanged(*layer);
    }
}

void OpenRGB3DSpatialTab::effectVolumeShapeChanged(int index)
{
    EffectInstance3D* layer = SelectedLayer();
    if(layer && index >= 0 && layer->volume_tools_unlocked)
    {
        layer->effect->SetVolumeShape(effectVolumeShapeCombo()->itemData(index).toInt());
        SyncLayerBoxInView();
        LayerSettingsChanged(*layer);
    }
}

nlohmann::json OpenRGB3DSpatialTab::GetPluginSettings() const
{
    return PluginSettingsPaths::ReadSettings(resource_manager);
}

nlohmann::json OpenRGB3DSpatialTab::SessionState() const
{
    if(!pending_session_.is_null())
    {
        return pending_session_;
    }
    if(DeviceLedSender::IsPaused())
    {
        /* Devices are being rescanned and may be gone: only the last saved state is safe to read. */
        return last_good_profile_payload_;
    }
    try
    {
        nlohmann::json state;
        state["layout"]  = BuildLayoutJson();
        state["effects"] = BuildEffectProfileJson();
        state["room"]    = current_room_;
        state["unsaved"] = layout_dirty;
        return state;
    }
    catch(const std::exception& e)
    {
        LOG_ERROR("[OpenRGB3DSpatialPlugin] Could not keep the scene while the plugin is off: %s", e.what());
        return last_good_profile_payload_;
    }
}

void OpenRGB3DSpatialTab::RestorePendingSession()
{
    if(!pending_session_.is_object())
    {
        return;
    }
    const nlohmann::json state = std::exchange(pending_session_, nlohmann::json());
    try
    {
        if(!ApplyLayoutAndEffects(state.value("room", std::string()), state.at("layout"), state.at("effects")))
        {
            LOG_WARNING("[OpenRGB3DSpatialPlugin] Failed to bring back the effects from before the plugin was off");
        }
        SetLayoutDirty(state.value("unsaved", false));
        LOG_INFO("[OpenRGB3DSpatialPlugin] Scene and effects are back as they were before the plugin was turned off");
    }
    catch(const std::exception& e)
    {
        LOG_ERROR("[OpenRGB3DSpatialPlugin] Failed to bring back the scene: %s", e.what());
    }
}

bool OpenRGB3DSpatialTab::ApplyLayoutAndEffects(const std::string& room, const nlohmann::json& layout,
                                                const nlohmann::json& effects)
{
    current_room_.clear(); /* a layout that fails to load must never be saved over a room */
    LoadLayoutFromJSON(layout);
    current_room_ = room;
    if(!ApplyEffectProfileJson(effects))
    {
        return false;
    }

    last_good_profile_payload_ = {{"profile_version", 1}, {"layout", layout}, {"effects", effects}};
    if(!room.empty())
    {
        last_good_profile_payload_["room"] = room;
    }
    emit roomsChanged();

    /* After OpenRGB finishes loading: start now, or when devices attach. */
    QTimer::singleShot(0, this, [this]() { TryResumeProfilePlayback(); });
    return true;
}

void OpenRGB3DSpatialTab::OnProfileAboutToLoad()
{
    resume_playback_pending_ = false;
    if(effect_running)
    {
        stopEffectClicked();
    }
}

void OpenRGB3DSpatialTab::OnProfileLoad(const nlohmann::json& profile_data)
{
    try
    {
        if(profile_data.is_null() || (profile_data.is_object() && profile_data.empty()))
        {
            LOG_INFO("[OpenRGB3DSpatialPlugin] OpenRGB profile had no spatial plugin data");
            return;
        }
        if(!profile_data.is_object())
        {
            LOG_WARNING("[OpenRGB3DSpatialPlugin] Ignoring non-object OpenRGB profile payload");
            return;
        }

        constexpr int kSupportedProfileVersion = 1;
        if(!profile_data.contains("profile_version") || !profile_data["profile_version"].is_number_integer())
        {
            LOG_WARNING("[OpenRGB3DSpatialPlugin] OpenRGB profile missing profile_version");
            return;
        }
        const int version = profile_data["profile_version"].get<int>();
        if(version != kSupportedProfileVersion)
        {
            LOG_WARNING("[OpenRGB3DSpatialPlugin] Unsupported OpenRGB profile_version %d (need %d)",
                        version, kSupportedProfileVersion);
            return;
        }

        if(!profile_data.contains("layout") || !profile_data["layout"].is_object()
        || !profile_data.contains("effects") || !profile_data["effects"].is_object())
        {
            LOG_WARNING("[OpenRGB3DSpatialPlugin] OpenRGB profile missing required layout/effects objects");
            return;
        }

        if(effect_running)
        {
            stopEffectClicked();
        }

        LoadCustomControllers();

        /* Rooms: a profile names the room it uses and keeps a copy of its layout. The saved
           room wins (so editing a room updates every profile using it); when the room is gone
           (deleted, or the profile came from another PC) the profile uses its own copy. */
        nlohmann::json layout = profile_data["layout"];
        std::string room;
        if(profile_data.contains("room") && profile_data["room"].is_string())
        {
            room = profile_data["room"].get<std::string>();
        }
        if(!room.empty())
        {
            nlohmann::json saved;
            if(ReadRoom(room, saved))
            {
                layout = saved;
            }
            else
            {
                LOG_INFO("[OpenRGB3DSpatialPlugin] No usable room \"%s\"; using the profile's own layout", room.c_str());
                room.clear();
            }
        }
        pending_session_ = nullptr; /* the profile wins */

        if(!ApplyLayoutAndEffects(room, layout, profile_data["effects"]))
        {
            LOG_WARNING("[OpenRGB3DSpatialPlugin] Failed to apply effects from OpenRGB profile");
            SetLayoutDirty();
            return;
        }

        ClearLayoutDirty();
    }
    catch(const std::exception& e)
    {
        LOG_ERROR("[OpenRGB3DSpatialPlugin] OnProfileLoad failed: %s", e.what());
        emit roomsChanged();
    }
}

nlohmann::json OpenRGB3DSpatialTab::OnProfileSave()
{
    RestorePendingSession(); /* never save an empty scene over the user's */
    try
    {
        nlohmann::json payload;
        payload["profile_version"] = 1;
        payload["layout"] = BuildLayoutJson();
        payload["effects"] = BuildEffectProfileJson();
        if(!current_room_.empty())
        {
            payload["room"] = current_room_;
            WriteRoom(current_room_, payload["layout"]);
        }
        ClearLayoutDirty();
        last_good_profile_payload_ = payload;
        return payload;
    }
    catch(const std::exception& e)
    {
        /* OpenRGB stores whatever we return, so an empty object would erase the profile's
           spatial data. Hand back the last good state instead. */
        LOG_ERROR("[OpenRGB3DSpatialPlugin] OnProfileSave failed: %s", e.what());
        return last_good_profile_payload_.is_object() ? last_good_profile_payload_
                                                      : nlohmann::json::object();
    }
}

void OpenRGB3DSpatialTab::SetPluginSettings(const nlohmann::json& settings)
{
    PluginSettingsPaths::WriteSettings(resource_manager, settings);
}

void OpenRGB3DSpatialTab::RefreshEffectDisplay()
{
    /* Always re-eval the stack — volume gizmo / settings must update the lit
       preview whether playback is running or frozen. UpdateColors alone only
       repaints stale LED colors. */
    viewport->RefreshScreenPreviews();
    RenderEffectStack();
    /* Idle: RenderEffectStack may soft-fail the atlas; force the dedicated overlay bake. */
    if(!effect_running)
    {
        RefreshRoomGridOverlayPreview();
    }
}

void OpenRGB3DSpatialTab::SetupStackRoomOutputPanel()
{
    QWidget* host = effectGlobalSettingsPanel()->roomOutputHost();
    QVBoxLayout* layout = new QVBoxLayout(host);
    layout->setContentsMargins(0, 0, 0, 0);
    stack_room_output_panel_ = new EffectRoomOutputPanel(host);
    layout->addWidget(stack_room_output_panel_);
    effectGlobalSettingsPanel()->setRoomOutputSectionVisible(false);
}

QString OpenRGB3DSpatialTab::sceneLabelForTransformIndex(int transform_index) const
{
    return SceneEntryText({SceneObjectKind::Device, transform_index});
}

void OpenRGB3DSpatialTab::SyncStackRoomOutputPanel()
{
    EffectGlobalSettingsPanel* global_panel = effectGlobalSettingsPanel();
    if(current_effect_ui)
    {
        current_effect_ui->DisconnectStackRoomOutputPanel();
    }

    if(!current_effect_ui || !current_effect_ui->GetEffectInfo().show_room_output_control)
    {
        global_panel->setRoomOutputSectionVisible(false);
        return;
    }

    global_panel->setRoomOutputSectionVisible(true);

    QPointer<SpatialEffect3D> captured_ui(current_effect_ui);
    current_effect_ui->ConnectStackRoomOutputPanel(
        stack_room_output_panel_,
        [captured_ui]()
        {
            if(!captured_ui.isNull())
            {
                emit captured_ui->ParametersChanged();
            }
        },
        [this](int transform_index) { return sceneLabelForTransformIndex(transform_index); });
}

void OpenRGB3DSpatialTab::SyncSpatialLightingSceneForUi()
{
    SpatialLightingSceneProvider::instance()->SceneChanged();
    SpatialLightingSceneProvider::instance()->SetControllers(&controller_transforms);
    SyncDisplayPlaneManager();
    SyncScenePropManager();
    if(current_effect_ui)
    {
        current_effect_ui->RefreshRoomOutputControllerLists();
    }
}

QListWidget* OpenRGB3DSpatialTab::zonesList() const
{
    return ui->objectCreatorTabPanel->zonesPanel()->zonesList();
}

QPushButton* OpenRGB3DSpatialTab::editZoneButton() const
{
    return ui->objectCreatorTabPanel->zonesPanel()->editZoneButton();
}

QPushButton* OpenRGB3DSpatialTab::deleteZoneButton() const
{
    return ui->objectCreatorTabPanel->zonesPanel()->deleteZoneButton();
}

QComboBox* OpenRGB3DSpatialTab::effectCategoryCombo() const
{
    return ui->effectLibraryPanel->categoryCombo();
}

QComboBox* OpenRGB3DSpatialTab::effectLibraryGameCombo() const
{
    return ui->effectLibraryPanel->gameCombo();
}

QLineEdit* OpenRGB3DSpatialTab::effectLibrarySearch() const
{
    return ui->effectLibraryPanel->searchEdit();
}

QListWidget* OpenRGB3DSpatialTab::effectLibraryList() const
{
    return ui->effectLibraryPanel->libraryList();
}

QListWidget* OpenRGB3DSpatialTab::effectStackList() const
{
    return ui->effectStackPanel->stackList();
}

QListWidget* OpenRGB3DSpatialTab::stackPresetsList() const
{
    return ui->effectStackPanel->presetsList();
}

QPushButton* OpenRGB3DSpatialTab::startAllEffectsButton() const
{
    return ui->effectStackPanel->startAllButton();
}

QPushButton* OpenRGB3DSpatialTab::stopAllEffectsButton() const
{
    return ui->effectStackPanel->stopAllButton();
}

QGroupBox* OpenRGB3DSpatialTab::effectConfigGroup() const
{
    return ui->effectGlobalSettingsPanel;
}

EffectGlobalSettingsPanel* OpenRGB3DSpatialTab::effectGlobalSettingsPanel() const
{
    return ui->effectGlobalSettingsPanel;
}

QLabel* OpenRGB3DSpatialTab::effectZoneLabel() const
{
    return ui->effectGlobalSettingsPanel->zoneLabel();
}

QComboBox* OpenRGB3DSpatialTab::effectZoneCombo() const
{
    return ui->effectGlobalSettingsPanel->zoneCombo();
}

QLabel* OpenRGB3DSpatialTab::originLabel() const
{
    return ui->effectGlobalSettingsPanel->originLabelWidget();
}

QComboBox* OpenRGB3DSpatialTab::effectOriginCombo() const
{
    return ui->effectGlobalSettingsPanel->originCombo();
}

QLabel* OpenRGB3DSpatialTab::effectBoundsLabel() const
{
    return ui->effectGlobalSettingsPanel->boundsLabel();
}

QComboBox* OpenRGB3DSpatialTab::effectBoundsCombo() const
{
    return ui->effectGlobalSettingsPanel->boundsCombo();
}

QLabel* OpenRGB3DSpatialTab::effectVolumeShapeLabel() const
{
    return ui->effectGlobalSettingsPanel->volumeShapeLabel();
}

QComboBox* OpenRGB3DSpatialTab::effectVolumeShapeCombo() const
{
    return ui->effectGlobalSettingsPanel->volumeShapeCombo();
}

QCheckBox* OpenRGB3DSpatialTab::gridSnapCheckbox() const
{
    return ui->gridSettingsPanel->gridSnapCheckbox();
}

QCheckBox* OpenRGB3DSpatialTab::rotateSnapCheckbox() const
{
    return ui->gridSettingsPanel->rotateSnapCheckbox();
}

QDoubleSpinBox* OpenRGB3DSpatialTab::gridScaleSpin() const
{
    return ui->gridSettingsPanel->gridScaleSpin();
}

QLabel* OpenRGB3DSpatialTab::selectionInfoLabel() const
{
    return ui->gridSettingsPanel->selectionInfoLabel();
}

QDoubleSpinBox* OpenRGB3DSpatialTab::roomWidthSpin() const
{
    return ui->gridSettingsPanel->roomWidthSpin();
}

QDoubleSpinBox* OpenRGB3DSpatialTab::roomDepthSpin() const
{
    return ui->gridSettingsPanel->roomDepthSpin();
}

QDoubleSpinBox* OpenRGB3DSpatialTab::roomHeightSpin() const
{
    return ui->gridSettingsPanel->roomHeightSpin();
}

QWidget* OpenRGB3DSpatialTab::effectControlsWidget() const
{
    return ui->effectControlsHostPanel;
}

QVBoxLayout* OpenRGB3DSpatialTab::effectControlsLayout() const
{
    return ui->effectControlsHostPanel->contentLayout();
}

QLabel* OpenRGB3DSpatialTab::objectCreatorStatusLabel() const
{
    return ui->objectCreatorTabPanel->statusLabel();
}

QListWidget* OpenRGB3DSpatialTab::customControllersList() const
{
    return ui->objectCreatorTabPanel->customControllersList();
}

QWidget* OpenRGB3DSpatialTab::customControllersEmptyLabel() const
{
    return ui->objectCreatorTabPanel->customControllersEmptyLabel();
}

QPushButton* OpenRGB3DSpatialTab::exportCustomControllerButton() const
{
    return ui->objectCreatorTabPanel->exportCustomControllerButton();
}

QPushButton* OpenRGB3DSpatialTab::editCustomControllerButton() const
{
    return ui->objectCreatorTabPanel->editCustomControllerButton();
}

QPushButton* OpenRGB3DSpatialTab::deleteCustomControllerButton() const
{
    return ui->objectCreatorTabPanel->deleteCustomControllerButton();
}

QListWidget* OpenRGB3DSpatialTab::referencePointsList() const
{
    return ui->objectCreatorTabPanel->referencePointsList();
}

QWidget* OpenRGB3DSpatialTab::refPointsEmptyLabel() const
{
    return ui->objectCreatorTabPanel->refPointsEmptyLabel();
}

QPushButton* OpenRGB3DSpatialTab::editReferencePointButton() const
{
    return ui->objectCreatorTabPanel->editReferencePointButton();
}

QPushButton* OpenRGB3DSpatialTab::removeRefPointButton() const
{
    return ui->objectCreatorTabPanel->removeRefPointButton();
}

QListWidget* OpenRGB3DSpatialTab::displayPlanesList() const
{
    return ui->objectCreatorTabPanel->displayPlanesList();
}

QWidget* OpenRGB3DSpatialTab::displayPlanesEmptyLabel() const
{
    return ui->objectCreatorTabPanel->displayPlanesEmptyLabel();
}

QListWidget* OpenRGB3DSpatialTab::scenePropsList() const
{
    return ui->objectCreatorTabPanel->scenePropsList();
}

QWidget* OpenRGB3DSpatialTab::scenePropsEmptyLabel() const
{
    return ui->objectCreatorTabPanel->scenePropsEmptyLabel();
}

QPushButton* OpenRGB3DSpatialTab::editScenePropButton() const
{
    return ui->objectCreatorTabPanel->editScenePropButton();
}

QPushButton* OpenRGB3DSpatialTab::removeScenePropButton() const
{
    return ui->objectCreatorTabPanel->removeScenePropButton();
}

QPushButton* OpenRGB3DSpatialTab::editDisplayPlaneButton() const
{
    return ui->objectCreatorTabPanel->editDisplayPlaneButton();
}

QPushButton* OpenRGB3DSpatialTab::removeDisplayPlaneButton() const
{
    return ui->objectCreatorTabPanel->removeDisplayPlaneButton();
}

QComboBox* OpenRGB3DSpatialTab::displayPlaneCaptureCombo() const
{
    return ui->objectCreatorTabPanel->displayPlaneCaptureCombo();
}

QPushButton* OpenRGB3DSpatialTab::displayPlaneCaptureRefreshButton() const
{
    return ui->objectCreatorTabPanel->displayPlaneCaptureRefreshButton();
}

SpatialControllerCardList* OpenRGB3DSpatialTab::availableControllerCards() const
{
    return ui->availableControllersPanel->cardList();
}

SpatialControllerCardList* OpenRGB3DSpatialTab::sceneControllerCards() const
{
    return ui->controllersInScenePanel->cardList();
}
