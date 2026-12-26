// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SPATIALCONTROLLERCARDWIDGET_H
#define SPATIALCONTROLLERCARDWIDGET_H

#include "SpatialControllerEntryKey.h"
#include <QString>
#include <QWidget>

class QResizeEvent;
class QShowEvent;
class QComboBox;

namespace Ui {
class SpatialControllerCardWidget;
}

class OpenRGB3DSpatialTab;

class SpatialControllerCardWidget : public QWidget
{
    Q_OBJECT

public:
    enum class Mode
    {
        Available,
        InScene,
    };

    SpatialControllerCardWidget(Mode mode,
                                const QString& title,
                                const QString& subtitle,
                                const SpatialControllerEntryKey& key,
                                OpenRGB3DSpatialTab* host,
                                int scene_list_row,
                                QWidget* parent);
    ~SpatialControllerCardWidget() override;

    Mode                       mode() const { return mode_; }
    SpatialControllerEntryKey  key() const { return key_; }
    int                        sceneListRow() const { return scene_list_row_; }


    void setRowSelected(bool selected);
    void refreshFromHost();

protected:
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

signals:
    void cardActivated(const SpatialControllerEntryKey& key);
    void addRequested(const SpatialControllerEntryKey& key, int granularity, int item_index);
    void removeRequested(int scene_list_row);
    void editRequested(int scene_list_row);

private slots:
    void granularityChanged(int index);
    void itemChanged(int index);
    void actionClicked();
    void editClicked();

private:
    void applyGranularityComboStyle(QComboBox* combo);
    void applyItemComboStyle(QComboBox* combo);
    void rebuildItemCombo();
    void updateActionIcon();
    void updateActionEnabled();
    void updateNameLabelLayout();
    void applyColumnStretches();
    int  nameLabelContentWidth() const;

    static constexpr int kLastContentColumn = 3;
    static constexpr int kActionColumn      = 4;

    Ui::SpatialControllerCardWidget* ui = nullptr;

    Mode                      mode_;
    QString                   title_text_;
    QString                   subtitle_text_;
    SpatialControllerEntryKey key_;
    /** An OpenRGB device not placed yet: pick the whole device, a zone or one LED to add. */
    bool                      choose_part_;
    OpenRGB3DSpatialTab*      host_;
    int                       scene_list_row_;
    bool                      row_selected_ = false;
};

#endif
