// SPDX-License-Identifier: GPL-2.0-or-later

#include "EffectLibraryPicker.h"
#include "PluginTheme.h"

#include <QAbstractButton>
#include <QApplication>
#include <QButtonGroup>
#include <QComboBox>
#include <QCursor>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace
{
constexpr int kRoleCategory = Qt::UserRole + 1;
constexpr int kRoleName = Qt::UserRole + 2;
constexpr int kRoleSource = Qt::UserRole + 3; /* game label, when there is one */
constexpr int kTileColumns = 4;
constexpr int kTileGap = 2;   /* QListView spacing, on each side of a tile */
constexpr int kMargin = 10;
constexpr int kScrollBarRoom = 18;

/** A category filter chip: rounded outline, accent tint when picked. Painted from the palette. */
class CategoryChip : public QAbstractButton
{
public:
    CategoryChip(const QString& text, QWidget* parent) : QAbstractButton(parent)
    {
        setText(text);
        setCheckable(true);
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::TabFocus);
        setAttribute(Qt::WA_Hover, true);
        setAccessibleName(text);
    }

    QSize sizeHint() const override
    {
        const QFontMetrics fm(font());
        return QSize(fm.horizontalAdvance(text()) + 22, fm.height() + 8);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QPalette& pal = palette();
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        const qreal radius = r.height() / 2.0;
        QColor fill = Qt::transparent;
        QColor edge = PluginTheme::Line(pal, 60, 70);
        if(isChecked())
        {
            fill = PluginTheme::WithAlpha(PluginTheme::Accent(pal), PluginTheme::IsDark(pal) ? 60 : 40);
            edge = PluginTheme::Accent(pal);
        }
        else if(underMouse())
        {
            fill = PluginTheme::WithAlpha(pal.color(QPalette::WindowText), 16);
        }
        p.setPen(QPen(edge, 1.0));
        p.setBrush(fill);
        p.drawRoundedRect(r, radius, radius);
        if(hasFocus())
        {
            p.setPen(QPen(PluginTheme::Accent(pal), 1.0, Qt::DotLine));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(r.adjusted(2, 2, -2, -2), radius - 2, radius - 2);
        }
        p.setPen(isChecked() || underMouse() ? pal.color(QPalette::WindowText) : PluginTheme::MutedText(pal));
        p.drawText(rect(), Qt::AlignCenter, text());
    }
};

QString TileSource(const QModelIndex& index)
{
    const QString source = index.data(kRoleSource).toString();
    return source.isEmpty() ? index.data(kRoleCategory).toString() : source;
}
}

void EffectTileDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const
{
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    const QPalette& pal = option.palette;
    const bool selected = option.state & QStyle::State_Selected;
    const QRectF frame = QRectF(option.rect).adjusted(2.5, 2.5, -2.5, -2.5);

    QColor base = pal.color(QPalette::Base);
    if(selected)
    {
        base = PluginTheme::WithAlpha(PluginTheme::Accent(pal), PluginTheme::IsDark(pal) ? 60 : 40);
    }
    else if(option.state & QStyle::State_MouseOver)
    {
        base = PluginTheme::WithAlpha(pal.color(QPalette::WindowText), 14);
    }
    painter->setPen(Qt::NoPen);
    painter->setBrush(base);
    painter->drawRoundedRect(frame, 6.0, 6.0);
    PluginTheme::PaintCardFrame(*painter, frame, pal.color(QPalette::Base), selected, false, pal, 6.0);

    /* Icon box */
    const QRectF icon_box(frame.left() + 8, frame.top() + 8, 28, 28);
    painter->setPen(Qt::NoPen);
    painter->setBrush(PluginTheme::WithAlpha(pal.color(QPalette::WindowText), 18));
    painter->drawRoundedRect(icon_box, 5.0, 5.0);
    const QIcon icon = PluginTheme::MakeIcon(PluginTheme::IconForCategory(index.data(kRoleCategory).toString()), pal, 18);
    icon.paint(painter, icon_box.adjusted(5, 5, -5, -5).toRect());

    /* Name, then source */
    const int text_left = (int)frame.left() + 8;
    const int text_width = (int)frame.width() - 16;
    QFont bold = option.font;
    bold.setBold(true);
    painter->setFont(bold);
    painter->setPen(pal.color(QPalette::WindowText));
    const QFontMetrics bfm(bold);
    const QRect name_rect(text_left, (int)icon_box.bottom() + 5, text_width, bfm.height());
    painter->drawText(name_rect, Qt::AlignLeft | Qt::AlignVCenter,
                      bfm.elidedText(index.data(kRoleName).toString(), Qt::ElideRight, text_width));

    QFont small = option.font;
    small.setPointSizeF(std::max(7.0, small.pointSizeF() * 0.88));
    painter->setFont(small);
    painter->setPen(PluginTheme::MutedText(pal));
    const QFontMetrics sfm(small);
    painter->drawText(QRect(text_left, name_rect.bottom() + 1, text_width, sfm.height()),
                      Qt::AlignLeft | Qt::AlignVCenter,
                      sfm.elidedText(TileSource(index), Qt::ElideRight, text_width));
    painter->restore();
}

QSize EffectTileDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const
{
    /* The "no presets installed" note keeps its own (wide) size. */
    if(index.data(Qt::UserRole).toString().isEmpty())
    {
        return QStyledItemDelegate::sizeHint(option, index);
    }
    return QSize(kTileWidth, kTileHeight);
}

EffectLibraryPicker::EffectLibraryPicker(QComboBox* category_combo,
                                         QLineEdit* search,
                                         QComboBox* game_combo,
                                         QListWidget* list,
                                         QWidget* parent)
    : QFrame(parent, Qt::Tool | Qt::FramelessWindowHint)
    , category_combo_(category_combo)
    , list_(list)
{
    setFrameShape(QFrame::StyledPanel);
    setAccessibleName(tr("Effect library"));
    /* Exactly four tile columns, plus room for the scroll bar. */
    setFixedWidth(kTileColumns * (EffectTileDelegate::kTileWidth + 2 * kTileGap) + 2 * kMargin + kScrollBarRoom);
    resize(width(), 470);

    QVBoxLayout* v = new QVBoxLayout(this);
    v->setContentsMargins(kMargin, kMargin, kMargin, kMargin);
    v->setSpacing(8);

    QHBoxLayout* top = new QHBoxLayout();
    top->setSpacing(6);
    search->setParent(this);
    search->setPlaceholderText(tr("Search effects"));
    search->setClearButtonEnabled(true);
    top->addWidget(search, 1);
    game_combo->setParent(this);
    top->addWidget(game_combo);
    v->addLayout(top);

    chips_ = new QWidget(this);
    chips_layout_ = new QVBoxLayout(chips_);
    chips_layout_->setContentsMargins(0, 0, 0, 0);
    chips_layout_->setSpacing(6);
    v->addWidget(chips_);
    chip_group_ = new QButtonGroup(this);
    chip_group_->setExclusive(true);
    connect(chip_group_, &QButtonGroup::idClicked, this, [this](int combo_index) {
        if(category_combo_)
        {
            category_combo_->setCurrentIndex(combo_index);
        }
    });

    list->setParent(this);
    list->setItemDelegate(new EffectTileDelegate(list));
    list->setViewMode(QListView::IconMode);
    list->setFlow(QListView::LeftToRight);
    list->setWrapping(true);
    list->setResizeMode(QListView::Adjust);
    list->setMovement(QListView::Static);
    list->setUniformItemSizes(false);
    list->setSpacing(kTileGap);
    list->setFrameShape(QFrame::NoFrame);
    list->setMouseTracking(true);
    list->setDragEnabled(false);
    list->setSelectionMode(QAbstractItemView::SingleSelection);
    list->viewport()->setAutoFillBackground(false);
    v->addWidget(list, 1);

    QFrame* line = new QFrame(this);
    line->setFrameShape(QFrame::HLine);
    line->setFrameShadow(QFrame::Sunken);
    v->addWidget(line);

    QHBoxLayout* footer = new QHBoxLayout();
    footer->setSpacing(8);
    footer_text_ = new QLabel(this);
    footer_text_->setForegroundRole(QPalette::PlaceholderText);
    footer_text_->setMinimumWidth(0);
    footer_text_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    footer->addWidget(footer_text_, 1);
    add_ = new QPushButton(PluginTheme::MakeIcon(PluginTheme::Icon::Layer, palette(), 16), tr("Add layer"), this);
    add_->setDefault(true);
    footer->addWidget(add_);
    v->addLayout(footer);

    connect(add_, &QPushButton::clicked, this, [this]() {
        if(QListWidgetItem* item = list_->currentItem())
        {
            emit addRequested(item);
        }
    });
    connect(list, &QListWidget::itemActivated, this, &EffectLibraryPicker::addRequested);
    connect(list, &QListWidget::currentItemChanged, this, [this]() { updateFooter(); });
    connect(search, &QLineEdit::returnPressed, this, [this]() {
        QListWidgetItem* item = list_->currentItem();
        if(!item && list_->count() > 0)
        {
            item = list_->item(0);
        }
        if(item && !item->data(Qt::UserRole).toString().isEmpty())
        {
            emit addRequested(item);
        }
    });

    rebuildChips();
    updateFooter();
}

void EffectLibraryPicker::rebuildChips()
{
    for(QAbstractButton* b : chip_group_->buttons())
    {
        chip_group_->removeButton(b);
    }
    while(QLayoutItem* row = chips_layout_->takeAt(0))
    {
        if(QLayout* l = row->layout())
        {
            while(QLayoutItem* it = l->takeAt(0))
            {
                if(it->widget())
                {
                    it->widget()->deleteLater();
                }
                delete it;
            }
        }
        delete row;
    }
    if(!category_combo_)
    {
        return;
    }
    /* Chips flow left to right and wrap to the picker's width. */
    const int available = width() - 2 * kMargin;
    const int current = std::max(0, category_combo_->currentIndex());
    QHBoxLayout* row = nullptr;
    int used = 0;
    for(int i = 0; i < category_combo_->count(); i++)
    {
        /* Index 0 has no category: that is "All". */
        CategoryChip* chip = new CategoryChip(i == 0 ? tr("All") : category_combo_->itemText(i), chips_);
        chip->setChecked(i == current);
        chip_group_->addButton(chip, i);
        const int w = chip->sizeHint().width();
        if(!row || used + 6 + w > available)
        {
            row = new QHBoxLayout();
            row->setContentsMargins(0, 0, 0, 0);
            row->setSpacing(6);
            row->addStretch(1);
            chips_layout_->addLayout(row);
            used = 0;
        }
        row->insertWidget(row->count() - 1, chip);
        used += w + 6;
    }
}

void EffectLibraryPicker::updateFooter()
{
    QListWidgetItem* item = list_ ? list_->currentItem() : nullptr;
    const bool can_add = item && !item->data(Qt::UserRole).toString().isEmpty();
    add_->setEnabled(can_add);
    if(!can_add)
    {
        footer_text_->setText(tr("Pick an effect, then Add layer — or double-click it."));
        return;
    }
    const QString source = item->data(kRoleSource).toString();
    const QString category = item->data(kRoleCategory).toString();
    const QString name = item->data(kRoleName).toString();
    footer_text_->setText(source.isEmpty() ? tr("%1 · %2").arg(name, category)
                                           : tr("%1 · %2 · %3").arg(name, source, category));
    footer_text_->setToolTip(item->toolTip());
}

bool EffectLibraryPicker::eventFilter(QObject* watched, QEvent* event)
{
    if(event->type() == QEvent::MouseButtonPress && isVisible())
    {
        QWidget* w = qobject_cast<QWidget*>(watched);
        if(w && w->window() != this && !w->window()->inherits("QMenu") && !w->window()->inherits("QComboBoxPrivateContainer"))
        {
            hide();
        }
    }
    return QFrame::eventFilter(watched, event);
}

void EffectLibraryPicker::keyPressEvent(QKeyEvent* event)
{
    if(event->key() == Qt::Key_Escape)
    {
        hide();
        return;
    }
    QFrame::keyPressEvent(event);
}

void EffectLibraryPicker::showEvent(QShowEvent* event)
{
    QFrame::showEvent(event);
    qApp->installEventFilter(this);
}

void EffectLibraryPicker::hideEvent(QHideEvent* event)
{
    qApp->removeEventFilter(this);
    QFrame::hideEvent(event);
}

void EffectLibraryPicker::showAt(QWidget* anchor)
{
    const QSize size = this->size();
    QPoint pos = anchor ? anchor->mapToGlobal(QPoint(0, 0)) - QPoint(0, size.height() + 4) : QCursor::pos();
    QScreen* screen = anchor ? anchor->screen() : QGuiApplication::screenAt(pos);
    if(screen)
    {
        const QRect avail = screen->availableGeometry();
        if(anchor && pos.y() < avail.top())
        {
            pos.setY(anchor->mapToGlobal(QPoint(0, anchor->height())).y() + 4);
        }
        pos.setX(std::clamp(pos.x(), avail.left(), std::max(avail.left(), avail.right() - size.width())));
        pos.setY(std::clamp(pos.y(), avail.top(), std::max(avail.top(), avail.bottom() - size.height())));
    }
    move(pos);
    show();
    raise();
    activateWindow();
    if(QLineEdit* search = findChild<QLineEdit*>())
    {
        search->setFocus(Qt::PopupFocusReason);
        search->selectAll();
    }
}
