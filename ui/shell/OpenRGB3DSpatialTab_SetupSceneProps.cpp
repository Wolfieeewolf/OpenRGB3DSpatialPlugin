// SPDX-License-Identifier: GPL-2.0-or-later

#include "DeviceLedSender.h"
#include "OpenRGB3DSpatialTab.h"
#include "ScenePropDialog.h"
#include "SceneProp3D.h"
#include "ScenePropManager.h"
#include "GridSpaceUtils.h"
#include "ObjectCreatorTabPanel.h"
#include "PluginInlineEditor.h"
#include "LEDViewport3D.h"
#include "SpatialEffectTypes.h"
#include "VirtualController3D.h"
#include "ui_OpenRGB3DSpatialTab.h"

#include <QListWidget>
#include <QMessageBox>
#include <QSignalBlocker>

static QString ScenePropListLabel(const SceneProp3D& prop)
{
    const QString dims = QStringLiteral("%1 × %2 × %3 mm")
        .arg(prop.GetWidthMM(), 0, 'f', 0)
        .arg(prop.GetHeightMM(), 0, 'f', 0)
        .arg(prop.GetDepthMM(), 0, 'f', 0);
    if(prop.GetShape() == ScenePropShape::Mesh)
    {
        return QStringLiteral("%1 [mesh] (%2)")
            .arg(QString::fromStdString(prop.GetName()))
            .arg(dims);
    }
    return QStringLiteral("%1 (%2)")
        .arg(QString::fromStdString(prop.GetName()))
        .arg(dims);
}

void OpenRGB3DSpatialTab::ShowDeviceColoursInView()
{
    for(const std::unique_ptr<ControllerTransform>& transform : controller_transforms)
    {
        for(LEDPosition3D& led : transform->led_positions)
        {
            led.preview_color = LED_PREVIEW_UNSET;
        }
    }
    DeviceLedSender::TakeLedsChanged();
    viewport->update();
}

void OpenRGB3DSpatialTab::NotifyScenePropChanged()
{
    viewport->UpdateGizmoPosition();
    viewport->update();
    emit GridLayoutChanged();
}

void OpenRGB3DSpatialTab::SyncScenePropManager()
{
    std::vector<SceneProp3D*> prop_ptrs;
    prop_ptrs.reserve(scene_props_.size());
    for(const std::unique_ptr<SceneProp3D>& prop : scene_props_)
    {
        prop_ptrs.push_back(prop.get());
    }
    ScenePropManager::instance()->SetSceneProps(prop_ptrs);
}

void OpenRGB3DSpatialTab::UpdateScenePropsList()
{
    {
        const QSignalBlocker block(scenePropsList());
        scenePropsList()->clear();
        for(const std::unique_ptr<SceneProp3D>& prop : scene_props_)
        {
            scenePropsList()->addItem(ScenePropListLabel(*prop));
        }
    }
    scenePropsEmptyLabel()->setVisible(scene_props_.empty());
    RefreshSceneObjectControls();
}

void OpenRGB3DSpatialTab::addScenePropClicked()
{
    const QString suggested = QStringLiteral("Prop %1").arg((int)scene_props_.size() + 1);
    ScenePropDialog* form = new ScenePropDialog(this);
    form->setResourceManager(resource_manager);
    form->setCreateMode();
    form->setCreateDefaults(suggested, 200.0f, 450.0f, 450.0f, 0x555555u);
    OpenObjectEditor(form, [this]() { ui->objectCreatorTabPanel->showScenePropSection(); },
                     [this, suggested](QDialog* d) {
        ScenePropDialog& dialog = *static_cast<ScenePropDialog*>(d);
        std::string full_name = dialog.name().toStdString();
        if(full_name.empty())
        {
            full_name = suggested.toStdString();
        }

        std::unique_ptr<SceneProp3D> prop = std::make_unique<SceneProp3D>(full_name);
        dialog.applyTo(prop.get());
        prop->SetVisible(false);

        prop->GetTransform().position = {MMToGridUnits(manual_room_width * 0.5f, kWorldUnitMm),
                                         MMToGridUnits(prop->GetHeightMM() * 0.5f, kWorldUnitMm),
                                         MMToGridUnits(manual_room_depth * 0.5f, kWorldUnitMm)};
        prop->SetReferencePointIndex(AddReferencePoint(full_name + " Reference", REF_POINT_CUSTOM, 0xFFAA00));
        scene_props_.push_back(std::move(prop));

        const SceneObject object{SceneObjectKind::SceneProp, (int)scene_props_.size() - 1};
        SyncReferencePointOf(object);
        UpdateScenePropsList();
        UpdateReferencePointsList();
        UpdateAvailableControllersList();
        SelectAvailableControllerEntry(EntrySceneProp, scene_props_.back()->GetId());
        SelectSceneObject(object);
        SetLayoutDirty();
        NotifyScenePropChanged();
    });
}

void OpenRGB3DSpatialTab::EditSceneProp(int prop_index)
{
    SceneProp3D* prop = scene_props_[(size_t)prop_index].get();
    ScenePropDialog* form = new ScenePropDialog(this);
    form->setResourceManager(resource_manager);
    form->setEditMode();
    form->loadFrom(*prop);
    OpenObjectEditor(form, [this]() { ui->objectCreatorTabPanel->showScenePropSection(); },
                     [this, prop](QDialog* d) {
        ScenePropDialog& dialog = *static_cast<ScenePropDialog*>(d);
        /* The prop may have been deleted while the form was open. */
        int prop_index = -1;
        for(size_t i = 0; i < scene_props_.size(); ++i)
        {
            if(scene_props_[i].get() == prop)
            {
                prop_index = (int)i;
            }
        }
        if(prop_index < 0)
        {
            return;
        }
        dialog.applyTo(prop);

        const SceneObject object{SceneObjectKind::SceneProp, prop_index};
        const int ref_index = ReferencePointOf(object);
        if(ref_index >= 0)
        {
            reference_points[(size_t)ref_index]->SetName(prop->GetName() + " Reference");
        }
        scene_controllers_.setTextAt(SceneRowOf(object), SceneEntryText(object));
        SetLayoutDirty();
        UpdateScenePropsList();
        UpdateReferencePointsList();
        UpdateAvailableControllersList();
        SelectSceneObject(object);
        NotifyScenePropChanged();
    });
}

void OpenRGB3DSpatialTab::removeScenePropClicked()
{
    const SceneObject object = selected_object_;
    if(object.kind != SceneObjectKind::SceneProp
       || QMessageBox::question(this, tr("Delete Scene Prop"), tr("Delete the selected scene prop?"),
                                QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
              != QMessageBox::Yes)
    {
        return;
    }
    SelectSceneObject({});
    scene_controllers_.removeAt(SceneRowOf(object));
    EraseReferencePoint(ReferencePointOf(object));
    scene_props_.erase(scene_props_.begin() + object.index);
    UpdateScenePropsList();
    SceneListChanged();
}

void OpenRGB3DSpatialTab::OpenObjectEditor(QDialog* dialog, const std::function<void()>& show_section,
                                           std::function<void(QDialog*)> on_accept)
{
    FocusObjectCreatorTab();
    if(show_section)
    {
        show_section();
    }
    ui->objectCreatorTabPanel->inlineEditor()->open(dialog, std::move(on_accept), [this]() {
        viewport->update();
    });
}

void OpenRGB3DSpatialTab::FocusObjectCreatorTab()
{
    ui->rightStacked->setCurrentIndex(settingsStackIndex());
    ui->settingsTabs->setCurrentWidget(ui->objectCreatorTabScroll);
}
