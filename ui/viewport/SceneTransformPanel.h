// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SCENETRANSFORMPANEL_H
#define SCENETRANSFORMPANEL_H

#include "LEDPosition3D.h"

#include <QWidget>

#include <memory>

class PositionAxisDragController;

namespace Ui {
class SceneTransformPanel;
}

class OpenRGB3DSpatialTab;

class SceneTransformPanel : public QWidget
{
    Q_OBJECT

public:
    explicit SceneTransformPanel(QWidget* parent = nullptr);
    ~SceneTransformPanel() override;

    void bindTab(OpenRGB3DSpatialTab* tab);
    /** Puts the numbers of the selected object in the controls, without moving anything. */
    void showTransform(const Transform3D& transform);
    void setControlsEnabled(bool enabled);

private:
    Ui::SceneTransformPanel* ui;
    std::unique_ptr<PositionAxisDragController> pos_x_drag_;
    std::unique_ptr<PositionAxisDragController> pos_y_drag_;
    std::unique_ptr<PositionAxisDragController> pos_z_drag_;
};

#endif
