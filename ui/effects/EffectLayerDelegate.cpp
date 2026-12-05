// SPDX-License-Identifier: GPL-2.0-or-later

#include "EffectLayerDelegate.h"
#include "PluginTheme.h"

#include <QAbstractItemView>
#include <QMouseEvent>
#include <QPainter>

#include <algorithm>

static constexpr int kIconPx = 16;
static constexpr int kGap = 6;
static constexpr int kGroupHeader = 24;  /* zone card heading */
static constexpr int kGroupPad = 4;      /* card edge to layer row */
static constexpr int kGroupGap = 6;      /* space between zone cards */

EffectLayerDelegate::EffectLayerDelegate(QObject* parent)
    : QStyledItemDelegate(parent)
{
}

static QFont SmallFont(const QFont& base)
{
    QFont f = base;
    if(f.pointSizeF() > 0)
    {
        f.setPointSizeF(f.pointSizeF() * 0.85);
    }
    else
    {
        f.setPixelSize(std::max(9, (int)(f.pixelSize() * 0.85)));
    }
    return f;
}

EffectLayerDelegate::Parts EffectLayerDelegate::Layout(const QRect& rect, const QFontMetrics& small_fm, const QString& blend)
{
    Parts parts;
    const QRect r = rect.adjusted(6, 0, -6, 0);
    const int cy = r.center().y();
    int x = r.left();
    parts.grip = QRect(x, cy - kIconPx / 2, 10, kIconPx);
    x += 10 + kGap;
    parts.icon = QRect(x, cy - kIconPx / 2, kIconPx, kIconPx);
    x += kIconPx + kGap + 2;

    int right = r.right();
    parts.eye = QRect(right - kIconPx - 2, cy - kIconPx / 2 - 2, kIconPx + 4, kIconPx + 4);
    right = parts.eye.left() - kGap;
    const int blend_w = small_fm.horizontalAdvance(blend) + 12;
    const int blend_h = small_fm.height() + 4;
    parts.blend = QRect(right - blend_w, cy - blend_h / 2, blend_w, blend_h);
    right = parts.blend.left() - kGap;
    parts.dot = QRect(right - 6, cy - 3, 6, 6);
    right = parts.dot.left() - kGap;
    parts.name = QRect(x, r.top(), std::max(0, right - x), r.height());
    return parts;
}

QRect EffectLayerDelegate::RowRect(const QRect& item, const QModelIndex& index)
{
    QRect r = item.adjusted(kGroupPad, 0, -kGroupPad, 0);
    if(index.data(RoleGroupFirst).toBool())
    {
        r.setTop(r.top() + kGroupHeader);
    }
    if(index.data(RoleGroupLast).toBool())
    {
        r.setBottom(r.bottom() - kGroupGap - kGroupPad);
    }
    return r;
}

QPixmap EffectLayerDelegate::Icon(int icon, const QPalette& palette, bool muted) const
{
    const QColor colour = muted ? PluginTheme::MutedText(palette) : palette.color(QPalette::WindowText);
    const quint64 key = ((quint64)icon << 32) | (quint64)colour.rgba();
    QHash<quint64, QPixmap>::const_iterator it = icons_.constFind(key);
    if(it != icons_.constEnd())
    {
        return it.value();
    }
    QPalette tinted = palette;
    tinted.setColor(QPalette::WindowText, colour);
    tinted.setColor(QPalette::ButtonText, colour);
    const QPixmap pm = PluginTheme::MakeIcon((PluginTheme::Icon)icon, tinted, kIconPx).pixmap(kIconPx, kIconPx);
    icons_.insert(key, pm);
    return pm;
}

void EffectLayerDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const
{
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    const QPalette& pal = option.palette;
    const bool selected = option.state & QStyle::State_Selected;
    const bool enabled = index.data(RoleEnabled).toBool();
    const bool running = index.data(RoleRunning).toBool();
    const QString name = index.data(Qt::DisplayRole).toString();
    const QString blend = index.data(RoleBlend).toString();
    const QString category = index.data(RoleCategory).toString();

    /* The zone card: each row paints its slice; the first adds the heading, the last the bottom edge. */
    const bool first = index.data(RoleGroupFirst).toBool();
    const bool last = index.data(RoleGroupLast).toBool();
    {
        QRect card = option.rect;
        if(last)
        {
            card.setBottom(card.bottom() - kGroupGap);
        }
        QRectF shape = QRectF(card).adjusted(0.5, 0.5, -0.5, -0.5);
        if(!first)
        {
            shape.setTop(shape.top() - 2 * PluginTheme::kTileRadius);
        }
        if(!last)
        {
            shape.setBottom(shape.bottom() + 2 * PluginTheme::kTileRadius);
        }
        painter->save();
        painter->setClipRect(card);
        painter->setPen(QPen(PluginTheme::Line(pal, 40, 55), 1.0));
        painter->setBrush(PluginTheme::TileFill(pal));
        painter->drawRoundedRect(shape, PluginTheme::kTileRadius, PluginTheme::kTileRadius);
        painter->restore();
        if(first)
        {
            QFont heading = SmallFont(option.font);
            heading.setBold(true);
            painter->setFont(heading);
            painter->setPen(PluginTheme::MutedText(pal));
            const QRect text = QRect(card.left() + 10, card.top(), card.width() - 20, kGroupHeader);
            painter->drawText(text, Qt::AlignVCenter | Qt::AlignLeft,
                              QFontMetrics(heading).elidedText(index.data(RoleGroup).toString(), Qt::ElideRight,
                                                               text.width()));
        }
    }

    const QRect row = RowRect(option.rect, index);
    const QRectF frame = QRectF(row).adjusted(1.5, 1.5, -1.5, -1.5);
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

    const QFont small = SmallFont(option.font);
    const Parts parts = Layout(row, QFontMetrics(small), blend);

    painter->drawPixmap(parts.grip.topLeft() - QPoint(3, 0), Icon((int)PluginTheme::Icon::Grip, pal, true));
    painter->drawPixmap(parts.icon.topLeft(),
                        Icon((int)PluginTheme::IconForCategory(category), pal, !enabled));

    painter->setFont(option.font);
    painter->setPen(enabled ? pal.color(QPalette::WindowText) : PluginTheme::MutedText(pal));
    painter->drawText(parts.name, Qt::AlignVCenter | Qt::AlignLeft,
                      QFontMetrics(option.font).elidedText(name, Qt::ElideRight, parts.name.width()));

    if(enabled)
    {
        painter->setPen(Qt::NoPen);
        painter->setBrush(PluginTheme::StatusColor(pal, running ? PluginTheme::Status::Active : PluginTheme::Status::Off));
        painter->drawEllipse(QRectF(parts.dot));
    }

    if(!blend.isEmpty())
    {
        painter->setFont(small);
        painter->setBrush(Qt::NoBrush);
        painter->setPen(QPen(PluginTheme::Line(pal, 70, 90), 1.0));
        painter->drawRoundedRect(QRectF(parts.blend).adjusted(0.5, 0.5, -0.5, -0.5), 4.0, 4.0);
        painter->setPen(PluginTheme::MutedText(pal));
        painter->drawText(parts.blend, Qt::AlignCenter, blend);
    }

    const PluginTheme::Icon eye = enabled ? PluginTheme::Icon::Eye : PluginTheme::Icon::EyeOff;
    painter->drawPixmap(parts.eye.topLeft() + QPoint(2, 2), Icon((int)eye, pal, !enabled));

    if(option.state & QStyle::State_HasFocus)
    {
        painter->setPen(QPen(PluginTheme::Accent(pal), 1.0, Qt::DotLine));
        painter->setBrush(Qt::NoBrush);
        painter->drawRoundedRect(frame.adjusted(2, 2, -2, -2), 4.0, 4.0);
    }
    painter->restore();
}

QSize EffectLayerDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const
{
    int height = PluginTheme::kLayerRowHeight + 4;
    if(index.data(RoleGroupFirst).toBool())
    {
        height += kGroupHeader;
    }
    if(index.data(RoleGroupLast).toBool())
    {
        height += kGroupGap + kGroupPad;
    }
    return QSize(option.rect.width() > 0 ? option.rect.width() : PluginTheme::kLayerColumnWidth, height);
}

bool EffectLayerDelegate::editorEvent(QEvent* event, QAbstractItemModel* model, const QStyleOptionViewItem& option,
                                      const QModelIndex& index)
{
    if(event->type() == QEvent::MouseButtonRelease)
    {
        QMouseEvent* mouse = static_cast<QMouseEvent*>(event);
        if(mouse->button() == Qt::LeftButton)
        {
            const Parts parts = Layout(RowRect(option.rect, index), QFontMetrics(SmallFont(option.font)),
                                       index.data(RoleBlend).toString());
            const QPoint pos = mouse->position().toPoint();
            if(parts.eye.contains(pos))
            {
                emit eyeClicked(index.row());
                return true;
            }
            if(parts.blend.contains(pos) && option.widget)
            {
                emit blendClicked(index.row(), option.widget->mapToGlobal(parts.blend.bottomLeft()));
                return true;
            }
        }
    }
    return QStyledItemDelegate::editorEvent(event, model, option, index);
}
