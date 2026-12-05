// SPDX-License-Identifier: GPL-2.0-or-later

#include "OpenRGB3DSpatialTab.h"
#include <QGridLayout>
#include <QFormLayout>
#include <QTabBar>
#include "PluginCardSection.h"
#include "DeviceLedSender.h"
#include "EffectGlobalSettingsPanel.h"
#include "EffectStackBlendRow.h"
#include "EffectListManager3D.h"
#include "ZoneGrid3D.h"
#include "ScreenMirror.h"
#include "Reactive.h"
#include "ScreenCaptureManager.h"
#include "ReactiveInputManager.h"
#include "PluginLog.h"
#include "PluginSettingsPaths.h"
#include "PluginUiUtils.h"
#include "EffectVolume3D.h"
#include "LEDViewport3D.h"
#include "ControllerLayout3D.h"
#include "ui_OpenRGB3DSpatialTab.h"
#include "EffectLayerDelegate.h"
#include "PluginCard.h"
#include "EffectPlacementSection.h"
#include "PluginTheme.h"
#include "EffectStackPanel.h"
#include <QAbstractItemView>
#include <QAction>
#include <QCheckBox>
#include <QFont>
#include <QFrame>
#include <QLabel>
#include <QHBoxLayout>
#include <QMenu>
#include <QSize>
#include <QMessageBox>
#include <QInputDialog>
#include <QLineEdit>
#include <QPointer>
#include <QElapsedTimer>
#include "Game/GameTelemetryBridge.h"
#include <QRegularExpression>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QTimer>
#include <QVBoxLayout>
#include <QFile>
#include <QTextStream>
#include <QSizePolicy>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <system_error>
#include <set>
#include <unordered_set>
#include <QComboBox>
#include <QVariant>

namespace
{
struct DeferEffectPanelMapping
{
    QPointer<QScrollArea> scroll;
    QPointer<QWidget> viewport;
    QPointer<QWidget> content;
    QPointer<QWidget> panel;
    bool applied_dont_show_on_screen = false;

    DeferEffectPanelMapping(QScrollArea* sa, QWidget* detail, QWidget* controls)
        : scroll(sa)
        , viewport(sa ? sa->viewport() : nullptr)
        , content(detail)
        , panel(controls)
    {
        if(panel && !panel->testAttribute(Qt::WA_DontShowOnScreen))
        {
            panel->setAttribute(Qt::WA_DontShowOnScreen, true);
            applied_dont_show_on_screen = true;
        }
        if(scroll)
        {
            scroll->setUpdatesEnabled(false);
        }
        if(viewport)
        {
            viewport->setUpdatesEnabled(false);
        }
        if(content)
        {
            content->setUpdatesEnabled(false);
        }
        if(panel)
        {
            panel->setUpdatesEnabled(false);
        }
    }

    ~DeferEffectPanelMapping()
    {
        if(panel)
        {
            panel->setUpdatesEnabled(true);
        }
        if(content)
        {
            content->setUpdatesEnabled(true);
        }
        if(viewport)
        {
            viewport->setUpdatesEnabled(true);
        }
        if(scroll)
        {
            scroll->setUpdatesEnabled(true);
        }
        if(applied_dont_show_on_screen && panel)
        {
            panel->setAttribute(Qt::WA_DontShowOnScreen, false);
        }
        if(panel)
        {
            panel->update();
        }
        if(scroll)
        {
            scroll->update();
        }
    }
};
}

void OpenRGB3DSpatialTab::removeEffectFromStackClicked()
{
    if(!effectStackList())
    {
        return;
    }
    int current_row = effectStackList()->currentRow();

    if(current_row < 0 || current_row >= (int)effect_stack.size())
    {
        return;
    }

    if(effectStackList()->currentRow() == current_row)
    {
        LoadStackEffectControls(nullptr);
    }

    effect_stack.erase(effect_stack.begin() + current_row);

    if(effect_stack.empty())
    {
        /* The user emptied the stack: do not bring hidden layers back on save. */
        unavailable_stack_layers_.clear();
        if(effect_running)
        {
            stopEffectClicked();
        }
        if(effectConfigGroup())
        {
            effectConfigGroup()->setVisible(false);
        }
    }

    UpdateEffectStackList();

    if(effect_stack.empty())
    {
        /* UpdateEffectStackList blocks signals while clearing, so currentRow(-1)
           alone may not emit — always run the empty-selection path to drop the
           volume highlight and black out the grid. */
        if(effectStackList())
        {
            QSignalBlocker blocker(effectStackList());
            effectStackList()->setCurrentRow(-1);
        }
        effectStackSelectionChanged(-1);
    }
    else
    {
        int new_row = std::min(current_row, (int)effect_stack.size() - 1);
        effectStackList()->setCurrentRow(new_row);
        effectStackSelectionChanged(new_row);
    }

    SetLayoutDirty();

    RenderEffectStack();
}

void OpenRGB3DSpatialTab::effectStackItemDoubleClicked(QListWidgetItem*)
{
    if(!effectStackList())
    {
        return;
    }
    int current_row = effectStackList()->currentRow();

    if(current_row < 0 || current_row >= (int)effect_stack.size())
    {
        return;
    }

    EffectInstance3D* instance = effect_stack[current_row].get();
    instance->enabled = !instance->enabled;

    UpdateEffectStackList();
    effectStackList()->setCurrentRow(current_row);
    SetLayoutDirty();
}

QString OpenRGB3DSpatialTab::BlendModeName(BlendMode mode) const
{
    /* Same names as EffectStackBlendRow; that combo only exists while a layer is selected. */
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

namespace
{
float GridUnitsPerCm(const GridContext3D& grid)
{
    return 10.0f / std::max(grid.grid_scale_mm, 0.001f);
}
}

void OpenRGB3DSpatialTab::RefreshPlacement()
{
    if(!placement_ || !effectStackList())
    {
        return;
    }
    const int row = effectStackList()->currentRow();
    if(row < 0 || row >= (int)effect_stack.size() || !effect_stack[(size_t)row])
    {
        return;
    }
    const EffectInstance3D* instance = effect_stack[(size_t)row].get();
    const GridContext3D grid = MakeRoomGridWithMappedLightsAnchor();
    const float cm = 1.0f / GridUnitsPerCm(grid);

    Vector3D centre{grid.center_x, grid.center_y, grid.center_z};
    Vector3D half{grid.width * 0.5f, grid.height * 0.5f, grid.depth * 0.5f};
    Rotation3D rot{0.0f, 0.0f, 0.0f};
    const EffectVolume3D* volume = viewport ? viewport->ActiveEffectVolume() : nullptr;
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
    if(!placement_ || !viewport || !effectStackList())
    {
        return;
    }
    const int row = effectStackList()->currentRow();
    if(row < 0 || row >= (int)effect_stack.size() || !effect_stack[(size_t)row] || !effect_stack[(size_t)row]->effect)
    {
        return;
    }
    /* Read before placing: placing reseeds the box and refreshes these fields. */
    const EffectPlacementSection::Box box = placement_->box();
    if(!effect_stack[(size_t)row]->volume_tools_unlocked)
    {
        stackLayerVolumeToolsUnlockedToggled(row, true);
    }
    EffectVolume3D* volume = viewport->ActiveEffectVolume();
    if(!volume || volume->stack_index != row)
    {
        return;
    }
    const GridContext3D grid = MakeRoomGridWithMappedLightsAnchor();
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
    const int row = effectStackList() ? effectStackList()->currentRow() : -1;
    if(row >= 0 && row < (int)effect_stack.size())
    {
        stackLayerVolumeToolsUnlockedToggled(row, false);
    }
}

void OpenRGB3DSpatialTab::PlacementPlaceBox()
{
    const int row = effectStackList() ? effectStackList()->currentRow() : -1;
    if(row >= 0 && row < (int)effect_stack.size())
    {
        stackLayerVolumeToolsUnlockedToggled(row, true);
    }
    RefreshPlacement();
}

void OpenRGB3DSpatialTab::PlacementFitToZone()
{
    if(!placement_ || !effectStackList())
    {
        return;
    }
    const int row = effectStackList()->currentRow();
    if(row < 0 || row >= (int)effect_stack.size() || !effect_stack[(size_t)row])
    {
        return;
    }
    const GridContext3D grid = MakeRoomGridWithMappedLightsAnchor();
    std::unique_ptr<GridContext3D> zone_room;
    std::unique_ptr<GridContext3D> zone_world;
    if(effect_stack[(size_t)row]->zone_index == -1
       || !TryMakeZoneGridContextPair(zone_manager.get(), controller_transforms, effect_stack[(size_t)row]->zone_index,
                                      nullptr, true, grid.grid_scale_mm, grid.grid_scale_mm, zone_room, zone_world)
       || !zone_room)
    {
        /* All controllers (or no LEDs found): that's the whole room. */
        PlacementFillRoom();
        return;
    }
    const float cm = 1.0f / GridUnitsPerCm(grid);
    EffectPlacementSection::Box box;
    box.x_cm = (zone_room->center_x - grid.min_x) * cm;
    box.y_cm = (zone_room->center_y - grid.min_y) * cm;
    box.z_cm = (zone_room->center_z - grid.min_z) * cm;
    /* A strip has no thickness: keep the box at least 10 cm deep on every side. */
    box.w_cm = std::max(10.0f, zone_room->width * cm);
    box.h_cm = std::max(10.0f, zone_room->height * cm);
    box.d_cm = std::max(10.0f, zone_room->depth * cm);
    placement_->setBox(box, false);
    PlacementBoxEdited();
}

void OpenRGB3DSpatialTab::RefreshLayerCard()
{
    if(!layer_card_)
    {
        return;
    }
    const int row = effectStackList() ? effectStackList()->currentRow() : -1;
    if(row < 0 || row >= (int)effect_stack.size() || !effect_stack[(size_t)row])
    {
        layer_card_->hide();
        return;
    }
    EffectInstance3D* instance = effect_stack[(size_t)row].get();
    const EffectRegistration3D reg = EffectListManager3D::get()->GetEffectInfo(instance->effect_class_name);
    const QString category = QString::fromStdString(reg.category);
    layer_card_->setIcon(PluginTheme::MakeIcon(PluginTheme::IconForCategory(category), palette(), 20));
    layer_card_->setTitle(QString::fromStdString(instance->GetLayerName()));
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
    }
    layer_card_->setStatus(text, (PluginTheme::Status)std::clamp(level, 0, 3));
    layer_card_->show();
}

void OpenRGB3DSpatialTab::effectStackEyeClicked(int row)
{
    if(!effectStackList() || row < 0 || row >= (int)effect_stack.size())
    {
        return;
    }
    effect_stack[(size_t)row]->enabled = !effect_stack[(size_t)row]->enabled;
    const int selected = effectStackList()->currentRow();
    UpdateEffectStackList();
    if(selected >= 0)
    {
        QSignalBlocker blocker(effectStackList());
        effectStackList()->setCurrentRow(selected);
    }
    SetLayoutDirty();
}

void OpenRGB3DSpatialTab::effectStackBlendClicked(int row, const QPoint& global_pos)
{
    if(!effectStackList() || !stack_effect_blend_combo || row < 0 || row >= (int)effect_stack.size())
    {
        return;
    }
    QMenu menu(effectStackList());
    menu.setToolTipsVisible(true);
    const int current = (int)effect_stack[(size_t)row]->blend_mode;
    for(int i = 0; i < stack_effect_blend_combo->count(); i++)
    {
        QAction* act = menu.addAction(stack_effect_blend_combo->itemText(i));
        act->setData(stack_effect_blend_combo->itemData(i));
        act->setToolTip(stack_effect_blend_combo->itemData(i, Qt::ToolTipRole).toString());
        act->setCheckable(true);
        act->setChecked(stack_effect_blend_combo->itemData(i).toInt() == current);
    }
    QAction* chosen = menu.exec(global_pos);
    if(!chosen || row >= (int)effect_stack.size())
    {
        return;
    }
    effect_stack[(size_t)row]->blend_mode = (BlendMode)chosen->data().toInt();
    const int selected = effectStackList()->currentRow();
    if(selected == row)
    {
        QSignalBlocker blocker(stack_effect_blend_combo);
        stack_effect_blend_combo->setCurrentIndex(stack_effect_blend_combo->findData(chosen->data()));
    }
    UpdateEffectStackList();
    if(selected >= 0)
    {
        QSignalBlocker blocker(effectStackList());
        effectStackList()->setCurrentRow(selected);
    }
    SetLayoutDirty();
}

void OpenRGB3DSpatialTab::effectStackContextMenu(const QPoint& pos)
{
    QListWidget* list = effectStackList();
    if(!list)
    {
        return;
    }
    QListWidgetItem* item = list->itemAt(pos);
    if(!item)
    {
        return;
    }
    const int row = list->row(item);
    if(row < 0 || row >= (int)effect_stack.size())
    {
        return;
    }
    if(list->currentRow() != row)
    {
        list->setCurrentRow(row);
    }
    EffectInstance3D* instance = effect_stack[(size_t)row].get();

    QMenu menu(list);
    QAction* toggle = menu.addAction(instance->enabled ? tr("Turn off") : tr("Turn on"));
    QAction* blend = menu.addAction(tr("Blend…"));
    QAction* gizmo = menu.addAction(instance->volume_tools_unlocked ? tr("Light the whole room")
                                                                    : tr("Light a box in the room"));
    menu.addSeparator();
    QAction* remove = menu.addAction(tr("Remove layer"));
    const QPoint global_pos = list->viewport()->mapToGlobal(pos);
    QAction* chosen = menu.exec(global_pos);
    if(chosen == toggle)
    {
        effectStackEyeClicked(row);
    }
    else if(chosen == blend)
    {
        effectStackBlendClicked(row, global_pos);
    }
    else if(chosen == gizmo)
    {
        stackLayerVolumeToolsUnlockedToggled(row, !instance->volume_tools_unlocked);
        UpdateEffectStackList();
        QSignalBlocker blocker(list);
        list->setCurrentRow(row);
    }
    else if(chosen == remove)
    {
        removeEffectFromStackClicked();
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
        UpdateEffectStackList();
        if(effectStackList())
        {
            QSignalBlocker blocker(effectStackList());
            effectStackList()->setCurrentRow(to);
        }
        last_stack_selection_index = -1;
        effectStackSelectionChanged(to);
        SetLayoutDirty();
    });
}

void OpenRGB3DSpatialTab::effectStackSelectionChanged(int index)
{
    if(!effectStackList())
    {
        return;
    }
    if(index < 0 || index >= (int)effect_stack.size())
    {
        last_stack_selection_index = -1;
        if(effectConfigGroup())
        {
            effectConfigGroup()->setVisible(false);
        }
        if(stackEffectTypeCombo())
        {
            stackEffectTypeCombo()->setEnabled(false);
        }
        if(stackEffectZoneCombo())
        {
            stackEffectZoneCombo()->setEnabled(false);
        }
        if(stack_effect_blend_combo)
        {
            stack_effect_blend_combo->setEnabled(false);
        }
        if(effectZoneCombo())
        {
            effectZoneCombo()->setEnabled(false);
        }
        LoadStackEffectControls(nullptr);

        if(effectCombo())
        {
            QSignalBlocker combo_blocker(effectCombo());
            if(effectCombo()->count() > 0)
            {
                effectCombo()->setCurrentIndex(-1);
            }
        }

        if(start_effect_button)
        {
            disconnect(start_effect_button, nullptr, this, nullptr);
            start_effect_button = nullptr;
        }
        if(stop_effect_button)
        {
            disconnect(stop_effect_button, nullptr, this, nullptr);
            stop_effect_button = nullptr;
        }
        current_effect_ui = nullptr;
        UpdateEffectCombo();
        if(effectZoneCombo())
        {
            QSignalBlocker blocker(effectZoneCombo());
            effectZoneCombo()->setCurrentIndex(0);
        }
        UpdateAudioPanelVisibility();
        UpdateEffectStackRowSelectorVisibility();
        if(viewport)
        {
            viewport->ClearEffectVolumeSelection();
        }
        return;
    }

    if(effectConfigGroup())
    {
        effectConfigGroup()->setVisible(true);
    }
    if(stackEffectTypeCombo())
    {
        stackEffectTypeCombo()->setEnabled(true);
    }
    if(stackEffectZoneCombo())
    {
        stackEffectZoneCombo()->setEnabled(true);
    }
    if(stack_effect_blend_combo)
    {
        stack_effect_blend_combo->setEnabled(true);
    }
    if(effectZoneCombo())
    {
        effectZoneCombo()->setEnabled(true);
    }

    EffectInstance3D* instance = effect_stack[index].get();
    if(!instance)
    {
        return;
    }
    last_stack_selection_index = index;

    QSignalBlocker type_blocker(stackEffectTypeCombo() ? stackEffectTypeCombo() : nullptr);
    QSignalBlocker zone_blocker(stackEffectZoneCombo() ? stackEffectZoneCombo() : nullptr);
    QSignalBlocker blend_blocker(stack_effect_blend_combo ? stack_effect_blend_combo : nullptr);

    if(stackEffectTypeCombo())
    {
        if(!instance->effect_class_name.empty())
        {
            QString class_name = QString::fromStdString(instance->effect_class_name);
            int type_index = stackEffectTypeCombo()->findData(class_name);
            if(type_index >= 0)
            {
                stackEffectTypeCombo()->setCurrentIndex(type_index);
            }
            else
            {
                stackEffectTypeCombo()->setCurrentIndex(0);
            }
        }
        else
        {
            stackEffectTypeCombo()->setCurrentIndex(0);
        }
    }

    UpdateStackEffectZoneCombo();
    if(stackEffectZoneCombo())
    {
        int zone_index = stackEffectZoneCombo()->findData(instance->zone_index);
        if(zone_index >= 0)
        {
            stackEffectZoneCombo()->setCurrentIndex(zone_index);
        }
        else
        {
            stackEffectZoneCombo()->setCurrentIndex(0);
        }
    }

    if(stack_effect_blend_combo)
    {
        int blend_index = stack_effect_blend_combo->findData((int)instance->blend_mode);
        if(blend_index >= 0)
        {
            stack_effect_blend_combo->setCurrentIndex(blend_index);
        }
        else
        {
            stack_effect_blend_combo->setCurrentIndex(0);
        }
    }

    LoadStackEffectControls(instance);

    if(effectZoneCombo())
    {
        QSignalBlocker blocker(effectZoneCombo());
        int zone_combo_index = effectZoneCombo()->findData(instance->zone_index);
        if(zone_combo_index >= 0)
        {
            effectZoneCombo()->setCurrentIndex(zone_combo_index);
        }
    }

    if(effectCombo())
    {
        QSignalBlocker combo_blocker(effectCombo());
        if(index >= 0 && index < effectCombo()->count())
        {
            effectCombo()->setCurrentIndex(index);
        }
    }

    UpdateEffectCombo();
    UpdateAudioPanelVisibility();
    UpdateEffectStackRowSelectorVisibility();

    if(viewport && instance->effect)
    {
        /* Stack Spatial Anchor must land on the effect before SeedUnlocked, or the
           volume bakes Room box center until the user toggles the combo. */
        ApplyStackOriginComboToEffect(instance->effect.get());
        GridContext3D grid = MakeRoomGridWithMappedLightsAnchor();
        instance->effect->SetVolumeToolsUnlocked(instance->volume_tools_unlocked);
        if(instance->volume_tools_unlocked)
        {
            const bool seed_fresh = !instance->effect->HasVolumeWorldOrigin();
            EffectVolume3D volume = EffectVolume3D::SeedUnlocked(*instance->effect, grid, index);
            if(seed_fresh)
            {
                if(instance->saved_settings)
                {
                    *instance->saved_settings = instance->effect->SaveSettings();
                }
                else
                {
                    instance->saved_settings =
                        std::make_unique<nlohmann::json>(instance->effect->SaveSettings());
                }
                if(current_effect_ui && current_effect_ui != instance->effect.get())
                {
                    stack_settings_updating = true;
                    current_effect_ui->LoadSettings(*instance->saved_settings);
                    current_effect_ui->SetVolumeToolsUnlocked(true);
                    stack_settings_updating = false;
                }
            }
            viewport->SelectEffectVolume(volume, grid);
        }
        else
        {
            viewport->ClearEffectVolumeSelection();
        }
    }
    else if(viewport)
    {
        viewport->ClearEffectVolumeSelection();
    }
    setStackLayerVolumeToolsChromeVisible(instance->volume_tools_unlocked);
    RefreshPlacement();
    /* Overlay preview must not wait for Start — bake atlas while idle.
       Also defer one tick: Host GL / volume pool may not be warm on first select. */
    RefreshRoomGridOverlayPreview();
    QTimer::singleShot(0, this, [this]() { RefreshRoomGridOverlayPreview(); });
}

void OpenRGB3DSpatialTab::stackLayerVolumeToolsUnlockedToggled(int stack_index, bool unlocked)
{
    if(stack_index < 0 || stack_index >= (int)effect_stack.size())
    {
        return;
    }
    EffectInstance3D* instance = effect_stack[(size_t)stack_index].get();
    if(!instance)
    {
        return;
    }
    instance->volume_tools_unlocked = unlocked;
    if(instance->effect)
    {
        instance->effect->SetVolumeToolsUnlocked(unlocked);
    }
    SetLayoutDirty();
    if(effectStackList() && effectStackList()->currentRow() == stack_index)
    {
        effectStackSelectionChanged(stack_index);
    }
    if(viewport)
    {
        viewport->UpdateColors();
        viewport->update();
    }
}

void OpenRGB3DSpatialTab::viewportEffectVolumeChanged(int stack_index)
{
    if(!viewport || stack_index < 0 || stack_index >= (int)effect_stack.size())
    {
        return;
    }
    EffectInstance3D* instance = effect_stack[(size_t)stack_index].get();
    EffectVolume3D* volume = viewport->ActiveEffectVolume();
    if(!instance || !instance->effect || !volume)
    {
        return;
    }
    if(volume->stack_index != stack_index)
    {
        return;
    }
    if(!instance->volume_tools_unlocked)
    {
        return;
    }

    /* Live room grid — selection-time snapshot drifts after room resize / anchor. */
    GridContext3D grid = MakeRoomGridWithMappedLightsAnchor();
    viewport->SetEffectVolumeGrid(grid);

    volume->ApplyToEffect(*instance->effect, grid);
    instance->effect->SetVolumeToolsUnlocked(true);

    const bool dragging = viewport->IsGizmoDragging();
    /* While dragging the gizmo owns the transform — skip SaveSettings, FromEffect
       round-trip (that stomped rotation mid-gesture), and full LED re-eval every move. */
    if(!dragging)
    {
        if(instance->saved_settings)
        {
            *instance->saved_settings = instance->effect->SaveSettings();
        }
        else
        {
            instance->saved_settings = std::make_unique<nlohmann::json>(instance->effect->SaveSettings());
        }

        EffectVolume3D synced = EffectVolume3D::FromEffect(*instance->effect, grid, stack_index);
        volume->transform = synced.transform;
        volume->shear_xy = synced.shear_xy;
        volume->shear_xz = synced.shear_xz;
        volume->shear_yz = synced.shear_yz;
        volume->shape = synced.shape;
        volume->stack_index = synced.stack_index;

        /* Guard panel LoadSettings so slider signals cannot nest ParametersChanged
           back into this handler / RefreshEffectDisplay. */
        stack_settings_updating = true;
        if(current_effect_ui && current_effect_ui != instance->effect.get())
        {
            if(!instance->saved_settings)
            {
                instance->saved_settings = std::make_unique<nlohmann::json>(instance->effect->SaveSettings());
            }
            current_effect_ui->LoadSettings(*instance->saved_settings);
            current_effect_ui->SetVolumeToolsUnlocked(true);
        }
        stack_settings_updating = false;
        viewport->SelectEffectVolume(*volume, grid);
        SetLayoutDirty();

        volume_gizmo_led_refresh_.invalidate();
        RefreshEffectDisplay();
        RefreshPlacement();
    }
    else
    {
        /* ~30 Hz LED follow so rotate/move stay smooth; wireframe already tracks the gizmo. */
        if(!volume_gizmo_led_refresh_.isValid())
        {
            volume_gizmo_led_refresh_.start();
            RefreshEffectDisplay();
        }
        else if(volume_gizmo_led_refresh_.elapsed() >= 33)
        {
            volume_gizmo_led_refresh_.restart();
            RefreshEffectDisplay();
            /* Keep the Placement numbers moving with the box. */
            RefreshPlacement();
        }
    }
    viewport->update();
}

void OpenRGB3DSpatialTab::stackEffectTypeChanged(int)
{
    if(!effectStackList() || !stackEffectTypeCombo())
    {
        return;
    }
    int current_row = effectStackList()->currentRow();
    if(current_row < 0 || current_row >= (int)effect_stack.size())
    {
        return;
    }

    EffectInstance3D* instance = effect_stack[current_row].get();
    QString class_name = stackEffectTypeCombo()->currentData().toString();
    QString ui_name = stackEffectTypeCombo()->currentText();

    if(class_name.isEmpty())
    {
        instance->effect.reset();
        instance->saved_settings.reset();
        instance->effect_class_name = "";
        instance->name = "None";

        UpdateEffectStackList();
        LoadStackEffectControls(instance);
        SetLayoutDirty();
        UpdateAudioPanelVisibility();
        return;
    }

    instance->effect.reset();
    instance->saved_settings.reset();
    instance->effect_class_name = class_name.toStdString();
    instance->name              = ui_name.toStdString();

    UpdateEffectStackList();
    LoadStackEffectControls(instance);
    SetLayoutDirty();
    UpdateAudioPanelVisibility();
}

void OpenRGB3DSpatialTab::stackEffectZoneChanged(int)
{
    if(!effectStackList() || !stackEffectZoneCombo())
    {
        return;
    }
    int current_row = effectStackList()->currentRow();
    if(current_row < 0 || current_row >= (int)effect_stack.size())
    {
        return;
    }

    EffectInstance3D* instance = effect_stack[current_row].get();
    instance->zone_index = stackEffectZoneCombo()->currentData().toInt();

    UpdateEffectStackList();
    SetLayoutDirty();
}

void OpenRGB3DSpatialTab::stackEffectBlendChanged(int)
{
    if(!stack_effect_blend_combo || !effectStackList())
    {
        return;
    }
    int current_row = effectStackList()->currentRow();
    if(current_row < 0 || current_row >= (int)effect_stack.size())
    {
        return;
    }

    EffectInstance3D* instance = effect_stack[current_row].get();
    instance->blend_mode = (BlendMode)stack_effect_blend_combo->currentData().toInt();

    UpdateEffectStackList();
    SetLayoutDirty();
}

void OpenRGB3DSpatialTab::UpdateEffectStackList()
{
    /* Game listeners run only while a game (Minecraft) layer is in the stack. */
    bool wants_game = false;
    for(const std::unique_ptr<EffectInstance3D>& inst : effect_stack)
    {
        if(inst && inst->effect_class_name.rfind("Minecraft", 0) == 0)
        {
            wants_game = true;
            break;
        }
    }
    GameTelemetryBridge::SetWanted(wants_game);

    if(!effectStackList())
    {
        return;
    }
    int current_row = effectStackList()->currentRow();

    bool restore_signals = effectStackList()->blockSignals(true);
    effectStackList()->clear();

    for(unsigned int i = 0; i < effect_stack.size(); i++)
    {
        EffectInstance3D* instance = effect_stack[i].get();
        const QString display_name = QString::fromStdString(instance->GetLayerName());
        const QString blend_name = BlendModeName(instance->blend_mode);
        const QString category = QString::fromStdString(
            EffectListManager3D::get()->GetEffectInfo(instance->effect_class_name).category);

        QListWidgetItem* item = new QListWidgetItem(display_name);
        item->setData(EffectLayerDelegate::RoleEnabled, instance->enabled);
        item->setData(EffectLayerDelegate::RoleBlend, blend_name);
        item->setData(EffectLayerDelegate::RoleCategory, category);
        item->setData(EffectLayerDelegate::RoleRunning, effect_running);
        item->setToolTip(tr("%1\n%2 · blend: %3 · %4\n"
                            "Drag to reorder. Click the eye to turn it on or off; right-click for more.")
                             .arg(display_name,
                                  instance->enabled ? tr("On") : tr("Off"),
                                  blend_name,
                                  instance->volume_tools_unlocked ? tr("placed in the room") : tr("fills the room")));
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled);
        effectStackList()->addItem(item);
    }

    if(current_row >= 0 && current_row < (int)effect_stack.size())
    {
        effectStackList()->setCurrentRow(current_row);
    }

    effectStackList()->blockSignals(restore_signals);

    UpdateEffectCombo();
    RefreshLayerCard();
}

void OpenRGB3DSpatialTab::UpdateStackEffectZoneCombo()
{
    PopulateZoneTargetCombo(stackEffectZoneCombo(), ResolveZoneTargetSelection(stackEffectZoneCombo()));
}

void OpenRGB3DSpatialTab::LoadStackEffectControls(EffectInstance3D* instance)
{
    UpdateAudioPanelVisibility();

    QScrollArea* detail_scroll = ui ? ui->effectsDetailScroll : nullptr;
    QWidget* scroll_content = detail_scroll ? detail_scroll->widget() : nullptr;
    DeferEffectPanelMapping mapping_guard(detail_scroll, scroll_content, effectControlsWidget());

    if(current_effect_ui)
    {
        disconnect(current_effect_ui, nullptr, this, nullptr);
        current_effect_ui = nullptr;
    }
    if(start_effect_button)
    {
        disconnect(start_effect_button, nullptr, this, nullptr);
        start_effect_button = nullptr;
    }
    if(stop_effect_button)
    {
        disconnect(stop_effect_button, nullptr, this, nullptr);
        stop_effect_button = nullptr;
    }
    QLayoutItem* layout_item;
    while(effectControlsLayout() && (layout_item = effectControlsLayout()->takeAt(0)) != nullptr)
    {
        if(QWidget* w = layout_item->widget())
        {
            w->hide();
            w->setParent(nullptr);
            w->deleteLater();
        }
        delete layout_item;
    }
    stack_effect_blend_combo = nullptr;
    stack_blend_container = nullptr;
    delete layer_quick_controls_.data();

    if(!instance)
    {
        if(effectControlsWidget())
        {
            effectControlsWidget()->setVisible(false);
        }
        SyncStackRoomOutputPanel();
        RefreshLayerCard();
        return;
    }

    if(instance->effect_class_name.empty())
    {
        if(effectControlsWidget())
        {
            effectControlsWidget()->setVisible(false);
        }
        return;
    }

    if(!instance->effect)
    {
        SpatialEffect3D* effect = EffectListManager3D::get()->CreateEffect(instance->effect_class_name);
        if(!effect)
        {
            LOG_ERROR("[OpenRGB3DSpatialPlugin] Failed to create effect: %s", instance->effect_class_name.c_str());
            ClearCustomEffectUI();
            if(effectControlsWidget())
            {
                effectControlsWidget()->setVisible(false);
            }
            return;
        }
        instance->effect.reset(effect);

        if(instance->effect_class_name == "ScreenMirror")
        {
            ScreenMirror* screen_mirror = dynamic_cast<ScreenMirror*>(effect);
            if(screen_mirror && viewport)
            {
                connect(screen_mirror, &ScreenMirror::ScreenPreviewChanged,
                        viewport, &LEDViewport3D::SetShowScreenPreview, Qt::UniqueConnection);
                connect(screen_mirror, &ScreenMirror::CalibrationPatternChanged,
                        viewport, &LEDViewport3D::SetShowCalibrationPattern, Qt::UniqueConnection);

                QPointer<ScreenMirror> sm_ptr(screen_mirror);
                viewport->SetPerPlanePreviewQuery(
                    [sm_ptr](const std::string& name) -> bool {
                        return sm_ptr ? sm_ptr->ShouldShowScreenPreview(name) : false;
                    },
                    [sm_ptr](const std::string& name) -> bool {
                        return sm_ptr ? sm_ptr->ShouldShowCalibrationPattern(name) : false;
                    });
            }
        }

        if(instance->saved_settings && !instance->saved_settings->empty())
        {
            effect->LoadSettings(*instance->saved_settings);
        }
    }

    if(instance->effect)
    {
        if(!instance->saved_settings || instance->saved_settings->empty())
        {
            nlohmann::json current_settings = instance->effect->SaveSettings();
            instance->saved_settings = std::make_unique<nlohmann::json>(current_settings);
        }
    }

    DisplayEffectInstanceDetails(instance);

    if(effectControlsWidget())
    {
        effectControlsWidget()->setVisible(true);
    }
    if(layer_card_ && current_effect_ui)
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

namespace
{
/* The tiles on the card: sections not inside another (non-flat) section. */
QList<PluginCardSection*> CardTiles(QWidget* root)
{
    QList<PluginCardSection*> tiles;
    if(!root)
    {
        return tiles;
    }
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

/* Card rules for panels built the older way: captions on the left without a colon, and a muted
   paragraph at the top of a tile becomes that tile's (i) help. Safe to run again. */
void TidyCaption(QLabel* label)
{
    if(!label)
    {
        return;
    }
    label->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    const QString text = label->text();
    if(text.endsWith(QLatin1Char(':')) && !text.contains(QLatin1Char('<')))
    {
        label->setText(text.left(text.size() - 1).trimmed());
    }
}

void TidyCardContent(QWidget* root)
{
    if(!root)
    {
        return;
    }
    for(QFormLayout* form : root->findChildren<QFormLayout*>())
    {
        form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        for(int row = 0; row < form->rowCount(); ++row)
        {
            if(QLayoutItem* item = form->itemAt(row, QFormLayout::LabelRole))
            {
                TidyCaption(qobject_cast<QLabel*>(item->widget()));
            }
        }
    }
    for(QGridLayout* grid : root->findChildren<QGridLayout*>())
    {
        for(int i = 0; i < grid->count(); ++i)
        {
            int row = 0, col = 0, rs = 0, cs = 0;
            grid->getItemPosition(i, &row, &col, &rs, &cs);
            if(col == 0 && cs == 1 && grid->itemAt(i))
            {
                TidyCaption(qobject_cast<QLabel*>(grid->itemAt(i)->widget()));
            }
        }
    }
    for(QLabel* label : root->findChildren<QLabel*>(QStringLiteral("captionLabel")))
    {
        TidyCaption(label);
    }
    for(QLabel* label : root->findChildren<QLabel*>())
    {
        if(!label->property("pluginMuted").toBool() || !label->wordWrap() || label->text().isEmpty()
           || label->property("pluginHelpMoved").toBool() || label->isHidden())
        {
            continue;
        }
        QWidget* parent = label->parentWidget();
        if(!parent || !parent->layout() || parent->layout()->indexOf(label) != 0)
        {
            continue;
        }
        PluginCardSection* tile = nullptr;
        for(QWidget* w = parent; w && w != root; w = w->parentWidget())
        {
            if(PluginCardSection* section = qobject_cast<PluginCardSection*>(w))
            {
                if(!section->isFlat())
                {
                    tile = section;
                    break;
                }
            }
        }
        if(tile)
        {
            tile->addHelp(label->text());
            label->setProperty("pluginHelpMoved", true);
            label->hide();
        }
    }
}

QString TileTab(PluginCardSection* tile, const QString& first_tab)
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
}

void OpenRGB3DSpatialTab::RefreshLayerTabs()
{
    if(!layer_tabs_ || !layer_content_ || !placement_)
    {
        return;
    }
    TidyCardContent(layer_card_);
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
        if(shown && !names.contains(tab))
        {
            names.push_back(tab);
        }
    }
    if(names.isEmpty())
    {
        names.push_back(first_tab);
    }
    names.push_back(tr("Placement"));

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
    if(!layer_tabs_ || !layer_content_ || !placement_)
    {
        return;
    }
    const QString tab = layer_tabs_->tabText(layer_tabs_->currentIndex());
    const bool placement = (tab == tr("Placement"));
    layer_content_->setVisible(!placement);
    placement_->setTabHidden(!placement);
    if(anchor_tile_)
    {
        anchor_tile_->setTabHidden(!placement);
    }
    for(PluginCardSection* tile : CardTiles(layer_content_))
    {
        tile->setTabHidden(placement || TileTab(tile, tr("Look")) != tab);
    }
}

void OpenRGB3DSpatialTab::DisplayEffectInstanceDetails(EffectInstance3D* instance)
{
    if(!instance || !effectControlsWidget() || !effectControlsLayout())
    {
        return;
    }

    if(instance->effect_class_name.empty())
    {
        return;
    }

    const SpatialEffectSettingsLayout settings_layout = settingsLayoutForClass(instance->effect_class_name);
    EffectSettingsUiMount mount = createEffectSettingsUi(effectControlsWidget(),
                                                       effectControlsLayout(),
                                                       instance->effect_class_name,
                                                       settings_layout);
    SpatialEffect3D* ui_effect = mount.effect;
    if(!ui_effect)
    {
        return;
    }

    current_effect_ui = ui_effect;
    ui_effect->SetVolumeToolsUnlocked(instance->volume_tools_unlocked);
    if(instance->effect)
    {
        instance->effect->SetVolumeToolsUnlocked(instance->volume_tools_unlocked);
    }

    if(settings_layout == SpatialEffectSettingsLayout::CustomOnly)
    {
        configureScreenMirrorEffectUi(ui_effect);
    }

    setStackLayerGlobalChromeVisible(settings_layout == SpatialEffectSettingsLayout::FullWithTransport);
    if(instance->effect_class_name == "MovieSync")
    {
        setStackLayerGlobalChromeVisible(true);
        if(EffectGlobalSettingsPanel* global_panel = effectGlobalSettingsPanel())
        {
            global_panel->setRoomOutputSectionVisible(false);
        }
        UpdateEffectOriginCombo();
    }

    nlohmann::json settings;
    if(instance->saved_settings && !instance->saved_settings->empty())
    {
        settings = *instance->saved_settings;
    }
    else if(instance->effect)
    {
        settings = instance->effect->SaveSettings();
    }

    if(!settings.is_null())
    {
        ui_effect->LoadSettings(settings);
    }

    if(effectBoundsCombo())
    {
        QSignalBlocker b(effectBoundsCombo());
        int idx = effectBoundsCombo()->findData(QVariant(ui_effect->GetEffectBoundsMode()));
        if(idx >= 0)
        {
            effectBoundsCombo()->setCurrentIndex(idx);
        }
    }

    if(effectVolumeShapeCombo())
    {
        QSignalBlocker b(effectVolumeShapeCombo());
        int idx = effectVolumeShapeCombo()->findData(QVariant(ui_effect->GetVolumeShape()));
        if(idx >= 0)
        {
            effectVolumeShapeCombo()->setCurrentIndex(idx);
        }
    }

    if(effectOriginCombo() && instance->effect_class_name == "MovieSync")
    {
        int data = -1;
        bool apply = true;
        switch(ui_effect->GetReferenceMode())
        {
            case REF_MODE_TARGET_ZONE_CENTER: data = -2; break;
            case REF_MODE_WORLD_ORIGIN:       data = -3; break;
            case REF_MODE_LED_CENTROID:       data = -4; break;
            case REF_MODE_ROOM_CENTER:        data = -1; break;
            case REF_MODE_CUSTOM_POINT:
            case REF_MODE_USER_POSITION:
            default:
                apply = false;
                break;
        }
        if(apply)
        {
            QSignalBlocker b(effectOriginCombo());
            const int idx = effectOriginCombo()->findData(QVariant(data));
            if(idx >= 0)
            {
                effectOriginCombo()->setCurrentIndex(idx);
            }
        }
    }

    /* Stack Spatial Anchor is the playback source of truth — push it onto both the
       panel effect and the live stack instance before any gizmo seed / first render. */
    ApplyStackOriginComboToEffect(ui_effect);
    if(instance->effect)
    {
        ApplyStackOriginComboToEffect(instance->effect.get());
    }

    QPushButton* ui_start = ui_effect->GetStartButton();
    QPushButton* ui_stop  = ui_effect->GetStopButton();

    if(ui_start)
    {
        connect(ui_start, &QPushButton::clicked, this, &OpenRGB3DSpatialTab::startEffectClicked);
    }
    if(ui_stop)
    {
        connect(ui_stop, &QPushButton::clicked, this, &OpenRGB3DSpatialTab::stopEffectClicked);
    }

    start_effect_button = ui_start;
    stop_effect_button  = ui_stop;

    if(start_effect_button)
    {
        start_effect_button->setEnabled(!effect_running);
    }
    if(stop_effect_button)
    {
        stop_effect_button->setEnabled(effect_running);
    }

    QPointer<SpatialEffect3D> captured_ui(ui_effect);
    connect(ui_effect, &SpatialEffect3D::ParametersChanged, this,
            [this, instance, captured_ui]()
            {
                if(!instance || captured_ui.isNull())
                {
                    return;
                }
                bool still_in_stack = false;
                for(const std::unique_ptr<EffectInstance3D>& p : effect_stack)
                {
                    if(p.get() == instance)
                    {
                        still_in_stack = true;
                        break;
                    }
                }
                if(!still_in_stack)
                {
                    return;
                }

                if(stack_settings_updating)
                {
                    return;
                }

                stack_settings_updating = true;

                nlohmann::json updated = captured_ui->SaveSettings();
                instance->saved_settings = std::make_unique<nlohmann::json>(updated);
                if(instance->effect)
                {
                    instance->effect->LoadSettings(updated);
                }
                SetLayoutDirty();
                RefreshEffectDisplay();
                /* FPS slider only applied at Start before — re-arm the timer while playing. */
                SyncEffectPlaybackTimer();

                stack_settings_updating = false;
            });

    stack_blend_container = new EffectStackBlendRow(effectControlsWidget());
    stack_effect_blend_combo = static_cast<EffectStackBlendRow*>(stack_blend_container)->blendCombo();
    connect(stack_effect_blend_combo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &OpenRGB3DSpatialTab::stackEffectBlendChanged);

    effectControlsLayout()->addWidget(stack_blend_container);
    /* The blend is set from the layer row's badge (and its right-click menu); this combo only feeds
       that menu, so the row stays out of the card. */
    stack_blend_container->hide();

    effectControlsWidget()->updateGeometry();
    effectControlsWidget()->update();

    int current_blend_index = stack_effect_blend_combo->findData((int)instance->blend_mode);
    if(current_blend_index < 0)
    {
        current_blend_index = 0;
    }
    {
        QSignalBlocker block(*stack_effect_blend_combo);
        stack_effect_blend_combo->setCurrentIndex(current_blend_index);
    }

    UpdateEffectStackRowSelectorVisibility();
    SyncStackRoomOutputPanel();
    SyncSpatialLightingSceneForUi();
}

void OpenRGB3DSpatialTab::configureScreenMirrorEffectUi(SpatialEffect3D* effect)
{
    if(!effect)
    {
        return;
    }

    ScreenMirror* screen_mirror = dynamic_cast<ScreenMirror*>(effect);
    if(!screen_mirror)
    {
        return;
    }

    connect(this, &OpenRGB3DSpatialTab::GridLayoutChanged, screen_mirror,
            &ScreenMirror::RefreshMonitorStatus, Qt::UniqueConnection);
    QTimer::singleShot(200, screen_mirror, &ScreenMirror::RefreshMonitorStatus);
}

void OpenRGB3DSpatialTab::setStackLayerGlobalChromeVisible(bool visible)
{
    if(effectZoneLabel())
    {
        effectZoneLabel()->setVisible(visible);
    }
    if(effectZoneCombo())
    {
        effectZoneCombo()->setVisible(visible);
    }
    if(originLabel())
    {
        originLabel()->setVisible(visible);
    }
    if(effectOriginCombo())
    {
        effectOriginCombo()->setVisible(visible);
    }
    if(effectBoundsLabel())
    {
        effectBoundsLabel()->setVisible(visible);
    }
    if(placement_)
    {
        placement_->setVolumeControlsVisible(visible);
    }
    if(effectBoundsCombo())
    {
        effectBoundsCombo()->setVisible(visible);
    }
    /* Volume shape is unlocked-volume chrome — applied separately. */
    if(visible)
    {
        bool unlocked = false;
        if(effectStackList())
        {
            const int row = effectStackList()->currentRow();
            if(row >= 0 && row < (int)effect_stack.size() && effect_stack[(size_t)row])
            {
                unlocked = effect_stack[(size_t)row]->volume_tools_unlocked;
            }
        }
        setStackLayerVolumeToolsChromeVisible(unlocked);
    }
    else
    {
        setStackLayerVolumeToolsChromeVisible(false);
    }
    if(EffectGlobalSettingsPanel* global_panel = effectGlobalSettingsPanel())
    {
        global_panel->setRoomOutputSectionVisible(
            visible && current_effect_ui && current_effect_ui->GetEffectInfo().show_room_output_control);
    }
}

void OpenRGB3DSpatialTab::setStackLayerVolumeToolsChromeVisible(bool unlocked)
{
    if(effectVolumeShapeLabel())
    {
        effectVolumeShapeLabel()->setVisible(unlocked);
    }
    if(effectVolumeShapeCombo())
    {
        effectVolumeShapeCombo()->setVisible(unlocked);
    }
}

bool OpenRGB3DSpatialTab::PlaybackUsesScreenMirror() const
{
    for(size_t i = 0; i < effect_stack.size(); i++)
    {
        const std::unique_ptr<EffectInstance3D>& inst = effect_stack[i];
        if(inst && inst->enabled && inst->effect_class_name == "ScreenMirror")
        {
            return true;
        }
    }

    if(effect_stack.empty() && current_effect_ui)
    {
        return dynamic_cast<ScreenMirror*>(current_effect_ui) != nullptr;
    }

    return false;
}

void OpenRGB3DSpatialTab::SyncScreenCaptureSession()
{
    ScreenCaptureManager& capture_mgr = ScreenCaptureManager::Instance();
    const bool want_capture = effect_running && PlaybackUsesScreenMirror();
    capture_mgr.SetCaptureSessionActive(want_capture);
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
    auto collect = [&](const SpatialEffect3D* effect) {
        if(const Reactive* reactive = dynamic_cast<const Reactive*>(effect))
        {
            keyboard = keyboard || reactive->SourceEnabled(ReactiveSourceKind::Keyboard);
            mouse = mouse || reactive->SourceEnabled(ReactiveSourceKind::Mouse);
            gamepad = gamepad || reactive->SourceEnabled(ReactiveSourceKind::Gamepad);
        }
    };
    for(const std::unique_ptr<EffectInstance3D>& inst : effect_stack)
    {
        if(inst && inst->enabled)
        {
            collect(inst->effect.get());
        }
    }
    if(effect_stack.empty())
    {
        collect(current_effect_ui);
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

    bool stack_has_entries = false;
    for(size_t i = 0; i < effect_stack.size(); i++)
    {
        EffectInstance3D* instance = effect_stack[i].get();
        if(instance && !instance->effect_class_name.empty())
        {
            stack_has_entries = true;
            break;
        }
    }

    bool stack_ready = PrepareStackForPlayback();

    if(stack_has_entries)
    {
        if(!stack_ready)
        {
            warn("No Enabled Effects", "Enable at least one effect in the stack before starting.");
            resume_playback_pending_ = false;
            return false;
        }

        bool has_valid_controller = false;
        SetControllersToCustomMode(has_valid_controller);
        if(!has_valid_controller)
        {
            warn("No Valid Controllers", "No controllers are available for effects.");
            return false;
        }

        effect_running = true;
        resume_playback_pending_ = false;
        effect_time = 0.0f;
        effect_elapsed.restart();
        if(viewport)
        {
            viewport->SetEffectRenderOwnsScreenPreviewUploads(true);
        }

        SyncEffectPlaybackTimer();

        if(start_effect_button)
        {
            start_effect_button->setEnabled(false);
        }
        if(stop_effect_button)
        {
            stop_effect_button->setEnabled(true);
        }
        UpdateStartStopAllButtons();
        SyncScreenCaptureSession();
        SyncReactiveInputSession();
        return true;
    }

    if(!current_effect_ui)
    {
        warn("No Effects", "Add an effect to the stack before starting.");
        return false;
    }

    bool has_valid_controller = false;
    SetControllersToCustomMode(has_valid_controller);
    if(!has_valid_controller)
    {
        warn("No Valid Controllers", "No controllers are available for effects.");
        return false;
    }

    effect_running = true;
    resume_playback_pending_ = false;
    effect_time = 0.0f;
    effect_elapsed.restart();
    if(viewport)
    {
        viewport->SetEffectRenderOwnsScreenPreviewUploads(true);
    }

    SyncEffectPlaybackTimer();

    if(start_effect_button)
    {
        start_effect_button->setEnabled(false);
    }
    if(stop_effect_button)
    {
        stop_effect_button->setEnabled(true);
    }
    SyncScreenCaptureSession();
    SyncReactiveInputSession();
    return true;
}

void OpenRGB3DSpatialTab::stopEffectClicked()
{
    const bool was_running = effect_running;
    effect_running = false;
    resume_playback_pending_ = false;
    if(viewport)
    {
        viewport->SetEffectRenderOwnsScreenPreviewUploads(false);
    }
    SyncScreenCaptureSession();
    SyncReactiveInputSession();
    if(effect_timer && effect_timer->isActive())
    {
        effect_timer->stop();
    }
    if(start_effect_button)
    {
        start_effect_button->setEnabled(true);
    }
    if(stop_effect_button)
    {
        stop_effect_button->setEnabled(false);
    }
    UpdateStartStopAllButtons();
    /* Black LEDs, then re-publish overlay handoffs for the viewport to borrow.
       Do not skip the overlay bake — Stop used to leave dead pool FBO tex ids. */
    if(was_running)
    {
        RenderEffectStack();
    }
    RefreshRoomGridOverlayPreview();
    if(viewport)
    {
        viewport->update();
    }
}

void OpenRGB3DSpatialTab::startAllEffectsClicked()
{
    startEffectClicked();
}

void OpenRGB3DSpatialTab::stopAllEffectsClicked()
{
    stopEffectClicked();
}

void OpenRGB3DSpatialTab::UpdateStartStopAllButtons()
{
    if(startAllEffectsButton())
    {
        startAllEffectsButton()->setEnabled(!effect_running);
    }
    if(stopAllEffectsButton())
    {
        stopAllEffectsButton()->setEnabled(effect_running);
    }
    if(ui && ui->effectStackPanel)
    {
        ui->effectStackPanel->setRunning(effect_running);
    }
}

void OpenRGB3DSpatialTab::SyncEffectPlaybackTimer()
{
    if(!effect_timer || !effect_running)
    {
        return;
    }

    unsigned int target_fps = 30;
    if(!effect_stack.empty())
    {
        unsigned int best = 0;
        for(size_t i = 0; i < effect_stack.size(); i++)
        {
            if(!effect_stack[i])
            {
                continue;
            }
            const unsigned int fps = effect_stack[i]->GetEffectiveTargetFPS();
            if(fps > best)
            {
                best = fps;
            }
        }
        target_fps = (best > 0) ? best : 30;
        for(size_t si = 0; si < effect_stack.size(); si++)
        {
            const std::unique_ptr<EffectInstance3D>& inst = effect_stack[si];
            /* Screen Mirror: at least 60 updates a second (its own FPS setting can ask for more).
               It used to force 240, running every layer, the overlay and the 3D view every 4 ms
               although captures and LED hardware rarely pass 60. */
            if(inst && inst->enabled && inst->effect_class_name == "ScreenMirror")
            {
                if(target_fps < 60u)
                {
                    target_fps = 60u;
                }
            }
            /* Room Ambilight: LEDs follow the six game pictures (one per game frame), so run at
               least 60 updates a second. */
            if(inst && inst->enabled && inst->effect_class_name == "MinecraftRoomAmbilight")
            {
                if(target_fps < 60u)
                {
                    target_fps = 60u;
                }
            }
        }
    }
    else if(current_effect_ui)
    {
        target_fps = current_effect_ui->GetTargetFPS();
        if(target_fps < 1)
        {
            target_fps = 30;
        }
        if(dynamic_cast<ScreenMirror*>(current_effect_ui) && target_fps < 60u)
        {
            target_fps = 60u;
        }
    }

    target_fps = std::clamp(target_fps, 1u, 240u);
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
    /* Keep animation wall-clock accurate when a frame is late. Old 100 ms cap made
       laggy playback also run in slow-motion (felt like ~10 FPS motion). */
    float dt = static_cast<float>(ms) / 1000.0f;
    if(dt > 0.25f)
    {
        dt = 0.25f;
    }
    effect_time += dt;

    QElapsedTimer frame_timer;
    frame_timer.start();
    RenderEffectStack();
    GameTelemetryBridge::NoteLedFrameOutput((double)frame_timer.nsecsElapsed() / 1.0e6);
}

bool OpenRGB3DSpatialTab::RebuildEffectStackFromJson(const nlohmann::json& effects_array)
{
    LoadStackEffectControls(nullptr);
    effect_stack.clear();
    unavailable_stack_layers_.clear();

    if(!effects_array.is_array())
    {
        return false;
    }

    bool loaded_any = false;
    for(unsigned int i = 0; i < effects_array.size(); i++)
    {
        std::unique_ptr<EffectInstance3D> instance = EffectInstance3D::FromJson(effects_array[i]);
        if(!instance)
        {
            continue;
        }
        if(!EffectListManager3D::get()->IsEffectRegistered(instance->effect_class_name))
        {
            LOG_WARNING("[OpenRGB3DSpatialPlugin] Stack layer not available (kept for saving): %s",
                        instance->effect_class_name.c_str());
            unavailable_stack_layers_.emplace_back((size_t)i, effects_array[i]);
            continue;
        }
        effect_stack.push_back(std::move(instance));
        loaded_any = true;
    }
    return loaded_any;
}

void OpenRGB3DSpatialTab::ApplyLoadedStackSelection(int desired_index)
{
    if(desired_index < 0 || desired_index >= (int)effect_stack.size())
    {
        desired_index = effect_stack.empty() ? -1 : 0;
    }

    bool restore_stack_list_signals = false;
    if(effectStackList())
    {
        restore_stack_list_signals = effectStackList()->blockSignals(true);
    }
    UpdateEffectStackList();

    if(effectStackList())
    {
        effectStackList()->setCurrentRow(desired_index);
    }

    if(!effect_stack.empty() && desired_index >= 0 && desired_index < (int)effect_stack.size())
    {
        EffectInstance3D* instance = effect_stack[desired_index].get();
        LoadStackEffectControls(instance);
        if(effectZoneCombo())
        {
            QSignalBlocker zb(effectZoneCombo());
            int zi = effectZoneCombo()->findData(instance->zone_index);
            if(zi >= 0)
            {
                effectZoneCombo()->setCurrentIndex(zi);
            }
        }
        if(effectCombo() && desired_index < effectCombo()->count())
        {
            QSignalBlocker cb(effectCombo());
            effectCombo()->setCurrentIndex(desired_index);
        }
        UpdateEffectCombo();
        if(effectCombo() && desired_index < effectCombo()->count())
        {
            QSignalBlocker cb(effectCombo());
            effectCombo()->setCurrentIndex(desired_index);
        }
        UpdateAudioPanelVisibility();
    }
    else
    {
        ClearCustomEffectUI();
    }

    if(effectStackList())
    {
        effectStackList()->blockSignals(restore_stack_list_signals);
    }
}

std::string OpenRGB3DSpatialTab::GetStackPresetsPath()
{
    if(!resource_manager)
    {
        return std::string();
    }
    PluginSettingsPaths::EnsurePluginDataLayout(resource_manager);
    return PluginSettingsPaths::PluginRoot(resource_manager).string();
}

void OpenRGB3DSpatialTab::LoadStackPresets()
{
    stack_presets.clear();

    const std::string plugin_root = GetStackPresetsPath();
    if(plugin_root.empty())
    {
        return;
    }

    const filesystem::path presets_path(plugin_root);
    if(!filesystem::exists(presets_path))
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

        std::ifstream file(entry.path().string());
        if(!file.is_open())
        {
            continue;
        }

        try
        {
            nlohmann::json j;
            file >> j;
            file.close();

            std::unique_ptr<StackPreset3D> preset = StackPreset3D::FromJson(j);
            if(preset)
            {
                stack_presets.push_back(std::move(preset));
            }
        }
        catch(const std::exception& e)
        {
            LOG_ERROR("[OpenRGB3DSpatialPlugin] Failed to load stack preset: %s - %s",
                      entry.path().string().c_str(),
                      e.what());
        }
    }

    /* Directory order is arbitrary on Linux. */
    std::sort(stack_presets.begin(), stack_presets.end(),
              [](const std::unique_ptr<StackPreset3D>& a, const std::unique_ptr<StackPreset3D>& b) {
                  return a->name < b->name;
              });

    UpdateStackPresetsList();
    UpdateEffectCombo();
}

void OpenRGB3DSpatialTab::SaveStackPresets()
{
    if(!resource_manager)
    {
        return;
    }

    PluginSettingsPaths::EnsurePluginDataLayout(resource_manager);
    std::error_code ec;
    filesystem::create_directories(PluginSettingsPaths::PluginRoot(resource_manager), ec);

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
        const std::string filename = file_path.string();

        std::ofstream file(filename);
        if(file.is_open())
        {
            try
            {
                nlohmann::json j = stack_presets[i]->ToJson();
                file << j.dump(4);
                if(file.fail() || file.bad())
                {
                    LOG_ERROR("[OpenRGB3DSpatialPlugin] Failed to write stack preset: %s", filename.c_str());
                }
                file.close();
            }
            catch(const std::exception& e)
            {
                LOG_ERROR("[OpenRGB3DSpatialPlugin] Exception while saving stack preset: %s - %s",
                          filename.c_str(),
                          e.what());
                file.close();
            }
        }
        else
        {
            LOG_ERROR("[OpenRGB3DSpatialPlugin] Failed to open stack preset file for writing: %s",
                      filename.c_str());
        }
    }
}

void OpenRGB3DSpatialTab::UpdateStackPresetsList()
{
    if(!stackPresetsList())
    {
        return;
    }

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
    if(!PluginSettingsPaths::IsSafePathLeaf(preset_name))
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
    UpdateEffectCombo();

    QMessageBox::information(this, "Success",
                            QString("Stack preset \"%1\" saved successfully!").arg(name));
}

void OpenRGB3DSpatialTab::loadStackPresetClicked()
{
    if(!stackPresetsList())
    {
        return;
    }
    int current_row = stackPresetsList()->currentRow();

    if(current_row < 0 || current_row >= (int)stack_presets.size())
    {
        QMessageBox::information(this, "No Preset Selected",
                                "Please select a preset to load.");
        return;
    }

    StackPreset3D* preset = stack_presets[current_row].get();
    if(!preset)
    {
        return;
    }

    nlohmann::json effects_array = nlohmann::json::array();
    for(unsigned int i = 0; i < preset->effect_instances.size(); i++)
    {
        if(!preset->effect_instances[i])
        {
            continue;
        }
        effects_array.push_back(preset->effect_instances[i]->ToJson());
    }

    RebuildEffectStackFromJson(effects_array);
    ApplyLoadedStackSelection(0);

    SetLayoutDirty();

    QMessageBox::information(this, "Success",
                            QString("Stack preset \"%1\" loaded successfully!")
                            .arg(QString::fromStdString(preset->name)));
}

void OpenRGB3DSpatialTab::deleteStackPresetClicked()
{
    if(!stackPresetsList())
    {
        return;
    }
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

    if(resource_manager)
    {
        const filesystem::path file_path =
            PluginSettingsPaths::StackPresetFile(resource_manager, preset->name);
        if(!file_path.empty() && filesystem::exists(file_path))
        {
            std::error_code remove_ec;
            filesystem::remove(file_path, remove_ec);
        }
    }

    stack_presets.erase(stack_presets.begin() + current_row);

    UpdateStackPresetsList();
    UpdateEffectCombo();

    QMessageBox::information(this, "Success",
                            QString("Stack preset \"%1\" deleted successfully!").arg(preset_name));
}

static constexpr int kEffectProfileVersion = 9;
static constexpr int kMinSupportedEffectProfileVersion = 9;

nlohmann::json OpenRGB3DSpatialTab::BuildEffectProfileJson() const
{
    nlohmann::json profile_json;
    profile_json["version"] = kEffectProfileVersion;

    nlohmann::json stack_json = nlohmann::json::array();
    for(size_t i = 0; i < effect_stack.size(); i++)
    {
        if(effect_stack[i])
        {
            stack_json.push_back(effect_stack[i]->ToJson());
        }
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
    profile_json["selected_stack_index"] = effectStackList() ? effectStackList()->currentRow() : -1;

    if(effectOriginCombo())
    {
        profile_json["origin_item_data"] = effectOriginCombo()->currentData().toInt();
    }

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
        if(version < kMinSupportedEffectProfileVersion || version > kEffectProfileVersion)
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
           is already on the combo when LoadStackEffectControls / SeedUnlocked run. */
        if(effectOriginCombo() && profile_json.contains("origin_item_data") &&
           profile_json["origin_item_data"].is_number_integer())
        {
            const int ref_data = profile_json["origin_item_data"].get<int>();
            const int idx = effectOriginCombo()->findData(QVariant(ref_data));
            if(idx >= 0)
            {
                QSignalBlocker b(effectOriginCombo());
                effectOriginCombo()->setCurrentIndex(idx);
            }
            if(ref_data == -4)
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

        ApplyLoadedStackSelection(desired_index);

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
