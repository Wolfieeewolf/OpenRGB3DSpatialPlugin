// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef OBJECTCREATORTABPANEL_H
#define OBJECTCREATORTABPANEL_H

#include <QWidget>

class EffectInfoLabel;
class QLabel;
class QListWidget;
class QPushButton;
class QComboBox;
class ZonesPanel;
class ActionsPanel;
class TriggersPanel;
class PluginInlineEditor;
class PluginWrapTabBar;

namespace Ui {
class ObjectCreatorTabPanel;
}

class OpenRGB3DSpatialTab;

class ObjectCreatorTabPanel : public QWidget
{
    Q_OBJECT

public:
    explicit ObjectCreatorTabPanel(QWidget* parent = nullptr);
    ~ObjectCreatorTabPanel() override;

    void bindTab(OpenRGB3DSpatialTab* tab);

    void showCustomControllerSection();
    void showReferencePointSection();
    void showDisplayPlaneSection();
    void showScenePropSection();
    void showZoneSection();
    void showActionsSection();
    void showTriggersSection();

    /** The edit tile under the lists: reference point, display plane and scene prop forms open here. */
    PluginInlineEditor* inlineEditor() const { return inline_editor_; }

    QLabel*         statusLabel() const;
    QListWidget*    customControllersList() const;
    QWidget*        customControllersEmptyLabel() const;
    QPushButton*    exportCustomControllerButton() const;
    QPushButton*    editCustomControllerButton() const;
    QPushButton*    deleteCustomControllerButton() const;
    QListWidget*    referencePointsList() const;
    QWidget*        refPointsEmptyLabel() const;
    QPushButton*    createReferencePointButton() const;
    QPushButton*    editReferencePointButton() const;
    QPushButton*    removeRefPointButton() const;
    QListWidget*    displayPlanesList() const;
    QWidget*        displayPlanesEmptyLabel() const;
    QPushButton*    createDisplayPlaneButton() const;
    QPushButton*    editDisplayPlaneButton() const;
    QPushButton*    removeDisplayPlaneButton() const;
    QComboBox*      displayPlaneCaptureCombo() const;
    QPushButton*    displayPlaneCaptureRefreshButton() const;
    QListWidget*    scenePropsList() const;
    QWidget*        scenePropsEmptyLabel() const;
    QPushButton*    createScenePropButton() const;
    QPushButton*    editScenePropButton() const;
    QPushButton*    removeScenePropButton() const;
    ZonesPanel*     zonesPanel() const;
    ActionsPanel* actionsPanel() const;
    TriggersPanel* triggersPanel() const;

private slots:
    void onObjectTypeChanged(int index);
    void onReferencePointListRowChanged(int list_row);

private:
    enum ObjectTypeIndex
    {
        ObjectTypeCustomController = 1,
        ObjectTypeReferencePoint = 2,
        ObjectTypeDisplayPlane = 3,
        ObjectTypeZone = 4,
        ObjectTypeActions = 5,
        ObjectTypeTriggers = 6,
        ObjectTypeSceneProp = 7,
    };

    void applyVisualStyles();
    void setObjectTypeIndex(int index);
    void buildScenePropsPage();

    Ui::ObjectCreatorTabPanel* ui;
    OpenRGB3DSpatialTab*       host_tab_ = nullptr;
    bool                       bound_ = false;

    QWidget*        scene_props_page_ = nullptr;
    QListWidget*    scene_props_list_ = nullptr;
    EffectInfoLabel* scene_props_empty_label_ = nullptr;
    QPushButton*    create_scene_prop_button_ = nullptr;
    QPushButton*    edit_scene_prop_button_ = nullptr;
    QPushButton*    remove_scene_prop_button_ = nullptr;
    PluginInlineEditor* inline_editor_ = nullptr;
    PluginWrapTabBar*   tab_bar_ = nullptr;
};

#endif
