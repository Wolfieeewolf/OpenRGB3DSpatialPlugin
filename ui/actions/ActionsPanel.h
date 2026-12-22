// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "ActionPlayer.h"
#include "filesystem.h"
#include <QElapsedTimer>
#include <QGroupBox>
#include <QString>

class QTimer;
class ActionEditorDialog;

namespace Ui {
class ActionsPanel;
}

class OpenRGB3DSpatialTab;

class ActionsPanel : public QGroupBox
{
    Q_OBJECT

public:
    explicit ActionsPanel(QWidget* parent = nullptr);
    ~ActionsPanel() override;

    void bindTab(OpenRGB3DSpatialTab* tab);
    void stopPreview(const QString& status = QString());
    /** Stop, and never call the tab again: it is about to be destroyed, before its panels. */
    void releaseTab();

private slots:
    void onRefresh();
    void onCategoryFilterChanged();
    void onPreview();
    void onStop();
    void onNew();
    void onEdit();
    void onDelete();
    void onImport();
    void onExport();
    void onTick();
    void onSelectionChanged();
    void onEditorSaved(const QString& path);
    void onEditorPreviewStarted();

private:
    void setPlayingUi(bool playing);
    void rebuildCategoryCombo();
    void populateList();
    void selectPathInList(const QString& path);
    filesystem::path triggerEffectsDir() const;
    /** Directory for New/Import: selected category folder, or root when All/(root). */
    filesystem::path selectedEffectsSaveDir() const;
    ActionEditorDialog* ensureEditor();
    QString pathFromItem(class QListWidgetItem* item) const;
    QString selectedCategoryFilter() const;

    Ui::ActionsPanel* ui = nullptr;
    OpenRGB3DSpatialTab* tab_ = nullptr;
    QTimer* timer_ = nullptr;
    ActionEditorDialog* editor_ = nullptr;
    Action::Player player_;
    QElapsedTimer wall_;
    int last_elapsed_ms_ = 0;
    bool bound_ = false;
};
