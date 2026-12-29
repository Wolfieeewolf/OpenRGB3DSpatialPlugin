// SPDX-License-Identifier: GPL-2.0-or-later

#include "OpenRGB3DSpatialTab.h"
#include "JsonFile.h"
#include "PluginCardSection.h"
#include "DeviceLedSender.h"
#include "EffectGlobalSettingsPanel.h"
#include "EffectListManager3D.h"
#include "ZoneGrid3D.h"
#include "ScreenMirror.h"
#include "FolderVolumeEffect.h"
#include "ScreenCaptureManager.h"
#include "ReactiveInputManager.h"
#include "PluginLog.h"
#include "PluginSettingsPaths.h"
#include "PluginUiUtils.h"
#include "EffectVolume3D.h"
#include "LEDViewport3D.h"
#include "ui_OpenRGB3DSpatialTab.h"
#include "EffectLayerDelegate.h"
#include "PluginCard.h"
#include "PluginChipButton.h"
#include "EffectPlacementSection.h"
#include "PluginTheme.h"
#include "EffectStackPanel.h"
#include <QAction>
#include <QMenu>
#include <QMessageBox>
#include <QInputDialog>
#include <QLineEdit>
#include <QScopedValueRollback>
#include <QElapsedTimer>
#include "Game/GameLightingBridge.h"
#include "Game/GameTelemetryBridge.h"
#include <QScrollArea>
#include <QSignalBlocker>
#include <QTimer>
#include <algorithm>
#include <system_error>
#include <QComboBox>
#include <QVariant>
#include <QListWidget>
#include <QVBoxLayout>

namespace
{
/** Nothing of the panel shows until its controls are all built. */
struct DeferEffectPanelMapping
{
    QScrollArea* scroll;
    QWidget*     panel;

    DeferEffectPanelMapping(QScrollArea* scroll_area, QWidget* controls)
        : scroll(scroll_area)
        , panel(controls)
    {
        panel->setAttribute(Qt::WA_DontShowOnScreen, true);
        scroll->setUpdatesEnabled(false);
    }

    ~DeferEffectPanelMapping()
    {
        panel->setAttribute(Qt::WA_DontShowOnScreen, false);
        scroll->setUpdatesEnabled(true);
    }

    DeferEffectPanelMapping(const DeferEffectPanelMapping&) = delete;
    DeferEffectPanelMapping& operator=(const DeferEffectPanelMapping&) = delete;
};
}

/** Picks the entry holding `data` without telling anyone. */
static void ShowChoice(QComboBox* combo, int data)
{
    const int index = combo->findData(data);
    if(index >= 0)
    {
        const QSignalBlocker block(combo);
        combo->setCurrentIndex(index);
    }
}

void OpenRGB3DSpatialTab::UpdateAudioPanelVisibility()
{
    const bool show = std::any_of(effect_stack.begin(), effect_stack.end(), [](const std::unique_ptr<EffectInstance3D>& layer) {
        return EffectListManager3D::get()->GetEffectInfo(layer->effect_class_name).category == "Audio"
               || (layer->effect && layer->effect->FollowsMusic());
    });
    ui->audioInputPanel->setVisible(show);
}

void OpenRGB3DSpatialTab::ShowLayers(int row)
{
    UpdateEffectStackList();
    {
        const QSignalBlocker block(effectStackList());
        effectStackList()->setCurrentRow(row);
    }
    effectStackSelectionChanged(row);
}

void OpenRGB3DSpatialTab::removeEffectFromStackClicked()
{
    const int row = effectStackList()->currentRow();
    if(!SelectedLayer())
    {
        return;
    }
    LoadStackEffectControls(nullptr);
    effect_stack.erase(effect_stack.begin() + row);
    if(effect_stack.empty())
    {
        /* The user emptied the stack: do not bring hidden layers back on save. */
        unavailable_stack_layers_.clear();
        if(effect_running)
        {
            stopEffectClicked();
        }
    }
    ShowLayers(std::min(row, (int)effect_stack.size() - 1));
    SetLayoutDirty();
    SyncScreenCaptureSession();
    SyncReactiveInputSession();
    ClearLayersInView();
    RefreshEffectDisplay();
}

QString OpenRGB3DSpatialTab::BlendModeName(BlendMode mode) const
{
    switch(mode)
    {
        case BlendMode::NO_BLEND: return tr("No Blend");
        case BlendMode::REPLACE:  return tr("Replace");
        case BlendMode::ADD:      return tr("Add");
        case BlendMode::MULTIPLY: return tr("Multiply");
        case BlendMode::SCREEN:   return tr("Screen");
        case BlendMode::MAX:      return tr("Max");
        case BlendMode::MIN:      return tr("Min");
    }
    return QString();
}

QString OpenRGB3DSpatialTab::BlendModeHelp(BlendMode mode) const
{
    switch(mode)
    {
        case BlendMode::NO_BLEND: return tr("covers the layers above it");
        case BlendMode::REPLACE:  return tr("same as No Blend");
        case BlendMode::ADD:      return tr("adds its light to the layers above it");
        case BlendMode::MULTIPLY: return tr("tints and darkens the layers above it");
        case BlendMode::SCREEN:   return tr("adds its light softly, without going too bright");
        case BlendMode::MAX:      return tr("the brighter of the two shows");
        case BlendMode::MIN:      return tr("the darker of the two shows");
    }
    return QString();
}

static float GridUnitsPerCm(const GridContext3D& grid)
{
    return 10.0f / std::max(grid.grid_scale_mm, 0.001f);
}

void OpenRGB3DSpatialTab::RefreshPlacement()
{
    const EffectInstance3D* instance = SelectedLayer();
    if(!instance)
    {
        return;
    }
    const int row = effectStackList()->currentRow();
    const GridContext3D grid = MakeRoomGridWithMappedLightsAnchor();
    const float cm = 1.0f / GridUnitsPerCm(grid);

    Vector3D centre{grid.center_x, grid.center_y, grid.center_z};
    Vector3D half{grid.width * 0.5f, grid.height * 0.5f, grid.depth * 0.5f};
    Rotation3D rot{0.0f, 0.0f, 0.0f};
    const EffectVolume3D* volume = viewport->ActiveEffectVolume();
    EffectVolume3D hidden_box;
    if(!instance->enabled && !volume)
    {
        /* A layer that is off has no box in the 3D view: read it from the effect. */
        hidden_box = EffectVolume3D::FromEffect(*instance->effect, grid, row);
        volume = &hidden_box;
    }
    const bool placed = instance->volume_tools_unlocked && volume && volume->stack_index == row;
    if(placed)
    {
        centre = volume->transform.position;
        half = volume->transform.scale;
        rot = volume->transform.rotation;
    }
    EffectPlacementSection::Box box;
    box.x_cm = (centre.x - grid.min_x) * cm;
    box.y_cm = (centre.y - grid.min_y) * cm;
    box.z_cm = (centre.z - grid.min_z) * cm;
    box.w_cm = half.x * 2.0f * cm;
    box.h_cm = half.y * 2.0f * cm;
    box.d_cm = half.z * 2.0f * cm;
    box.yaw = rot.y;
    box.pitch = rot.x;
    box.roll = rot.z;
    placement_->setRoomSize(grid.width * cm, grid.height * cm, grid.depth * cm);
    placement_->setBox(box, !placed);
}

void OpenRGB3DSpatialTab::PlacementBoxEdited()
{
    EffectInstance3D* layer = SelectedLayer();
    if(!layer)
    {
        return;
    }
    const int row = effectStackList()->currentRow();
    /* Read before placing: placing reseeds the box and refreshes these fields. */
    const EffectPlacementSection::Box box = placement_->box();
    if(!layer->volume_tools_unlocked)
    {
        stackLayerVolumeToolsUnlockedToggled(row, true);
    }
    const GridContext3D grid = MakeRoomGridWithMappedLightsAnchor();
    if(!layer->enabled && !viewport->ActiveEffectVolume())
    {
        /* Placing a layer that is off: show its box while it is being moved. */
        viewport->SelectEffectVolume(EffectVolume3D::FromEffect(*layer->effect, grid, row), grid);
    }
    EffectVolume3D* volume = viewport->ActiveEffectVolume();
    if(!volume || volume->stack_index != row)
    {
        return;
    }
    const float u = GridUnitsPerCm(grid);
    volume->transform.position = Vector3D{grid.min_x + (float)box.x_cm * u,
                                          grid.min_y + (float)box.y_cm * u,
                                          grid.min_z + (float)box.z_cm * u};
    volume->transform.scale = Vector3D{(float)box.w_cm * u * 0.5f, (float)box.h_cm * u * 0.5f, (float)box.d_cm * u * 0.5f};
    volume->transform.rotation = Rotation3D{(float)box.pitch, (float)box.yaw, (float)box.roll};
    viewportEffectVolumeChanged(row);
}

void OpenRGB3DSpatialTab::PlacementFillRoom()
{
    stackLayerVolumeToolsUnlockedToggled(effectStackList()->currentRow(), false);
}

void OpenRGB3DSpatialTab::PlacementPlaceBox()
{
    stackLayerVolumeToolsUnlockedToggled(effectStackList()->currentRow(), true);
}

void OpenRGB3DSpatialTab::PlacementFitToZone()
{
    const EffectInstance3D* layer = SelectedLayer();
    if(!layer)
    {
        return;
    }
    const GridContext3D grid = MakeRoomGridWithMappedLightsAnchor();
    const int zone_index = layer->zone_index;
    const std::unique_ptr<GridContext3D> zone = zone_index == -1
        ? nullptr
        : MakeZoneGrid(zone_manager.get(), controller_transforms, zone_index, ControllersUnderVirtuals(controller_transforms),
                       grid.grid_scale_mm);
    if(!zone)
    {
        /* All controllers (or no LEDs found): that's the whole room. */
        PlacementFillRoom();
        return;
    }
    const float cm = 1.0f / GridUnitsPerCm(grid);
    EffectPlacementSection::Box box;
    box.x_cm = (zone->center_x - grid.min_x) * cm;
    box.y_cm = (zone->center_y - grid.min_y) * cm;
    box.z_cm = (zone->center_z - grid.min_z) * cm;
    /* A strip has no thickness: keep the box at least 10 cm deep on every side. */
    box.w_cm = std::max(10.0f, zone->width * cm);
    box.h_cm = std::max(10.0f, zone->height * cm);
    box.d_cm = std::max(10.0f, zone->depth * cm);
    placement_->setBox(box, false);
    PlacementBoxEdited();
}

void OpenRGB3DSpatialTab::RefreshLayerCard()
{
    const EffectInstance3D* instance = SelectedLayer();
    if(!instance)
    {
        layer_card_->hide();
        return;
    }
    const EffectRegistration3D reg = EffectListManager3D::get()->GetEffectInfo(instance->effect_class_name);
    const QString category = QString::fromStdString(reg.category);
    layer_card_->setIcon(PluginTheme::MakeIcon(PluginTheme::IconForCategory(category), palette(), 20));
    layer_card_->setTitle(instance->zone_index == -1
                              ? QString::fromStdString(instance->GetEffectTypeName())
                              : tr("%1 (%2)").arg(QString::fromStdString(instance->GetEffectTypeName()),
                                                  ZoneTargetLabel(instance->zone_index)));
    const QString source = reg.game_label.empty() ? category : QString::fromStdString(reg.game_label);
    layer_card_->setSubtitle(source);

    int level = 0;
    QString text;
    if(!instance->enabled)
    {
        text = tr("Layer off");
    }
    else
    {
        if(current_effect_ui)
        {
            text = current_effect_ui->CardStatusText(level);
        }
        if(text.isEmpty())
        {
            text = effect_running ? tr("Running") : tr("Stopped");
            level = effect_running ? 1 : 0;
        }
        else if(!effect_running && level == 1)
        {
            /* Linked to its game or player, but no light shows it yet. */
            text = tr("%1, not started").arg(text);
            level = 2;
        }
    }
    layer_card_->setStatus(text, (PluginTheme::Status)std::clamp(level, 0, 3));
    const bool playing = effect_running && instance->enabled;
    layer_play_->setAction(playing ? PluginTheme::Icon::Stop : PluginTheme::Icon::Play, playing ? tr("Stop") : tr("Start"));
    layer_play_->setToolTip(playing ? tr("Stop playing. This stops every layer.")
                                    : tr("Play this effect, with every other layer that is ON."));
    layer_card_->show();
}

void OpenRGB3DSpatialTab::LayerPlayClicked()
{
    const EffectInstance3D* layer = SelectedLayer();
    if(!layer)
    {
        return;
    }
    if(effect_running && layer->enabled)
    {
        stopEffectClicked();
        return;
    }
    if(!layer->enabled)
    {
        effectStackToggleClicked(effectStackList()->currentRow());
    }
    if(!effect_running)
    {
        startEffectClicked();
    }
}

void OpenRGB3DSpatialTab::SyncLayerBoxInView()
{
    EffectInstance3D* layer = SelectedLayer();
    if(!layer || !layer->volume_tools_unlocked)
    {
        viewport->ClearEffectVolumeSelection();
        return;
    }
    const GridContext3D grid = MakeRoomGridWithMappedLightsAnchor();
    const EffectVolume3D box = EffectVolume3D::SeedUnlocked(*layer->effect, grid, effectStackList()->currentRow());
    if(layer->enabled)
    {
        viewport->SelectEffectVolume(box, grid);
    }
    else
    {
        viewport->ClearEffectVolumeSelection();
    }
}

void OpenRGB3DSpatialTab::ClearLayersInView()
{
    /* A refresh keeps the last picture when no remaining layer can draw one, so a layer that
       was just turned off or removed would stay in the 3D view. */
    viewport->ClearGpuRoomGridOverlayLayers();
}

void OpenRGB3DSpatialTab::effectStackToggleClicked(int row)
{
    if(row < 0 || row >= (int)effect_stack.size())
    {
        return;
    }
    effect_stack[(size_t)row]->enabled = !effect_stack[(size_t)row]->enabled;
    UpdateEffectStackList();
    SetLayoutDirty();

    /* Show the change at once, on the lights and in the 3D view. */
    SyncScreenCaptureSession();
    SyncReactiveInputSession();
    if(effect_running)
    {
        PrepareStackForPlayback();
        SyncEffectPlaybackTimer();
    }
    ClearLayersInView();
    RefreshEffectDisplay();
    if(row == effectStackList()->currentRow())
    {
        SyncLayerBoxInView();
        RefreshPlacement();
    }
}

void OpenRGB3DSpatialTab::effectStackBlendClicked(int row, const QPoint& global_pos)
{
    if(row < 0 || row >= (int)effect_stack.size())
    {
        return;
    }
    QMenu menu(effectStackList());
    const BlendMode current = effect_stack[(size_t)row]->blend_mode;
    for(BlendMode mode : {BlendMode::NO_BLEND, BlendMode::REPLACE, BlendMode::ADD, BlendMode::MULTIPLY,
                          BlendMode::SCREEN, BlendMode::MAX, BlendMode::MIN})
    {
        QAction* act = menu.addAction(tr("%1 – %2").arg(BlendModeName(mode), BlendModeHelp(mode)));
        act->setData((int)mode);
        act->setCheckable(true);
        act->setChecked(mode == current);
    }
    QAction* chosen = menu.exec(global_pos);
    if(!chosen || row >= (int)effect_stack.size())
    {
        return;
    }
    effect_stack[(size_t)row]->blend_mode = (BlendMode)chosen->data().toInt();
    UpdateEffectStackList();
    RefreshEffectDisplay();
    SetLayoutDirty();
}

void OpenRGB3DSpatialTab::effectStackContextMenu(const QPoint& pos)
{
    QListWidget* list = effectStackList();
    const int row = list->indexAt(pos).row();
    if(row < 0 || row >= (int)effect_stack.size())
    {
        return;
    }
    list->setCurrentRow(row);
    EffectInstance3D* instance = effect_stack[(size_t)row].get();

    QMenu menu(list);
    QAction* toggle = menu.addAction(instance->enabled ? tr("Turn layer off") : tr("Turn layer on"));
    QAction* blend = menu.addAction(tr("Blend…"));
    QAction* gizmo = menu.addAction(instance->volume_tools_unlocked ? tr("Light the whole room")
                                                                    : tr("Light a box in the room"));
    /* Same targets as the card's Zone box. */
    QMenu* zone_menu = menu.addMenu(tr("Zone"));
    {
        QComboBox targets;
        PopulateZoneTargetCombo(&targets, instance->zone_index);
        for(int i = 0; i < targets.count(); ++i)
        {
            const int value = targets.itemData(i).toInt();
            QAction* act = zone_menu->addAction(ZoneTargetLabel(value));
            act->setData(value);
            act->setCheckable(true);
            act->setChecked(value == instance->zone_index);
        }
    }
    menu.addSeparator();
    QAction* move_up = menu.addAction(tr("Move up"));
    move_up->setEnabled(row > 0);
    QAction* move_down = menu.addAction(tr("Move down"));
    move_down->setEnabled(row + 1 < (int)effect_stack.size());
    menu.addSeparator();
    QAction* remove = menu.addAction(tr("Remove layer"));
    const QPoint global_pos = list->viewport()->mapToGlobal(pos);
    QAction* chosen = menu.exec(global_pos);
    if(!chosen || row >= (int)effect_stack.size() || effect_stack[(size_t)row].get() != instance)
    {
        return;   /* a profile may have loaded while the menu was open */
    }
    if(chosen == toggle)
    {
        effectStackToggleClicked(row);
    }
    else if(chosen == blend)
    {
        effectStackBlendClicked(row, global_pos);
    }
    else if(chosen == gizmo)
    {
        stackLayerVolumeToolsUnlockedToggled(row, !instance->volume_tools_unlocked);
    }
    else if(chosen == move_up || chosen == move_down)
    {
        effectStackRowsMoved(row, chosen == move_up ? row - 1 : row + 1);
    }
    else if(chosen == remove)
    {
        removeEffectFromStackClicked();
    }
    else
    {
        effectZoneCombo()->setCurrentIndex(effectZoneCombo()->findData(chosen->data()));
    }
}

void OpenRGB3DSpatialTab::effectStackRowsMoved(int from, int to)
{
    if(from < 0 || to < 0 || from >= (int)effect_stack.size() || to >= (int)effect_stack.size() || from == to)
    {
        return;
    }
    std::unique_ptr<EffectInstance3D> moved = std::move(effect_stack[(size_t)from]);
    effect_stack.erase(effect_stack.begin() + from);
    effect_stack.insert(effect_stack.begin() + to, std::move(moved));

    /* Rebuild after the view has finished its own move. */
    QTimer::singleShot(0, this, [this, to]()
    {
        ShowLayers(std::min(to, (int)effect_stack.size() - 1));
        RefreshEffectDisplay();
        SetLayoutDirty();
    });
}

void OpenRGB3DSpatialTab::effectStackSelectionChanged(int)
{
    EffectInstance3D* layer = SelectedLayer();
    effectConfigGroup()->setVisible(layer != nullptr);
    effectZoneCombo()->setEnabled(layer != nullptr);
    if(layer)
    {
        ApplyStackOriginComboToEffect(layer->effect.get());   /* before a box is made around it */
    }
    SyncLayerBoxInView();
    LoadStackEffectControls(layer);
    ShowChoice(effectZoneCombo(), layer ? layer->zone_index : -1);
    UpdateAudioPanelVisibility();
    if(!layer)
    {
        return;
    }
    setStackLayerVolumeToolsChromeVisible(layer->volume_tools_unlocked);
    RefreshPlacement();
    /* Again a moment later: the view may not be ready at the first one. */
    RefreshRoomGridOverlayPreview();
    QTimer::singleShot(0, this, [this]() { RefreshRoomGridOverlayPreview(); });
}

void OpenRGB3DSpatialTab::stackLayerVolumeToolsUnlockedToggled(int stack_index, bool unlocked)
{
    if(stack_index < 0 || stack_index >= (int)effect_stack.size())
    {
        return;
    }
    EffectInstance3D& layer = *effect_stack[(size_t)stack_index];
    layer.volume_tools_unlocked = unlocked;
    layer.effect->SetVolumeToolsUnlocked(unlocked);
    if(&layer == SelectedLayer())
    {
        effectStackSelectionChanged(stack_index);
    }
    RefreshEffectDisplay();
    SetLayoutDirty();
}

void OpenRGB3DSpatialTab::viewportEffectVolumeChanged(int stack_index)
{
    if(stack_index < 0 || stack_index >= (int)effect_stack.size())
    {
        return;
    }
    EffectInstance3D* instance = effect_stack[(size_t)stack_index].get();
    EffectVolume3D* volume = viewport->ActiveEffectVolume();
    if(!volume || volume->stack_index != stack_index || !instance->volume_tools_unlocked)
    {
        return;
    }

    /* Live room grid — selection-time snapshot drifts after room resize / anchor. */
    GridContext3D grid = MakeRoomGridWithMappedLightsAnchor();
    viewport->SetEffectVolumeGrid(grid);

    volume->ApplyToEffect(*instance->effect, grid);

    /* While it is dragged the gizmo owns the box: reading it back from the effect would fight
       the turn, and the lights follow at 30 Hz. */
    if(!viewport->IsGizmoDragging())
    {
        viewport->SelectEffectVolume(EffectVolume3D::FromEffect(*instance->effect, grid, stack_index), grid);
        volume_gizmo_led_refresh_.invalidate();
        LayerSettingsChanged(*instance);
        RefreshPlacement();
    }
    else
    {
        if(!volume_gizmo_led_refresh_.isValid() || volume_gizmo_led_refresh_.elapsed() >= 33)
        {
            volume_gizmo_led_refresh_.start();
            RefreshEffectDisplay();
            /* Keep the Placement numbers moving with the box. */
            RefreshPlacement();
        }
    }
    viewport->update();
}

void OpenRGB3DSpatialTab::UpdateEffectStackList()
{
    /* Game listeners run only while a game (Minecraft) layer is in the stack. */
    bool wants_game = false;
    for(const std::unique_ptr<EffectInstance3D>& inst : effect_stack)
    {
        if(inst->effect_class_name.rfind("Minecraft", 0) == 0)
        {
            wants_game = true;
            break;
        }
    }
    GameTelemetryBridge::SetWanted(wants_game);

    int current_row = effectStackList()->currentRow();

    bool restore_signals = effectStackList()->blockSignals(true);
    effectStackList()->clear();

    for(unsigned int i = 0; i < effect_stack.size(); i++)
    {
        EffectInstance3D* instance = effect_stack[i].get();
        const QString display_name = QString::fromStdString(instance->GetEffectTypeName());
        const QString blend_name = BlendModeName(instance->blend_mode);

        QListWidgetItem* item = new QListWidgetItem(display_name);
        item->setData(EffectLayerDelegate::RoleEnabled, instance->enabled);
        item->setData(EffectLayerDelegate::RoleBlend, blend_name);
        item->setData(EffectLayerDelegate::RoleZone, ZoneTargetLabel(instance->zone_index));
        item->setToolTip(tr("%1 · %2\n%3: %4\n"
                            "ON / OFF (or Space) shows or hides this layer. Start and Stop play the effects. "
                            "− (or Delete) removes it. Drag, or Alt+Up / Alt+Down, to reorder. "
                            "Right-click for more.")
                             .arg(display_name, ZoneTargetLabel(instance->zone_index), blend_name,
                                  BlendModeHelp(instance->blend_mode)));
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled);
        effectStackList()->addItem(item);
    }

    if(current_row >= 0 && current_row < (int)effect_stack.size())
    {
        effectStackList()->setCurrentRow(current_row);
    }

    effectStackList()->blockSignals(restore_signals);
    ui->effectStackPanel->layersChanged();

    RefreshLayerCard();
}

void OpenRGB3DSpatialTab::LoadStackEffectControls(EffectInstance3D* instance)
{
    UpdateAudioPanelVisibility();

    const DeferEffectPanelMapping mapping_guard(ui->effectsDetailScroll, effectControlsWidget());

    if(current_effect_ui)
    {
        disconnect(current_effect_ui, nullptr, this, nullptr);
        current_effect_ui->DisconnectStackRoomOutputPanel();
        current_effect_ui = nullptr;
    }
    QLayoutItem* layout_item;
    while((layout_item = effectControlsLayout()->takeAt(0)) != nullptr)
    {
        if(QWidget* w = layout_item->widget())
        {
            w->hide();
            w->setParent(nullptr);
            w->deleteLater();
        }
        delete layout_item;
    }
    delete layer_quick_controls_.data();

    if(!instance)
    {
        effectControlsWidget()->setVisible(false);
        SyncStackRoomOutputPanel();
        RefreshLayerCard();
        return;
    }

    DisplayEffectInstanceDetails(instance);

    effectControlsWidget()->setVisible(true);
    if(current_effect_ui)
    {
        if(QWidget* quick = current_effect_ui->TakeQuickControls(layer_card_))
        {
            layer_quick_controls_ = quick;
            layer_card_->body()->insertWidget(0, quick);
        }
    }
    RefreshLayerCard();
    RefreshLayerTabs();
    /* Some effects show or hide tiles once their settings have loaded. */
    QTimer::singleShot(0, this, [this]() { RefreshLayerTabs(); });
}

/* The tiles on the card: sections not inside another (non-flat) section. */
static QList<PluginCardSection*> CardTiles(QWidget* root)
{
    QList<PluginCardSection*> tiles;
    for(PluginCardSection* section : root->findChildren<PluginCardSection*>())
    {
        if(section->isFlat())
        {
            continue;
        }
        bool nested = false;
        for(QWidget* w = section->parentWidget(); w && w != root; w = w->parentWidget())
        {
            PluginCardSection* outer = qobject_cast<PluginCardSection*>(w);
            if(outer && !outer->isFlat())
            {
                nested = true;
                break;
            }
        }
        if(!nested)
        {
            tiles.push_back(section);
        }
    }
    return tiles;
}

static QString TileTab(PluginCardSection* tile, const QString& first_tab)
{
    for(QWidget* w = tile; w; w = w->parentWidget())
    {
        if(PluginCardSection* section = qobject_cast<PluginCardSection*>(w))
        {
            if(!section->tab().isEmpty())
            {
                return section->tab();
            }
        }
    }
    return first_tab;
}

void OpenRGB3DSpatialTab::RefreshLayerTabs()
{
    PluginCardSection::TidyPanel(layer_card_);
    const QString first_tab = tr("Look");
    QStringList names;
    for(PluginCardSection* tile : CardTiles(layer_content_))
    {
        /* Count tiles the effect shows (not ones it hid, or that sit in a hidden panel). */
        bool shown = tile->isWanted();
        for(QWidget* w = tile->parentWidget(); shown && w && w != layer_content_; w = w->parentWidget())
        {
            PluginCardSection* section = qobject_cast<PluginCardSection*>(w);
            shown = section ? section->isWanted() : !w->isHidden();
        }
        const QString tab = TileTab(tile, first_tab);
        if(shown && !tile->isOnEveryTab() && !names.contains(tab))
        {
            names.push_back(tab);
        }
    }
    if(names.isEmpty())
    {
        names.push_back(first_tab);
    }
    if(layer_has_placement_)
    {
        names.push_back(tr("Placement"));
    }

    QStringList current;
    for(int i = 0; i < layer_tabs_->count(); ++i)
    {
        current.push_back(layer_tabs_->tabText(i));
    }
    if(current != names)
    {
        const QString keep = layer_tab_choice_;
        QSignalBlocker block(layer_tabs_);
        while(layer_tabs_->count() > 0)
        {
            layer_tabs_->removeTab(0);
        }
        for(const QString& name : names)
        {
            layer_tabs_->addTab(name);
        }
        layer_tabs_->setCurrentIndex(std::max(0, (int)names.indexOf(keep)));
    }
    ApplyLayerTab();
}

void OpenRGB3DSpatialTab::ApplyLayerTab()
{
    const QString tab = layer_tabs_->tabText(layer_tabs_->currentIndex());
    const bool placement = (tab == tr("Placement"));
    layer_content_->setVisible(!placement);
    placement_->setTabHidden(!placement);
    anchor_tile_->setTabHidden(!placement);
    for(PluginCardSection* tile : CardTiles(layer_content_))
    {
        tile->setTabHidden(placement || (!tile->isOnEveryTab() && TileTab(tile, tr("Look")) != tab));
    }
}

void OpenRGB3DSpatialTab::DisplayEffectInstanceDetails(EffectInstance3D* instance)
{
    const SpatialEffectSettingsLayout settings_layout =
        EffectListManager3D::get()->GetEffectInfo(instance->effect_class_name).settings_layout;
    SpatialEffect3D* ui_effect = EffectListManager3D::get()->CreateEffect(instance->effect_class_name);
    if(!ui_effect)
    {
        return;
    }
    QWidget* container = new QWidget(effectControlsWidget());
    QVBoxLayout* container_layout = new QVBoxLayout(container);
    container_layout->setContentsMargins(0, 0, 0, 0);
    container_layout->setSpacing(4);
    ui_effect->MountSettingsUi(container, settings_layout);
    effectControlsLayout()->addWidget(container);

    current_effect_ui = ui_effect;
    ui_effect->SetVolumeToolsUnlocked(instance->volume_tools_unlocked);
    if(ScreenMirror* screen_mirror = dynamic_cast<ScreenMirror*>(ui_effect))
    {
        connect(this, &OpenRGB3DSpatialTab::GridLayoutChanged, screen_mirror, &ScreenMirror::RefreshMonitorStatus);
        connect(screen_mirror, &ScreenMirror::DisplaysChanged, this, &OpenRGB3DSpatialTab::RefreshLayerTabs);
        QTimer::singleShot(200, screen_mirror, &ScreenMirror::RefreshMonitorStatus);
    }

    setStackLayerGlobalChromeVisible(settings_layout == SpatialEffectSettingsLayout::Full);
    if(instance->effect_class_name == "MovieSync")
    {
        setStackLayerGlobalChromeVisible(true);
        effectGlobalSettingsPanel()->setRoomOutputSectionVisible(false);
    }

    ui_effect->ApplySavedSettings(instance->effect->SaveSettings());
    ShowChoice(effectBoundsCombo(), ui_effect->GetEffectBoundsMode());
    ShowChoice(effectVolumeShapeCombo(), ui_effect->GetVolumeShape());
    ApplyStackOriginComboToEffect(ui_effect);

    connect(ui_effect, &SpatialEffect3D::ParametersChanged, this, [this, ui_effect]()
    {
        EffectInstance3D* layer = SelectedLayer();
        if(!layer || ui_effect != current_effect_ui || stack_settings_updating)
        {
            return;
        }
        const QScopedValueRollback<bool> updating(stack_settings_updating, true);
        layer->effect->ApplySavedSettings(ui_effect->SaveSettings());
        SetLayoutDirty();
        RefreshEffectDisplay();
        SyncEffectPlaybackTimer();   /* its FPS setting */
        UpdateAudioPanelVisibility(); /* it may follow the music */
    });

    effectControlsWidget()->updateGeometry();
    effectControlsWidget()->update();

    SyncStackRoomOutputPanel();
    SyncSpatialLightingSceneForUi();
}

void OpenRGB3DSpatialTab::setStackLayerGlobalChromeVisible(bool visible)
{
    layer_has_placement_ = visible;
    effectZoneLabel()->setVisible(visible);
    effectZoneCombo()->setVisible(visible);
    const bool anchored = visible && !(current_effect_ui && current_effect_ui->GetEffectInfo().keeps_own_origin);
    originLabel()->setVisible(anchored);
    effectOriginCombo()->setVisible(anchored);
    effectBoundsLabel()->setVisible(visible);
    placement_->setVolumeControlsVisible(visible);
    effectBoundsCombo()->setVisible(visible);
    const EffectInstance3D* layer = SelectedLayer();
    setStackLayerVolumeToolsChromeVisible(visible && layer && layer->volume_tools_unlocked);
    effectGlobalSettingsPanel()->setRoomOutputSectionVisible(
        visible && current_effect_ui && current_effect_ui->GetEffectInfo().show_room_output_control);
}

void OpenRGB3DSpatialTab::setStackLayerVolumeToolsChromeVisible(bool unlocked)
{
    effectVolumeShapeLabel()->setVisible(unlocked);
    effectVolumeShapeCombo()->setVisible(unlocked);
}

bool OpenRGB3DSpatialTab::PlaybackUsesScreenMirror() const
{
    return std::any_of(effect_stack.begin(), effect_stack.end(), [](const std::unique_ptr<EffectInstance3D>& layer) {
        return layer->enabled && layer->effect_class_name == "ScreenMirror";
    });
}

void OpenRGB3DSpatialTab::SyncScreenCaptureSession()
{
    ScreenCaptureManager::Instance().SetCaptureSessionActive(effect_running && PlaybackUsesScreenMirror());
}

void OpenRGB3DSpatialTab::SyncReactiveInputSession()
{
    ReactiveInputManager* mgr = ReactiveInputManager::instance();
    if(!mgr)
    {
        return;
    }
    /* Read only what the playing Reactive effects listen to (their Keyboard / Mouse / Gamepad ticks). */
    bool keyboard = false;
    bool mouse = false;
    bool gamepad = false;
    for(const std::unique_ptr<EffectInstance3D>& layer : effect_stack)
    {
        const FolderVolumeEffect* look = layer->enabled ? dynamic_cast<const FolderVolumeEffect*>(layer->effect.get()) : nullptr;
        if(const Presses* presses = look ? look->ShownPresses() : nullptr)
        {
            keyboard = keyboard || presses->ListensTo(ReactiveSourceKind::Keyboard);
            mouse = mouse || presses->ListensTo(ReactiveSourceKind::Mouse);
            gamepad = gamepad || presses->ListensTo(ReactiveSourceKind::Gamepad);
        }
    }
    mgr->setWantedKinds(keyboard, mouse, gamepad);

    const bool want = effect_running && mgr->isInputAllowed() && mgr->wantsAnyKind();
    if(want)
    {
        mgr->start();
    }
    else
    {
        mgr->stop();
    }
}

void OpenRGB3DSpatialTab::startEffectClicked()
{
    StartEffectPlayback(true);
}

void OpenRGB3DSpatialTab::TryResumeProfilePlayback()
{
    if(!resume_playback_pending_)
    {
        return;
    }
    if(effect_running || effect_stack.empty())
    {
        resume_playback_pending_ = false;
        return;
    }
    /* Devices may still be detecting: stay pending until they attach. */
    StartEffectPlayback(false);
}

void OpenRGB3DSpatialTab::PlayWhenGameStarts()
{
    bool wanted = GameLightingBridge::SnapshotAgeMs() != ~0ull;
    if(wanted)
    {
        wanted = std::any_of(effect_stack.begin(), effect_stack.end(),
                             [](const std::unique_ptr<EffectInstance3D>& layer)
                             { return layer->enabled && layer->effect_class_name == "GameWrapperCapture"; });
    }
    if(!wanted)
    {
        game_played_ = false;
        return;
    }
    /* Once per game: Stop during the game stays stopped. */
    if(!game_played_ && !DeviceLedSender::IsPaused())
    {
        game_played_ = effect_running || StartEffectPlayback(false);
    }
}

bool OpenRGB3DSpatialTab::StartEffectPlayback(bool interactive)
{
    auto warn = [this, interactive](const char* title, const char* text) {
        if(interactive)
        {
            QMessageBox::warning(this, title, text);
        }
    };

    if(controller_transforms.empty())
    {
        warn("No Controllers", "Please add controllers to the 3D scene before starting effects.");
        return false;
    }

    /* Bake Mapped lights hub at play start - fixed ref while controllers move through the field. */
    RefreshMappedLightsAnchor();

    if(effect_stack.empty())
    {
        warn("No Effects", "Add an effect to the stack before starting.");
        return false;
    }
    if(!PrepareStackForPlayback())
    {
        warn("No Enabled Effects", "Enable at least one effect in the stack before starting.");
        resume_playback_pending_ = false;
        return false;
    }
    if(!SetControllersToCustomMode())
    {
        warn("No Valid Controllers", "No controllers are available for effects.");
        return false;
    }

    effect_running = true;
    resume_playback_pending_ = false;
    effect_time = 0.0f;
    effect_elapsed.restart();
    viewport->SetEffectRenderOwnsScreenPreviewUploads(true);

    SyncEffectPlaybackTimer();
    UpdateStartStopAllButtons();
    SyncScreenCaptureSession();
    SyncReactiveInputSession();
    return true;
}

void OpenRGB3DSpatialTab::stopEffectClicked()
{
    const bool was_running = effect_running;
    effect_running = false;
    resume_playback_pending_ = false;
    viewport->SetEffectRenderOwnsScreenPreviewUploads(false);
    SyncScreenCaptureSession();
    SyncReactiveInputSession();
    effect_timer->stop();
    UpdateStartStopAllButtons();
    /* Black LEDs, then one still overlay picture. */
    if(was_running)
    {
        RenderEffectStack();
    }
    ShowDeviceColoursInView();
    RefreshRoomGridOverlayPreview();
    viewport->update();
}

void OpenRGB3DSpatialTab::UpdateStartStopAllButtons()
{
    startAllEffectsButton()->setEnabled(!effect_running);
    stopAllEffectsButton()->setEnabled(effect_running);
    RefreshLayerCard();
}

void OpenRGB3DSpatialTab::SyncEffectPlaybackTimer()
{
    if(!effect_running)
    {
        return;
    }

    unsigned int target_fps = 0;
    for(const std::unique_ptr<EffectInstance3D>& layer : effect_stack)
    {
        target_fps = std::max(target_fps, layer->GetEffectiveTargetFPS());
        /* Their picture changes with every frame of the screen or the game: at least 60. */
        if(layer->enabled && (layer->effect_class_name == "ScreenMirror" || layer->effect_class_name == "MinecraftRoomAmbilight"))
        {
            target_fps = std::max(target_fps, 60u);
        }
    }
    target_fps = target_fps == 0 ? 30 : std::min(target_fps, 240u);
    const int interval_ms = std::max(1, (int)(1000 / target_fps));
    if(effect_timer->isActive() && effect_timer->interval() == interval_ms)
    {
        return;
    }
    effect_timer->start(interval_ms);
}

void OpenRGB3DSpatialTab::effectTimerTimeout()
{
    if(!effect_running)
    {
        return;
    }
    /* OpenRGB is rescanning devices: they may be freed, so no frame touches them until the
       new list is attached (DeviceLedSender::Resume, queued after the rebuild). */
    if(DeviceLedSender::IsPaused())
    {
        return;
    }

    qint64 ms = effect_elapsed.isValid() ? effect_elapsed.restart() : 33;
    if(ms <= 0)
    {
        ms = 1;
    }
    /* A late frame moves as far as the time that passed, or slow playback would be slow motion. */
    effect_time += std::min((float)ms / 1000.0f, 0.25f);

    QElapsedTimer frame_timer;
    frame_timer.start();
    RenderEffectStack();
    GameTelemetryBridge::NoteLedFrameOutput((double)frame_timer.nsecsElapsed() / 1.0e6);
}

void OpenRGB3DSpatialTab::RebuildEffectStackFromJson(const nlohmann::json& effects_array)
{
    LoadStackEffectControls(nullptr);
    effect_stack.clear();
    unavailable_stack_layers_.clear();

    for(size_t i = 0; i < effects_array.size(); i++)
    {
        std::unique_ptr<EffectInstance3D> layer = EffectInstance3D::FromJson(effects_array[i]);
        if(layer->CreateEffect())
        {
            effect_stack.push_back(std::move(layer));
            continue;
        }
        LOG_WARNING("[OpenRGB3DSpatialPlugin] Stack layer not available (kept for saving): %s",
                    layer->effect_class_name.c_str());
        unavailable_stack_layers_.emplace_back(i, effects_array[i]);
    }
}

void OpenRGB3DSpatialTab::LoadStackPresets()
{
    stack_presets.clear();

    const filesystem::path presets_path = PluginSettingsPaths::PluginRoot(resource_manager);
    std::error_code exists_ec;
    if(!filesystem::is_directory(presets_path, exists_ec))
    {
        return;
    }

    std::error_code iter_ec;
    for(const filesystem::directory_entry& entry :
        filesystem::directory_iterator(presets_path, iter_ec))
    {
        if(iter_ec || !entry.is_regular_file() || !PluginSettingsPaths::IsStackPresetFile(entry.path()))
        {
            continue;
        }

        nlohmann::json j;
        std::string error;
        if(JsonFile::Read(entry.path(), &j, &error))
        {
            try
            {
                std::unique_ptr<StackPreset3D> preset = StackPreset3D::FromJson(j);
                if(preset)
                {
                    stack_presets.push_back(std::move(preset));
                }
            }
            catch(const std::exception& e)
            {
                error = e.what();
            }
        }
        if(!error.empty())
        {
            LOG_ERROR("[OpenRGB3DSpatialPlugin] Failed to load stack preset: %s - %s",
                      FilePaths::ToUtf8(entry.path()).c_str(), error.c_str());
        }
    }

    /* Directory order is arbitrary on Linux. */
    std::sort(stack_presets.begin(), stack_presets.end(),
              [](const std::unique_ptr<StackPreset3D>& a, const std::unique_ptr<StackPreset3D>& b) {
                  return a->name < b->name;
              });

    UpdateStackPresetsList();
}

void OpenRGB3DSpatialTab::SaveStackPresets()
{
    for(unsigned int i = 0; i < stack_presets.size(); i++)
    {
        const filesystem::path file_path =
            PluginSettingsPaths::StackPresetFile(resource_manager, stack_presets[i]->name);
        if(file_path.empty())
        {
            LOG_ERROR("[OpenRGB3DSpatialPlugin] Refusing unsafe stack preset name: %s",
                      stack_presets[i]->name.c_str());
            continue;
        }
        std::string error;
        if(!JsonFile::Write(file_path, stack_presets[i]->ToJson(), &error))
        {
            LOG_ERROR("[OpenRGB3DSpatialPlugin] Failed to write stack preset: %s - %s",
                      FilePaths::ToUtf8(file_path).c_str(), error.c_str());
        }
    }
}

void OpenRGB3DSpatialTab::UpdateStackPresetsList()
{
    int selected_row = stackPresetsList()->currentRow();
    stackPresetsList()->clear();

    for(unsigned int i = 0; i < stack_presets.size(); i++)
    {
        stackPresetsList()->addItem(QString::fromStdString(stack_presets[i]->name));
    }

    if(selected_row >= 0 && selected_row < stackPresetsList()->count())
    {
        stackPresetsList()->setCurrentRow(selected_row);
    }
}

void OpenRGB3DSpatialTab::saveStackPresetClicked()
{
    if(effect_stack.empty())
    {
        QMessageBox::information(this, "No Effects",
                                "Please add some effects to the stack before saving.");
        return;
    }

    bool ok;
    QString name = QInputDialog::getText(this, "Save Stack Preset",
                                        "Enter preset name:", QLineEdit::Normal,
                                        "", &ok);

    if(!ok || name.isEmpty())
    {
        return;
    }

    std::string preset_name = name.trimmed().toStdString();
    if(!FilePaths::IsLeaf(preset_name))
    {
        QMessageBox::warning(this, "Invalid Name",
                             "Preset name cannot contain path separators or '..'.");
        return;
    }

    for(unsigned int i = 0; i < stack_presets.size(); i++)
    {
        if(stack_presets[i]->name == preset_name)
        {
            QMessageBox::StandardButton reply = QMessageBox::question(this, "Overwrite Preset",
                "A preset with this name already exists. Overwrite?",
                QMessageBox::Yes | QMessageBox::No);

            if(reply == QMessageBox::Yes)
            {
                stack_presets.erase(stack_presets.begin() + i);
            }
            else
            {
                return;
            }
            break;
        }
    }

    std::unique_ptr<StackPreset3D> preset = StackPreset3D::CreateFromStack(preset_name, effect_stack);
    for(const std::pair<size_t, nlohmann::json>& missing : unavailable_stack_layers_)
    {
        if(std::unique_ptr<EffectInstance3D> kept = EffectInstance3D::FromJson(missing.second))
        {
            const size_t pos = std::min(missing.first, preset->effect_instances.size());
            preset->effect_instances.insert(preset->effect_instances.begin() + (std::ptrdiff_t)pos,
                                            std::move(kept));
        }
    }
    stack_presets.push_back(std::move(preset));

    SaveStackPresets();

    UpdateStackPresetsList();

    QMessageBox::information(this, "Success",
                            QString("Stack preset \"%1\" saved successfully!").arg(name));
}

void OpenRGB3DSpatialTab::loadStackPresetClicked()
{
    int current_row = stackPresetsList()->currentRow();

    if(current_row < 0 || current_row >= (int)stack_presets.size())
    {
        QMessageBox::information(this, "No Preset Selected",
                                "Please select a preset to load.");
        return;
    }

    StackPreset3D* preset = stack_presets[current_row].get();
    RebuildEffectStackFromJson(preset->ToJson()["effects"]);
    ShowLayers(effect_stack.empty() ? -1 : 0);
    if(effect_running)
    {
        if(PrepareStackForPlayback())
        {
            SyncEffectPlaybackTimer();
            SyncScreenCaptureSession();
        }
        else
        {
            stopEffectClicked();
        }
    }
    ClearLayersInView();
    RefreshEffectDisplay();

    SetLayoutDirty();

    QMessageBox::information(this, "Success",
                            QString("Stack preset \"%1\" loaded successfully!")
                            .arg(QString::fromStdString(preset->name)));
}

void OpenRGB3DSpatialTab::deleteStackPresetClicked()
{
    int current_row = stackPresetsList()->currentRow();

    if(current_row < 0 || current_row >= (int)stack_presets.size())
    {
        QMessageBox::information(this, "No Preset Selected",
                                "Please select a preset to delete.");
        return;
    }

    StackPreset3D* preset = stack_presets[current_row].get();
    QString preset_name = QString::fromStdString(preset->name);

    QMessageBox::StandardButton reply = QMessageBox::question(this, "Delete Preset",
        QString("Are you sure you want to delete the preset \"%1\"?").arg(preset_name),
        QMessageBox::Yes | QMessageBox::No);

    if(reply != QMessageBox::Yes)
    {
        return;
    }

    const filesystem::path file_path =
        PluginSettingsPaths::StackPresetFile(resource_manager, preset->name);
    if(!file_path.empty() && filesystem::exists(file_path))
    {
        std::error_code remove_ec;
        filesystem::remove(file_path, remove_ec);
    }

    stack_presets.erase(stack_presets.begin() + current_row);

    UpdateStackPresetsList();

    QMessageBox::information(this, "Success",
                            QString("Stack preset \"%1\" deleted successfully!").arg(preset_name));
}

static constexpr int kEffectProfileVersion = 9;

nlohmann::json OpenRGB3DSpatialTab::BuildEffectProfileJson() const
{
    nlohmann::json profile_json;
    profile_json["version"] = kEffectProfileVersion;

    nlohmann::json stack_json = nlohmann::json::array();
    for(const std::unique_ptr<EffectInstance3D>& layer : effect_stack)
    {
        stack_json.push_back(layer->ToJson());
    }
    /* Put layers whose effect is missing back at their saved positions, like OpenRGB keeps
       devices that are not currently connected. */
    for(const std::pair<size_t, nlohmann::json>& missing : unavailable_stack_layers_)
    {
        const size_t pos = std::min(missing.first, stack_json.size());
        stack_json.insert(stack_json.begin() + (nlohmann::json::difference_type)pos, missing.second);
    }
    profile_json["stack"] = stack_json;
    profile_json["playing"] = effect_running || resume_playback_pending_;
    profile_json["selected_stack_index"] = effectStackList()->currentRow();

    profile_json["spatial_anchor"] = effectOriginCombo()->currentData().toInt();

    return profile_json;
}

bool OpenRGB3DSpatialTab::ApplyEffectProfileJson(const nlohmann::json& profile_json)
{
    try
    {
        if(!profile_json.is_object())
        {
            LOG_ERROR("[OpenRGB3DSpatialPlugin] Effect profile root must be a JSON object");
            return false;
        }
        if(!profile_json.contains("version") || !profile_json["version"].is_number_integer())
        {
            LOG_ERROR("[OpenRGB3DSpatialPlugin] Effect profile missing version");
            return false;
        }
        const int version = profile_json["version"].get<int>();
        if(version != kEffectProfileVersion)
        {
            LOG_ERROR("[OpenRGB3DSpatialPlugin] Effect profile unsupported version %d (need %d)",
                      version, kEffectProfileVersion);
            return false;
        }
        if(!profile_json.contains("stack") || !profile_json["stack"].is_array())
        {
            LOG_ERROR("[OpenRGB3DSpatialPlugin] Effect profile missing stack array");
            return false;
        }

        RebuildEffectStackFromJson(profile_json["stack"]);

        /* Restore Spatial Anchor before selecting/seeding layers so Mapped lights
           is already on the combo when their controls and boxes are made. */
        if(profile_json.contains("spatial_anchor") && profile_json["spatial_anchor"].is_number_integer())
        {
            const int ref_data = profile_json["spatial_anchor"].get<int>();
            const int idx = effectOriginCombo()->findData(QVariant(ref_data));
            if(idx >= 0)
            {
                QSignalBlocker b(effectOriginCombo());
                effectOriginCombo()->setCurrentIndex(idx);
            }
            if(ref_data == kAnchorLights)
            {
                RefreshMappedLightsAnchor();
            }
        }

        int desired_index = -1;
        if(profile_json.contains("selected_stack_index"))
        {
            desired_index = profile_json["selected_stack_index"].get<int>();
        }
        if(desired_index < 0 || desired_index >= (int)effect_stack.size())
        {
            desired_index = effect_stack.empty() ? -1 : 0;
        }

        ShowLayers(desired_index);
        ClearLayersInView();
        viewport->RefreshScreenPreviews();

        resume_playback_pending_ = profile_json.contains("playing")
            && profile_json["playing"].is_boolean()
            && profile_json["playing"].get<bool>();

        return true;
    }
    catch(const std::exception& e)
    {
        LOG_ERROR("[OpenRGB3DSpatialPlugin] Failed to apply effect profile: %s", e.what());
        return false;
    }
}
