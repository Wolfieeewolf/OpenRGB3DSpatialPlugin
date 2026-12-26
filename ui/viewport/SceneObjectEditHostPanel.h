// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SCENEOBJECTEDITHOSTPANEL_H
#define SCENEOBJECTEDITHOSTPANEL_H

#include <QWidget>

class QComboBox;
class QPushButton;

namespace Ui {
class SceneObjectEditHostPanel;
}

class OpenRGB3DSpatialTab;
class SceneObjectSpacingPanel;
class SceneTransformPanel;

class SceneObjectEditHostPanel : public QWidget
{
    Q_OBJECT

public:
    explicit SceneObjectEditHostPanel(QWidget* parent = nullptr);
    ~SceneObjectEditHostPanel() override;

    void bindTab(OpenRGB3DSpatialTab* tab);
    /** The page for whatever is selected in the room. */
    void showSelectedObject();

    SceneObjectSpacingPanel* spacingPanel() const;
    SceneTransformPanel*     transformPanel() const;
    QComboBox*               displayPlaneCaptureCombo() const;
    QPushButton*             displayPlaneCaptureRefreshButton() const;

private:
    Ui::SceneObjectEditHostPanel* ui = nullptr;
    OpenRGB3DSpatialTab*          tab_ = nullptr;
};

#endif
