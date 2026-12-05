// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QHash>
#include <QPixmap>
#include <QStyledItemDelegate>

/** One-line layer row for the effect stack list (Documentation/UI-Cards.md): drag handle, effect
    icon, name, status dot, blend badge and eye toggle, painted from the host palette. The list
    keeps its own selection and drag-to-reorder; clicks on the eye or blend badge are reported. */
class EffectLayerDelegate : public QStyledItemDelegate
{
    Q_OBJECT

public:
    enum Role
    {
        RoleEnabled = Qt::UserRole + 10, /* bool: layer on (eye open) */
        RoleBlend,                       /* QString: blend mode name for the badge */
        RoleCategory,                    /* QString: effect library category (icon) */
        RoleRunning,                     /* bool: the stack is playing (status dot) */
    };

    explicit EffectLayerDelegate(QObject* parent = nullptr);

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    bool editorEvent(QEvent* event, QAbstractItemModel* model, const QStyleOptionViewItem& option,
                     const QModelIndex& index) override;

signals:
    void eyeClicked(int row);
    /** global_pos: where a menu for the blend modes should open. */
    void blendClicked(int row, const QPoint& global_pos);

private:
    struct Parts
    {
        QRect grip;
        QRect icon;
        QRect name;
        QRect dot;
        QRect blend;
        QRect eye;
    };
    static Parts Layout(const QRect& rect, const QFontMetrics& small_fm, const QString& blend);
    QPixmap Icon(int icon, const QPalette& palette, bool muted) const;

    mutable QHash<quint64, QPixmap> icons_;
};
