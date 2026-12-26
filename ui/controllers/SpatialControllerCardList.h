// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SPATIALCONTROLLERCARDLIST_H
#define SPATIALCONTROLLERCARDLIST_H

#include "SpatialControllerEntryKey.h"
#include "SpatialControllerCardWidget.h"
#include <QWidget>
#include <vector>

class QScrollArea;
class QVBoxLayout;
class OpenRGB3DSpatialTab;

namespace Ui {
class SpatialControllerCardList;
}

class SpatialControllerCardList : public QWidget
{
    Q_OBJECT

public:
    explicit SpatialControllerCardList(QWidget* parent = nullptr);
    ~SpatialControllerCardList() override;

    void rebuildAvailable(OpenRGB3DSpatialTab* host);
    void rebuildInScene(OpenRGB3DSpatialTab* host);

    void setSelectedSceneRow(int scene_list_row);
    void setSelectedAvailableKey(const SpatialControllerEntryKey& key);

signals:
    void sceneSelectionChanged(int scene_list_row);

private:
    void clearWidgets();
    void applyAvailableSelection();
    void applySceneSelection();
    SpatialControllerCardWidget* widgetForAvailableKey(const SpatialControllerEntryKey& key) const;
    SpatialControllerCardWidget* widgetForSceneRow(int scene_list_row) const;

    Ui::SpatialControllerCardList*             ui = nullptr;
    QScrollArea*                               scroll_area_;
    QWidget*                                   content_widget_;
    QVBoxLayout*                               content_layout_;
    std::vector<SpatialControllerCardWidget*>  cards_;
    SpatialControllerEntryKey                  selected_available_key_;
    int                                        selected_scene_row_;
};

#endif
