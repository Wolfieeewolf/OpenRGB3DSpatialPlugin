// SPDX-License-Identifier: GPL-2.0-or-later

#include "ObjectCreatorTabPanel.h"

#include "ActionsPanel.h"
#include "DisplayPlaneCaptureUi.h"
#include "EffectSliderPromote.h"
#include "EffectInfoLabel.h"
#include "TriggersPanel.h"
#include "OpenRGB3DSpatialTab.h"
#include "PluginCard.h"
#include "PluginCardSection.h"
#include "PluginInlineEditor.h"
#include "PluginWrapTabBar.h"
#include "PluginUiUtils.h"
#include "ZonesPanel.h"
#include "ui_ObjectCreatorTabPanel.h"

#include <QComboBox>
#include <QFont>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QString>
#include <QVBoxLayout>
#include <Qt>

namespace
{
/* Puts a page's list, help and buttons into one tile named after the page (Documentation/UI-Cards.md).
   The page's trailing spacer goes; a stretch below the tile replaces it. */
void TilePage(QWidget* page, const QString& title)
{
    QBoxLayout* layout = page ? qobject_cast<QBoxLayout*>(page->layout()) : nullptr;
    if(!layout)
    {
        return;
    }
    PluginCardSection* tile = new PluginCardSection(title, page);
    while(layout->count() > 0)
    {
        const int stretch = layout->stretch(0);
        QLayoutItem* item = layout->takeAt(0);
        if(item->spacerItem())
        {
            delete item;
        }
        else if(QWidget* w = item->widget())
        {
            tile->body()->addWidget(w, stretch);
            delete item;
        }
        else if(QLayout* sub = item->layout())
        {
            sub->setParent(nullptr);
            tile->body()->addLayout(sub, stretch);
        }
    }
    layout->addWidget(tile);
    layout->addStretch(1);
}
}

ObjectCreatorTabPanel::ObjectCreatorTabPanel(QWidget* parent)
    : QWidget(parent)
    , ui(new Ui::ObjectCreatorTabPanel)
{
    ui->setupUi(this);
    buildScenePropsPage();
    TilePage(ui->customPage, tr("Controller layouts"));
    TilePage(ui->referencePage, tr("Reference points"));
    TilePage(ui->displayPage, tr("Display planes"));
    TilePage(scene_props_page_, tr("Scene props"));
    TilePage(ui->zonePage, tr("Zones"));
    TilePage(ui->actionsPage, tr("Actions"));
    TilePage(ui->triggersPage, tr("Triggers"));
    for(QWidget* panel : {static_cast<QWidget*>(ui->zonesPanel), static_cast<QWidget*>(ui->actionsPanel),
                          static_cast<QWidget*>(ui->triggersPanel)})
    {
        if(panel && panel->layout())
        {
            panel->layout()->setContentsMargins(0, 0, 0, 0);
            /* Like TilePage: spacers go, or they take the card's spare height as a gap under the buttons. */
            QLayout* layout = panel->layout();
            for(int i = layout->count() - 1; i >= 0; --i)
            {
                if(layout->itemAt(i)->spacerItem())
                {
                    delete layout->takeAt(i);
                }
            }
        }
        /* The tile already names the page: no second "Zones" / "Triggers" heading inside it. */
        if(QGroupBox* box = qobject_cast<QGroupBox*>(panel))
        {
            box->setTitle(QString());
            box->setFlat(true);
            PluginCardSection::HideGroupBoxFrame(box);
        }
    }

    /* One card: a tab per object type over its page, the status line under it. */
    PluginCard* card = new PluginCard(this);
    card->setTitle(tr("Object Creator"));
    tab_bar_ = new PluginWrapTabBar(card);
    const struct
    {
        const char* label;
        const char* tip;
        int         type;
    } tabs[] = {{QT_TR_NOOP("Layouts"), QT_TR_NOOP("Custom controller layouts"), ObjectTypeCustomController},
                {QT_TR_NOOP("Points"), QT_TR_NOOP("Reference points"), ObjectTypeReferencePoint},
                {QT_TR_NOOP("Displays"), QT_TR_NOOP("Display planes (screens)"), ObjectTypeDisplayPlane},
                {QT_TR_NOOP("Props"), QT_TR_NOOP("Scene props"), ObjectTypeSceneProp},
                {QT_TR_NOOP("Zones"), QT_TR_NOOP("Zones"), ObjectTypeZone},
                {QT_TR_NOOP("Actions"), QT_TR_NOOP("Trigger actions"), ObjectTypeActions},
                {QT_TR_NOOP("Triggers"), QT_TR_NOOP("Triggers"), ObjectTypeTriggers}};
    for(const auto& tab : tabs)
    {
        const int i = tab_bar_->addTab(tr(tab.label));
        tab_bar_->setTabData(i, tab.type);
        tab_bar_->setTabToolTip(i, tr(tab.tip));
    }
    ui->mainLayout->removeWidget(ui->statusLabel);
    ui->mainLayout->removeWidget(ui->contentStack);
    card->body()->addWidget(tab_bar_);
    card->body()->addWidget(ui->contentStack);
    card->body()->addWidget(ui->statusLabel);
    ui->mainLayout->addWidget(card);

    /* Edit forms open in a second card under it, not as pop-ups. */
    inline_editor_ = new PluginInlineEditor(this);
    ui->mainLayout->addWidget(inline_editor_);
    ui->mainLayout->addStretch(1);
    ui->contentStack->setCurrentWidget(ui->customPage);
    PluginUiFitStackToCurrent(ui->contentStack);
    applyVisualStyles();
}

ObjectCreatorTabPanel::~ObjectCreatorTabPanel()
{
    delete ui;
}

void ObjectCreatorTabPanel::applyVisualStyles()
{
    PluginUiApplyMutedSecondaryLabel(ui->customSubtitleLabel->label());
    PluginUiApplyItalicSecondaryLabel(ui->customControllersEmptyLabel->label());
    ui->customControllersEmptyLabel->label()->setAlignment(Qt::AlignHCenter);

    PluginUiApplyMutedSecondaryLabel(ui->refSubtitleLabel->label());
    PluginUiApplyItalicSecondaryLabel(ui->refPointsEmptyLabel->label());
    ui->refPointsEmptyLabel->label()->setAlignment(Qt::AlignHCenter);

    PluginUiApplyMutedSecondaryLabel(ui->displaySubtitleLabel->label());
    PluginUiApplyItalicSecondaryLabel(ui->displayPlanesEmptyLabel->label());
    ui->displayPlanesEmptyLabel->label()->setAlignment(Qt::AlignHCenter);

    if(scene_props_empty_label_)
    {
        PluginUiApplyItalicSecondaryLabel(scene_props_empty_label_->label());
        scene_props_empty_label_->setAlignment(Qt::AlignHCenter);
    }
}

void ObjectCreatorTabPanel::bindTab(OpenRGB3DSpatialTab* tab)
{
    if(!tab || bound_)
    {
        return;
    }

    host_tab_ = tab;
    bound_ = true;

    ui->importCustomControllerButton->setToolTip(
        tr("Copy portable preset .json files into the controllers folder (see OpenRGB3DSpatialPresets on GitHub). "
           "Use controller_name = OpenRGB device name and controller_location \"1:1\"."));
    ui->exportCustomControllerButton->setToolTip(
        tr("Export selected layout as a portable preset JSON (OpenRGB device names, location \"1:1\", "
           "category/brand/model) into the presets-style controllers/<category>/<brand>/ path"));
    ui->editCustomControllerButton->setToolTip(
        tr("Edit layout and preset filing fields (category, brand, model)"));
    ui->editReferencePointButton->setToolTip(QStringLiteral("Edit selected reference point"));
    ui->editDisplayPlaneButton->setToolTip(QStringLiteral("Edit selected display plane name and size"));
    ui->displayCaptureCaption->setText(DisplayPlaneCaptureUi::Caption());
    ui->displayCaptureCombo->setToolTip(DisplayPlaneCaptureUi::ComboToolTip());
    ui->displayCaptureRefreshButton->setToolTip(DisplayPlaneCaptureUi::RefreshToolTip());
    ui->displaySubtitleLabel->setText(DisplayPlaneCaptureUi::ObjectCreatorSubtitle());
    /* Caption and picker on one line, Refresh full width under them. */
    ui->displayCaptureCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    connect(ui->customControllersList, &QListWidget::currentRowChanged, tab,
            &OpenRGB3DSpatialTab::customControllerSelectionChanged);
    connect(ui->createCustomControllerButton, &QPushButton::clicked, tab,
            &OpenRGB3DSpatialTab::createCustomControllerClicked);
    connect(ui->importCustomControllerButton, &QPushButton::clicked, tab,
            &OpenRGB3DSpatialTab::importCustomControllerClicked);
    ui->fromDeviceCustomControllerButton->setToolTip(
        tr("Make layouts from devices that report their own size and LED positions "
           "(Windows Dynamic Lighting). A starting point to check and correct with Edit."));
    connect(ui->fromDeviceCustomControllerButton, &QPushButton::clicked, tab,
            &OpenRGB3DSpatialTab::createLayoutFromDeviceClicked);
#ifndef _WIN32
    ui->fromDeviceCustomControllerButton->hide();
#endif
    connect(ui->exportCustomControllerButton, &QPushButton::clicked, tab,
            &OpenRGB3DSpatialTab::exportCustomControllerClicked);
    connect(ui->editCustomControllerButton, &QPushButton::clicked, tab,
            &OpenRGB3DSpatialTab::editCustomControllerClicked);
    connect(ui->deleteCustomControllerButton, &QPushButton::clicked, tab,
            &OpenRGB3DSpatialTab::deleteCustomControllerClicked);

    connect(ui->referencePointsList, &QListWidget::currentRowChanged, this,
            &ObjectCreatorTabPanel::onReferencePointListRowChanged);
    connect(ui->referencePointsList, &QListWidget::currentRowChanged, tab,
            &OpenRGB3DSpatialTab::referencePointsListSelectionChanged);
    connect(ui->createReferencePointButton, &QPushButton::clicked, tab,
            &OpenRGB3DSpatialTab::addRefPointClicked);
    connect(ui->editReferencePointButton, &QPushButton::clicked, tab,
            &OpenRGB3DSpatialTab::editReferencePointClicked);
    connect(ui->removeRefPointButton, &QPushButton::clicked, tab,
            &OpenRGB3DSpatialTab::removeRefPointClicked);

    connect(ui->displayPlanesList, &QListWidget::currentRowChanged, tab,
            &OpenRGB3DSpatialTab::displayPlaneSelected);
    connect(ui->displayPlanesList, &QListWidget::currentRowChanged, tab,
            &OpenRGB3DSpatialTab::displayPlanesListSelectionChanged);
    connect(ui->createDisplayPlaneButton, &QPushButton::clicked, tab,
            &OpenRGB3DSpatialTab::addDisplayPlaneClicked);
    connect(ui->editDisplayPlaneButton, &QPushButton::clicked, tab,
            &OpenRGB3DSpatialTab::editDisplayPlaneClicked);
    connect(ui->removeDisplayPlaneButton, &QPushButton::clicked, tab,
            &OpenRGB3DSpatialTab::removeDisplayPlaneClicked);

    if(create_scene_prop_button_)
    {
        connect(create_scene_prop_button_, &QPushButton::clicked, tab,
                &OpenRGB3DSpatialTab::addScenePropClicked);
        connect(edit_scene_prop_button_, &QPushButton::clicked, tab,
                &OpenRGB3DSpatialTab::editScenePropClicked);
        connect(remove_scene_prop_button_, &QPushButton::clicked, tab,
                &OpenRGB3DSpatialTab::removeScenePropClicked);
        connect(scene_props_list_, &QListWidget::currentRowChanged, tab,
                &OpenRGB3DSpatialTab::scenePropsListSelectionChanged);
    }
    connect(ui->displayCaptureCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), tab,
            &OpenRGB3DSpatialTab::displayPlaneCaptureComboChanged);
    connect(ui->displayCaptureRefreshButton, &QPushButton::clicked, tab,
            &OpenRGB3DSpatialTab::refreshDisplayPlaneCaptureComboClicked);

    if(ui->zonesPanel)
    {
        ui->zonesPanel->bindTab(tab);
    }
    if(ui->actionsPanel)
    {
        ui->actionsPanel->bindTab(tab);
    }
    if(ui->triggersPanel)
    {
        ui->triggersPanel->bindTab(tab);
    }

    PluginUiWireListDestructiveDelete(
        ui->customControllersList,
        ui->deleteCustomControllerButton,
        tr("Delete controller"),
        tr("Delete selected custom controller"),
        tr("Remove selected custom controller from library (remove from 3D scene first if in use)."));
    PluginUiWireListDestructiveDelete(
        ui->referencePointsList,
        ui->removeRefPointButton,
        tr("Delete reference point"),
        tr("Delete selected reference point"),
        tr("Delete selected reference point."));
    PluginUiWireListDestructiveDelete(
        ui->displayPlanesList,
        ui->removeDisplayPlaneButton,
        tr("Delete display plane"),
        tr("Delete selected display plane"),
        tr("Delete selected display plane."));
    if(scene_props_list_ && remove_scene_prop_button_)
    {
        PluginUiWireListDestructiveDelete(
            scene_props_list_,
            remove_scene_prop_button_,
            tr("Delete scene prop"),
            tr("Delete selected scene prop"),
            tr("Delete selected scene prop."));
    }

    tab_bar_->onCurrentChanged([this](int i) { onObjectTypeChanged(tab_bar_->tabData(i).toInt()); });
    onObjectTypeChanged(tab_bar_->tabData(tab_bar_->currentIndex()).toInt());
}

void ObjectCreatorTabPanel::onObjectTypeChanged(int index)
{
    if(!host_tab_)
    {
        return;
    }

    inline_editor_->cancel();
    switch(index)
    {
        case ObjectTypeCustomController:
            ui->contentStack->setCurrentWidget(ui->customPage);
            break;
        case ObjectTypeReferencePoint:
            ui->contentStack->setCurrentWidget(ui->referencePage);
            break;
        case ObjectTypeDisplayPlane:
            ui->contentStack->setCurrentWidget(ui->displayPage);
            host_tab_->UpdateDisplayPlanesList();
            host_tab_->RefreshDisplayPlaneDetails();
            break;
        case ObjectTypeSceneProp:
            if(scene_props_page_)
            {
                ui->contentStack->setCurrentWidget(scene_props_page_);
            }
            host_tab_->UpdateScenePropsList();
            break;
        case ObjectTypeZone:
            ui->contentStack->setCurrentWidget(ui->zonePage);
            host_tab_->UpdateZonesList();
            break;
        case ObjectTypeActions:
            ui->contentStack->setCurrentWidget(ui->actionsPage);
            break;
        case ObjectTypeTriggers:
            ui->contentStack->setCurrentWidget(ui->triggersPage);
            break;
        default:
            break;
    }
}

void ObjectCreatorTabPanel::setObjectTypeIndex(int index)
{
    for(int i = 0; i < tab_bar_->count(); ++i)
    {
        if(tab_bar_->tabData(i).toInt() == index)
        {
            if(tab_bar_->currentIndex() != i)
            {
                tab_bar_->setCurrentIndex(i);   /* currentChanged shows the page */
            }
            else
            {
                onObjectTypeChanged(index);
            }
            return;
        }
    }
}

void ObjectCreatorTabPanel::showCustomControllerSection()
{
    setObjectTypeIndex(ObjectTypeCustomController);
}

void ObjectCreatorTabPanel::showReferencePointSection()
{
    setObjectTypeIndex(ObjectTypeReferencePoint);
}

void ObjectCreatorTabPanel::showDisplayPlaneSection()
{
    setObjectTypeIndex(ObjectTypeDisplayPlane);
}

void ObjectCreatorTabPanel::showScenePropSection()
{
    setObjectTypeIndex(ObjectTypeSceneProp);
}

void ObjectCreatorTabPanel::showZoneSection()
{
    setObjectTypeIndex(ObjectTypeZone);
}

void ObjectCreatorTabPanel::showActionsSection()
{
    setObjectTypeIndex(ObjectTypeActions);
}

void ObjectCreatorTabPanel::showTriggersSection()
{
    setObjectTypeIndex(ObjectTypeTriggers);
}

void ObjectCreatorTabPanel::onReferencePointListRowChanged(int list_row)
{
    if(!host_tab_)
    {
        return;
    }
    host_tab_->refPointSelected(host_tab_->ReferencePointIndexFromListRow(list_row));
}

void ObjectCreatorTabPanel::buildScenePropsPage()
{

    scene_props_page_ = new QWidget(ui->contentStack);
    QVBoxLayout* layout = new QVBoxLayout(scene_props_page_);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(8);

    EffectInfoLabel* subtitle = new EffectInfoLabel(scene_props_page_);
    subtitle->setText(tr(
        "Non-RGB meshes and shapes for the room (decor / blockers). "
        "Create one here, then add it to the 3D view from Available Controllers. "
        "Place it with the gizmo; Edit changes mesh, colours and faces."));
    PluginUiApplyMutedSecondaryLabel(subtitle->label());
    layout->addWidget(subtitle);

    scene_props_list_ = new QListWidget(scene_props_page_);
    scene_props_list_->setMinimumHeight(120);
    layout->addWidget(scene_props_list_, 1);

    scene_props_empty_label_ = new EffectInfoLabel(scene_props_page_);
    scene_props_empty_label_->setText(
        tr("No scene props yet. Press New scene prop to add one."));
    scene_props_empty_label_->label()->setWordWrap(true);
    layout->addWidget(scene_props_empty_label_);

    create_scene_prop_button_ = new QPushButton(tr("New scene prop"), scene_props_page_);
    layout->addWidget(create_scene_prop_button_);

    QWidget* row = new QWidget(scene_props_page_);
    QHBoxLayout* row_layout = new QHBoxLayout(row);
    row_layout->setContentsMargins(0, 0, 0, 0);
    edit_scene_prop_button_ = new QPushButton(tr("Edit"), row);
    remove_scene_prop_button_ = new QPushButton(tr("Delete"), row);
    edit_scene_prop_button_->setEnabled(false);
    remove_scene_prop_button_->setEnabled(false);
    edit_scene_prop_button_->setToolTip(tr("Edit selected scene prop mesh, colours, and faces"));
    remove_scene_prop_button_->setToolTip(tr("Delete selected scene prop"));
    row_layout->addWidget(edit_scene_prop_button_);
    row_layout->addWidget(remove_scene_prop_button_);
    layout->addWidget(row);

    layout->addStretch(1);
    ui->contentStack->addWidget(scene_props_page_);
}

QLabel* ObjectCreatorTabPanel::statusLabel() const { return ui->statusLabel; }
QListWidget* ObjectCreatorTabPanel::customControllersList() const { return ui->customControllersList; }
QWidget* ObjectCreatorTabPanel::customControllersEmptyLabel() const { return ui->customControllersEmptyLabel; }
QPushButton* ObjectCreatorTabPanel::exportCustomControllerButton() const { return ui->exportCustomControllerButton; }
QPushButton* ObjectCreatorTabPanel::editCustomControllerButton() const { return ui->editCustomControllerButton; }
QPushButton* ObjectCreatorTabPanel::deleteCustomControllerButton() const { return ui->deleteCustomControllerButton; }
QListWidget* ObjectCreatorTabPanel::referencePointsList() const { return ui->referencePointsList; }
QWidget* ObjectCreatorTabPanel::refPointsEmptyLabel() const { return ui->refPointsEmptyLabel; }
QPushButton* ObjectCreatorTabPanel::createReferencePointButton() const { return ui->createReferencePointButton; }
QPushButton* ObjectCreatorTabPanel::editReferencePointButton() const { return ui->editReferencePointButton; }
QPushButton* ObjectCreatorTabPanel::removeRefPointButton() const { return ui->removeRefPointButton; }
QListWidget* ObjectCreatorTabPanel::displayPlanesList() const { return ui->displayPlanesList; }
QWidget* ObjectCreatorTabPanel::displayPlanesEmptyLabel() const { return ui->displayPlanesEmptyLabel; }
QPushButton* ObjectCreatorTabPanel::createDisplayPlaneButton() const { return ui->createDisplayPlaneButton; }
QPushButton* ObjectCreatorTabPanel::editDisplayPlaneButton() const { return ui->editDisplayPlaneButton; }
QPushButton* ObjectCreatorTabPanel::removeDisplayPlaneButton() const { return ui->removeDisplayPlaneButton; }
QComboBox* ObjectCreatorTabPanel::displayPlaneCaptureCombo() const { return ui->displayCaptureCombo; }
QPushButton* ObjectCreatorTabPanel::displayPlaneCaptureRefreshButton() const { return ui->displayCaptureRefreshButton; }
QListWidget* ObjectCreatorTabPanel::scenePropsList() const { return scene_props_list_; }
QWidget* ObjectCreatorTabPanel::scenePropsEmptyLabel() const { return scene_props_empty_label_; }
QPushButton* ObjectCreatorTabPanel::createScenePropButton() const { return create_scene_prop_button_; }
QPushButton* ObjectCreatorTabPanel::editScenePropButton() const { return edit_scene_prop_button_; }
QPushButton* ObjectCreatorTabPanel::removeScenePropButton() const { return remove_scene_prop_button_; }
ZonesPanel* ObjectCreatorTabPanel::zonesPanel() const { return ui->zonesPanel; }
ActionsPanel* ObjectCreatorTabPanel::actionsPanel() const { return ui->actionsPanel; }
TriggersPanel* ObjectCreatorTabPanel::triggersPanel() const { return ui->triggersPanel; }
