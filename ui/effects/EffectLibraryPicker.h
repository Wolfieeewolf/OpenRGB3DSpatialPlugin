// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QFrame>
#include <QStyledItemDelegate>

class QButtonGroup;
class QComboBox;
class QVBoxLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPushButton;

/** A library tile: icon box, name, and where it comes from (category or game). */
class EffectTileDelegate : public QStyledItemDelegate
{
    Q_OBJECT

public:
    static constexpr int kTileWidth = 136;
    static constexpr int kTileHeight = 82;

    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;
};

/** "Add layer" popup (Documentation/UI-Cards.md): search and game filter, category chips, effect
    tiles, and a footer with the chosen effect and Add layer. It borrows the library's search box,
    game filter and list, so the tab fills it exactly as before; the chips drive the hidden category
    combo. Double-click or Enter on a tile also adds it. */
class EffectLibraryPicker : public QFrame
{
    Q_OBJECT

public:
    EffectLibraryPicker(QComboBox* category_combo,
                        QLineEdit* search,
                        QComboBox* game_combo,
                        QListWidget* list,
                        QWidget* parent);

    /** Rebuild the chips from the category combo (after the categories change). */
    void rebuildChips();
    void showAt(QWidget* anchor);

signals:
    void addRequested(QListWidgetItem* item);

protected:
    /* A click anywhere else in OpenRGB closes it; switching to another app does not. */
    bool eventFilter(QObject* watched, QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    void updateFooter();

    QComboBox* category_combo_ = nullptr;
    QListWidget* list_ = nullptr;
    QWidget* chips_ = nullptr;
    QVBoxLayout* chips_layout_ = nullptr;
    QButtonGroup* chip_group_ = nullptr;
    QLabel* footer_text_ = nullptr;
    QPushButton* add_ = nullptr;
};
