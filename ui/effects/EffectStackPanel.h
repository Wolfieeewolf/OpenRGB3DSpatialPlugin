// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef EFFECTSTACKPANEL_H
#define EFFECTSTACKPANEL_H

#include "PluginCard.h"

class QLabel;
class QListWidget;
class QMenu;
class QPushButton;

class OpenRGB3DSpatialTab;

/** The Effect Layers card under the library (Documentation/UI-Cards.md): a Presets menu in the
    header, the layer rows (drag to reorder, ON / OFF, blend button, right-click for more), then
    Start all, Stop all and Remove. */
class EffectStackPanel : public PluginCard
{
    Q_OBJECT

public:
    explicit EffectStackPanel(QWidget* parent = nullptr);

    void bindTab(OpenRGB3DSpatialTab* tab);

    QListWidget* stackList() const { return list_; }
    /** Saved stack presets: the data behind the Presets menu (not shown). */
    QListWidget* presetsList() const { return presets_; }
    QPushButton* startAllButton() const { return start_all_; }
    QPushButton* stopAllButton() const { return stop_all_; }

    /** After the rows are rebuilt: the hint line and Remove follow whether there are any. */
    void layersChanged();

private:
    void rebuildPresetsMenu();

    OpenRGB3DSpatialTab* tab_ = nullptr;
    QLabel* hint_ = nullptr;
    QListWidget* list_ = nullptr;
    QListWidget* presets_ = nullptr;
    QMenu* presets_menu_ = nullptr;
    QPushButton* start_all_ = nullptr;
    QPushButton* stop_all_ = nullptr;
    QPushButton* remove_ = nullptr;
};

#endif