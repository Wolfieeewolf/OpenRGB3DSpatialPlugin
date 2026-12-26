// SPDX-License-Identifier: GPL-2.0-or-later

#include "SceneObjectEditHostPanel.h"
#include "DisplayPlaneCaptureUi.h"
#include "EffectSliderPromote.h"
#include "OpenRGB3DSpatialTab.h"
#include "SceneObjectSpacingPanel.h"
#include "SceneTransformPanel.h"
#include "ui_SceneObjectEditHostPanel.h"

#include <QComboBox>
#include <QFont>
#include <QPushButton>

SceneObjectEditHostPanel::SceneObjectEditHostPanel(QWidget* parent)
    : QWidget(parent)
    , ui(new Ui::SceneObjectEditHostPanel)
{
    ui->setupUi(this);

    QFont title_font = ui->titleLabel->font();
    title_font.setBold(true);
    ui->titleLabel->setFont(title_font);

    ui->editLayoutButton->setToolTip(
        tr("Open the custom 3D controller editor for LED grid and shape (library layout)."));
    ui->editReferencePointButton->setToolTip(
        tr("Open Object Creator to edit this reference point (name, type, colour)."));
    ui->editDisplayPlaneButton->setToolTip(
        tr("Edit display plane name, size, and screen capture source."));
    ui->editScenePropButton->setToolTip(
        tr("Open Object Creator to edit this scene prop (mesh, colours, faces)."));
    ui->displayPlaneCaptureCaption->setText(DisplayPlaneCaptureUi::Caption());
    ui->displayPlaneCaptureCombo->setToolTip(DisplayPlaneCaptureUi::ComboToolTip());
    ui->displayPlaneCaptureRefreshButton->setToolTip(DisplayPlaneCaptureUi::RefreshToolTip());
    ApplyRightAlignedCaption(ui->displayPlaneCaptureCaption, 120);
}

SceneObjectEditHostPanel::~SceneObjectEditHostPanel()
{
    delete ui;
}

SceneObjectSpacingPanel* SceneObjectEditHostPanel::spacingPanel() const
{
    return ui->spacingPanel;
}

SceneTransformPanel* SceneObjectEditHostPanel::transformPanel() const
{
    return ui->transformPanel;
}

QComboBox* SceneObjectEditHostPanel::displayPlaneCaptureCombo() const
{
    return ui->displayPlaneCaptureCombo;
}

QPushButton* SceneObjectEditHostPanel::displayPlaneCaptureRefreshButton() const
{
    return ui->displayPlaneCaptureRefreshButton;
}

void SceneObjectEditHostPanel::bindTab(OpenRGB3DSpatialTab* tab)
{
    tab_ = tab;

    ui->spacingPanel->bindTab(tab);

    ui->transformPanel->bindTab(tab);

    connect(ui->backButton, &QPushButton::clicked, tab, &OpenRGB3DSpatialTab::HideSceneObjectEditPanel);
    for(QPushButton* edit : {ui->editLayoutButton, ui->editReferencePointButton, ui->editDisplayPlaneButton,
                             ui->editScenePropButton})
    {
        connect(edit, &QPushButton::clicked, tab, &OpenRGB3DSpatialTab::EditSelectedSceneObject);
    }
    connect(ui->displayPlaneCaptureCombo, &QComboBox::currentIndexChanged, tab,
            &OpenRGB3DSpatialTab::displayPlaneCaptureComboChanged);
    connect(ui->displayPlaneCaptureRefreshButton, &QPushButton::clicked, tab,
            &OpenRGB3DSpatialTab::refreshDisplayPlaneCaptureComboClicked);
}

void SceneObjectEditHostPanel::showSelectedObject()
{
    const SceneObject          object = tab_->SelectedSceneObject();
    const ControllerTransform* device = tab_->SelectedDevice();

    ui->titleLabel->setText(tab_->SceneEntryText(object));
    ui->spacingPanel->setVisible(device != nullptr);
    if(device)
    {
        ui->spacingPanel->setTransformIndex(object.index);
        ui->spacingPanel->setSpacingMm(device->led_spacing_mm_x, device->led_spacing_mm_y, device->led_spacing_mm_z);
        ui->spacingPanel->setLightOutputLm(device->light_output_lm);
    }

    const bool is_plane = object.kind == SceneObjectKind::DisplayPlane;
    ui->editLayoutButton->setVisible(device && device->virtual_controller);
    ui->editReferencePointButton->setVisible(object.kind == SceneObjectKind::ReferencePoint);
    ui->editDisplayPlaneButton->setVisible(is_plane);
    ui->editScenePropButton->setVisible(object.kind == SceneObjectKind::SceneProp);
    ui->displayPlaneCaptureRow->setVisible(is_plane);
}
