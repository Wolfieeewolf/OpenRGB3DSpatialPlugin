// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef EFFECTLIBRARYPANEL_H
#define EFFECTLIBRARYPANEL_H

#include "PluginCard.h"

#include <QStyledItemDelegate>

class QComboBox;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPoint;

class OpenRGB3DSpatialTab;

/** One library row: category icon, effect name and a + that adds it. */
class EffectLibraryRowDelegate : public QStyledItemDelegate
{
    Q_OBJECT

public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    bool editorEvent(QEvent* event, QAbstractItemModel* model, const QStyleOptionViewItem& option,
                     const QModelIndex& index) override;

signals:
    void addClicked(int row);
};

/** The Effect Library card at the top of the Run column (Documentation/UI-Cards.md): search,
    category and game filters, then the effects. The row's +, a double-click, Enter or the
    right-click menu adds an effect as a new layer. The tab fills the filters and the list. */
class EffectLibraryPanel : public PluginCard
{
    Q_OBJECT

public:
    explicit EffectLibraryPanel(QWidget* parent = nullptr);

    void bindTab(OpenRGB3DSpatialTab* tab);

    QComboBox*   categoryCombo() const { return category_; }
    QComboBox*   gameCombo() const { return game_; }
    QLineEdit*   searchEdit() const { return search_; }
    QListWidget* libraryList() const { return list_; }

private:
    void addItem(QListWidgetItem* item);
    void showMenu(const QPoint& pos);

    OpenRGB3DSpatialTab* tab_ = nullptr;
    QLineEdit* search_ = nullptr;
    QComboBox* category_ = nullptr;
    QComboBox* game_ = nullptr;
    QListWidget* list_ = nullptr;
    EffectLibraryRowDelegate* rows_ = nullptr;
};

#endif
