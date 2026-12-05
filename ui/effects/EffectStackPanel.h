// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef EFFECTSTACKPANEL_H
#define EFFECTSTACKPANEL_H

#include <QGroupBox>

class QListWidget;
class QMenu;
class QPushButton;
class QToolButton;
class EffectLayerDelegate;

namespace Ui {
class EffectStackPanel;
}

class OpenRGB3DSpatialTab;

/** The effect stack (Documentation/UI-Cards.md): play / stop and a Presets menu on top, one-line
    layer rows (drag to reorder, eye, blend badge, right-click for more), then Add layer. */
class EffectStackPanel : public QGroupBox
{
    Q_OBJECT

public:
    explicit EffectStackPanel(QWidget* parent = nullptr);
    ~EffectStackPanel() override;

    void bindTab(OpenRGB3DSpatialTab* tab);

    QListWidget* stackList() const;
    /** Saved stack presets: the data behind the Presets menu (not shown). */
    QListWidget* presetsList() const;
    QPushButton* startAllButton() const;
    QPushButton* stopAllButton() const;
    QPushButton* addLayerButton() const { return add_layer_; }

    /** Play / stop enabled state and the rows' status dots. */
    void setRunning(bool running);

private:
    void rebuildPresetsMenu();

    Ui::EffectStackPanel* ui = nullptr;
    OpenRGB3DSpatialTab* tab_ = nullptr;
    EffectLayerDelegate* delegate_ = nullptr;
    QToolButton* play_ = nullptr;
    QToolButton* stop_ = nullptr;
    QToolButton* presets_ = nullptr;
    QMenu* presets_menu_ = nullptr;
    QPushButton* add_layer_ = nullptr;
    QPushButton* remove_layer_ = nullptr;
};

#endif
