// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef EFFECTSURFACESPANEL_H
#define EFFECTSURFACESPANEL_H

#include <QWidget>

#include <utility>
#include <vector>

class QCheckBox;
class SpatialEffect3D;

namespace Ui {
class EffectSurfacesPanel;
}

class EffectSurfacesPanel : public QWidget
{
public:
    explicit EffectSurfacesPanel(int surface_mask, SpatialEffect3D* host, QWidget* parent = nullptr);
    ~EffectSurfacesPanel() override;

    /** Tick the surfaces in the mask, without telling the effect. */
    void showMask(int surface_mask);

private:
    Ui::EffectSurfacesPanel* ui = nullptr;
    std::vector<std::pair<QCheckBox*, int>> checks_;
};

#endif
