// SPDX-License-Identifier: GPL-2.0-or-later

#include "EffectLibraryPanel.h"
#include "OpenRGB3DSpatialTab.h"
#include "PluginUiUtils.h"

#include <QComboBox>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QSizePolicy>

static constexpr int kRowHeight = 28;
static constexpr int kIconPx = 16;
static constexpr int kAddWidth = 28;
static constexpr int kRoleCategory = Qt::UserRole + 1;

static QRect AddRect(const QRect& row)
{
    return QRect(row.right() - kAddWidth + 1, row.top(), kAddWidth, row.height());
}

void EffectLibraryRowDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const
{
    /* The "no presets installed" note is a widget of its own. */
    if(index.data(Qt::UserRole).toString().isEmpty())
    {
        return;
    }
    painter->save();
    const QPalette& pal = option.palette;
    PluginTheme::PaintListRow(*painter, option);

    const QRect r = option.rect;
    const int icon_top = r.center().y() - kIconPx / 2 + 1;
    const QRect icon(r.left() + 8, icon_top, kIconPx, kIconPx);
    PluginTheme::MakeIcon(PluginTheme::IconForCategory(index.data(kRoleCategory).toString()), pal, kIconPx)
        .paint(painter, icon);

    const QRect add = AddRect(r);
    PluginTheme::MakeIcon(PluginTheme::Icon::Add, pal, kIconPx)
        .paint(painter, QRect(add.center().x() - kIconPx / 2 + 1, icon_top, kIconPx, kIconPx));

    const QRect name(icon.right() + 9, r.top(), add.left() - icon.right() - 13, r.height());
    painter->setFont(option.font);
    painter->setPen(pal.color(QPalette::WindowText));
    painter->drawText(name, Qt::AlignVCenter | Qt::AlignLeft,
                      QFontMetrics(option.font).elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideRight,
                                                           name.width()));
    painter->restore();
}

QSize EffectLibraryRowDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const
{
    if(index.data(Qt::UserRole).toString().isEmpty())
    {
        return QStyledItemDelegate::sizeHint(option, index);
    }
    return QSize(0, kRowHeight);
}

bool EffectLibraryRowDelegate::editorEvent(QEvent* event, QAbstractItemModel* model, const QStyleOptionViewItem& option,
                                           const QModelIndex& index)
{
    if(event->type() == QEvent::MouseButtonRelease || event->type() == QEvent::MouseButtonDblClick)
    {
        QMouseEvent* mouse = static_cast<QMouseEvent*>(event);
        if(mouse->button() == Qt::LeftButton && AddRect(option.rect).contains(mouse->position().toPoint()))
        {
            /* A quick second click on + is just another click, not the row's double-click. */
            if(event->type() == QEvent::MouseButtonRelease)
            {
                emit addClicked(index.row());
            }
            return true;
        }
    }
    return QStyledItemDelegate::editorEvent(event, model, option, index);
}

EffectLibraryPanel::EffectLibraryPanel(QWidget* parent)
    : PluginCard(parent)
{
    setTitle(tr("Effect Library"));
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);

    search_ = new QLineEdit(this);
    search_->setPlaceholderText(tr("Search effects"));
    search_->setAccessibleName(tr("Search effects"));
    search_->setClearButtonEnabled(true);
    category_ = new QComboBox(this);
    category_->setAccessibleName(tr("Effect category"));
    category_->setToolTip(tr("Show one kind of effect"));
    game_ = new QComboBox(this);
    game_->setAccessibleName(tr("Game"));
    game_->hide();

    list_ = new QListWidget(this);
    list_->setAccessibleName(tr("Effects"));
    rows_ = new EffectLibraryRowDelegate(list_);
    list_->setItemDelegate(rows_);
    list_->setMouseTracking(true);
    list_->setSelectionMode(QAbstractItemView::SingleSelection);
    list_->setContextMenuPolicy(Qt::CustomContextMenu);
    list_->setFrameShape(QFrame::NoFrame);
    PluginUiConfigureListInOuterScroll(list_, 4 * kRowHeight, 0);

    body()->setSpacing(6);
    body()->addWidget(search_);
    body()->addWidget(category_);
    body()->addWidget(game_);
    body()->addWidget(list_, 1);
}

void EffectLibraryPanel::bindTab(OpenRGB3DSpatialTab* tab)
{
    if(!tab || tab_)
    {
        return;
    }
    tab_ = tab;

    connect(category_, QOverload<int>::of(&QComboBox::currentIndexChanged), tab,
            &OpenRGB3DSpatialTab::effectLibraryCategoryChanged);
    connect(game_, QOverload<int>::of(&QComboBox::currentIndexChanged), tab,
            &OpenRGB3DSpatialTab::effectLibraryGameChanged);
    connect(search_, &QLineEdit::textChanged, tab, &OpenRGB3DSpatialTab::effectLibrarySearchChanged);
    connect(list_, &QListWidget::itemActivated, this, &EffectLibraryPanel::addItem);
    connect(rows_, &EffectLibraryRowDelegate::addClicked, this, [this](int row) { addItem(list_->item(row)); });
    connect(list_, &QWidget::customContextMenuRequested, this, &EffectLibraryPanel::showMenu);

    tab->PopulateEffectLibraryCategories();
}

void EffectLibraryPanel::addItem(QListWidgetItem* item)
{
    tab_->effectLibraryAddItem(item);
}

void EffectLibraryPanel::showMenu(const QPoint& pos)
{
    QListWidgetItem* item = list_->itemAt(pos);
    if(!item || item->data(Qt::UserRole).toString().isEmpty())
    {
        return;
    }
    QMenu menu(list_);
    QAction* add = menu.addAction(tr("Add as a layer"));
    menu.addSeparator();
    QAction* box = menu.addAction(tr("New layers light a box in the room"));
    box->setCheckable(true);
    box->setChecked(tab_->effectLibraryAddsBox());
    QAction* chosen = menu.exec(list_->viewport()->mapToGlobal(pos));
    if(chosen == add)
    {
        addItem(item);
    }
    else if(chosen == box)
    {
        tab_->setEffectLibraryAddsBox(box->isChecked());
    }
}