// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QElapsedTimer>
#include <QStyledItemDelegate>

/** A row in the effect layer list (Documentation/UI-Cards.md): drag handle, ON / OFF button, the
    effect's name with the zone it plays on under it, a button with the blend mode, and a − that removes
    the layer. Painted from the host palette. The list keeps its own selection and drag-to-reorder;
    clicks on the buttons are reported. */
class EffectLayerDelegate : public QStyledItemDelegate
{
    Q_OBJECT

public:
    enum Role
    {
        RoleEnabled = Qt::UserRole + 10, /* bool: layer on */
        RoleBlend,                       /* QString: blend mode name */
        RoleZone,                        /* QString: the zone or controller it plays on */
    };

    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    bool editorEvent(QEvent* event, QAbstractItemModel* model, const QStyleOptionViewItem& option,
                     const QModelIndex& index) override;

signals:
    void toggleClicked(int row);
    /** global_pos: where a menu for the blend modes should open. */
    void blendClicked(int row, const QPoint& global_pos);
    void removeClicked(int row);

private:
    bool remove_pressed_ = false;
    QElapsedTimer since_remove_;
};
