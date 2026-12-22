// SPDX-License-Identifier: GPL-2.0-or-later

#include "PluginTheme.h"
#include <QEvent>
#include <QApplication>
#include <QAbstractSpinBox>

#include <QAbstractButton>
#include <QGuiApplication>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QPen>
#include <QPixmap>
#include <QScreen>
#include <QStyle>
#include <QStyleOptionToolButton>
#include <QStyleOptionViewItem>
#include <QToolButton>
#include <QWidget>

#include <algorithm>
#include <cmath>

namespace PluginTheme
{

/* Icons are drawn on a 24-unit grid, then scaled: line icons with round caps and joins. */
static void DrawIcon(QPainter& p, Icon icon, const QColor& color)
{
    QPen pen(color, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);

    auto arrow_head = [&](QPointF tip, QPointF a, QPointF b) {
        QPainterPath path;
        path.moveTo(a);
        path.lineTo(tip);
        path.lineTo(b);
        p.drawPath(path);
    };

    switch(icon)
    {
        case Icon::Undo:
        {
            QPainterPath path;
            path.moveTo(5, 9);
            path.lineTo(14, 9);
            path.cubicTo(18, 9, 20, 12, 20, 14.5);
            path.cubicTo(20, 17, 18, 20, 14, 20);
            path.lineTo(9, 20);
            p.drawPath(path);
            arrow_head(QPointF(5, 9), QPointF(9, 5), QPointF(9, 13));
            break;
        }
        case Icon::Redo:
        {
            QPainterPath path;
            path.moveTo(19, 9);
            path.lineTo(10, 9);
            path.cubicTo(6, 9, 4, 12, 4, 14.5);
            path.cubicTo(4, 17, 6, 20, 10, 20);
            path.lineTo(15, 20);
            p.drawPath(path);
            arrow_head(QPointF(19, 9), QPointF(15, 5), QPointF(15, 13));
            break;
        }
        case Icon::Play:
        {
            QPainterPath path;
            path.moveTo(7, 4.5);
            path.lineTo(19, 12);
            path.lineTo(7, 19.5);
            path.closeSubpath();
            p.setBrush(color);
            p.drawPath(path);
            break;
        }
        case Icon::Pause:
            p.setBrush(color);
            p.drawRoundedRect(QRectF(6, 5, 4, 14), 1, 1);
            p.drawRoundedRect(QRectF(14, 5, 4, 14), 1, 1);
            break;
        case Icon::Stop:
            p.setBrush(color);
            p.drawRoundedRect(QRectF(6, 6, 12, 12), 2, 2);
            break;
        case Icon::ToStart:
        {
            p.drawLine(QPointF(6, 5), QPointF(6, 19));
            QPainterPath path;
            path.moveTo(18, 5.5);
            path.lineTo(8.5, 12);
            path.lineTo(18, 18.5);
            path.closeSubpath();
            p.setBrush(color);
            p.drawPath(path);
            break;
        }
        case Icon::Snap:
        {
            /* Magnet: a U with two pole caps. */
            QPainterPath path;
            path.moveTo(6, 4);
            path.lineTo(6, 12);
            path.cubicTo(6, 16, 8.5, 19, 12, 19);
            path.cubicTo(15.5, 19, 18, 16, 18, 12);
            path.lineTo(18, 4);
            p.drawPath(path);
            p.drawLine(QPointF(4, 8), QPointF(8, 8));
            p.drawLine(QPointF(16, 8), QPointF(20, 8));
            break;
        }
        case Icon::Follow:
            /* Playhead with a forward chevron. */
            p.drawLine(QPointF(8, 4), QPointF(8, 20));
            p.setBrush(color);
            p.drawPolygon(QPolygonF({QPointF(5, 4), QPointF(11, 4), QPointF(8, 7.5)}));
            p.setBrush(Qt::NoBrush);
            arrow_head(QPointF(19, 12), QPointF(15, 8), QPointF(15, 16));
            p.drawLine(QPointF(12, 12), QPointF(19, 12));
            break;
        case Icon::ZoomIn:
        case Icon::ZoomOut:
        case Icon::ZoomFit:
            p.drawEllipse(QPointF(10.5, 10.5), 6, 6);
            p.drawLine(QPointF(15, 15), QPointF(20, 20));
            if(icon == Icon::ZoomFit)
            {
                p.drawRect(QRectF(8, 8.5, 5, 4));
            }
            else
            {
                p.drawLine(QPointF(8, 10.5), QPointF(13, 10.5));
                if(icon == Icon::ZoomIn)
                {
                    p.drawLine(QPointF(10.5, 8), QPointF(10.5, 13));
                }
            }
            break;
        case Icon::Save:
        {
            QPainterPath path;
            path.moveTo(5, 4);
            path.lineTo(16, 4);
            path.lineTo(20, 8);
            path.lineTo(20, 20);
            path.lineTo(4, 20);
            path.lineTo(4, 5);
            path.closeSubpath();
            p.drawPath(path);
            p.drawRect(QRectF(8, 4, 7, 5));
            p.drawRect(QRectF(7.5, 13, 9, 7));
            break;
        }
        case Icon::Marker:
            p.drawLine(QPointF(6, 3.5), QPointF(6, 20.5));
            p.setBrush(color);
            p.drawPolygon(QPolygonF({QPointF(6, 4), QPointF(18, 7.5), QPointF(6, 11)}));
            break;
        case Icon::Tap:
            /* A finger tap: dot with two ripples. */
            p.setBrush(color);
            p.drawEllipse(QPointF(12, 12), 2.5, 2.5);
            p.setBrush(Qt::NoBrush);
            p.drawArc(QRectF(6.5, 6.5, 11, 11), 30 * 16, 120 * 16);
            p.drawArc(QRectF(3, 3, 18, 18), 30 * 16, 120 * 16);
            p.drawArc(QRectF(6.5, 6.5, 11, 11), 210 * 16, 120 * 16);
            p.drawArc(QRectF(3, 3, 18, 18), 210 * 16, 120 * 16);
            break;
        case Icon::Loop:
        {
            QPainterPath path;
            path.moveTo(17, 7);
            path.lineTo(8, 7);
            path.cubicTo(5, 7, 4, 9.5, 4, 12);
            p.drawPath(path);
            QPainterPath back;
            back.moveTo(7, 17);
            back.lineTo(16, 17);
            back.cubicTo(19, 17, 20, 14.5, 20, 12);
            p.drawPath(back);
            arrow_head(QPointF(17, 7), QPointF(14, 4), QPointF(14, 10));
            arrow_head(QPointF(7, 17), QPointF(10, 14), QPointF(10, 20));
            break;
        }
        case Icon::Add:
            p.drawLine(QPointF(12, 5), QPointF(12, 19));
            p.drawLine(QPointF(5, 12), QPointF(19, 12));
            break;
        case Icon::Remove:
            p.drawLine(QPointF(5, 12), QPointF(19, 12));
            break;
        case Icon::Edit:
        {
            /* Pencil */
            QPainterPath path;
            path.moveTo(4.5, 19.5);
            path.lineTo(5.5, 15);
            path.lineTo(15.5, 5);
            path.lineTo(19, 8.5);
            path.lineTo(9, 18.5);
            path.closeSubpath();
            p.drawPath(path);
            p.drawLine(QPointF(13.5, 7), QPointF(17, 10.5));
            break;
        }
        case Icon::Grip:
            p.setPen(Qt::NoPen);
            p.setBrush(color);
            for(int row = 0; row < 3; ++row)
            {
                p.drawEllipse(QPointF(9, 7 + row * 5), 1.4, 1.4);
                p.drawEllipse(QPointF(15, 7 + row * 5), 1.4, 1.4);
            }
            break;
        case Icon::Menu:
            arrow_head(QPointF(12, 15), QPointF(7, 10), QPointF(17, 10));
            break;
        case Icon::Move:
            /* Four-way arrows. */
            p.drawLine(QPointF(12, 4), QPointF(12, 20));
            p.drawLine(QPointF(4, 12), QPointF(20, 12));
            arrow_head(QPointF(12, 3), QPointF(9.5, 6), QPointF(14.5, 6));
            arrow_head(QPointF(12, 21), QPointF(9.5, 18), QPointF(14.5, 18));
            arrow_head(QPointF(3, 12), QPointF(6, 9.5), QPointF(6, 14.5));
            arrow_head(QPointF(21, 12), QPointF(18, 9.5), QPointF(18, 14.5));
            break;
        case Icon::Rotate:
        {
            /* Three-quarter circle with an arrow head. */
            QPainterPath path;
            path.arcMoveTo(QRectF(5, 5, 14, 14), 90);
            path.arcTo(QRectF(5, 5, 14, 14), 90, 270);
            p.drawPath(path);
            arrow_head(QPointF(19.5, 12), QPointF(16.5, 9), QPointF(21.5, 8.5));
            break;
        }
        case Icon::Scale:
            /* Diagonal double arrow inside corner marks. */
            p.drawLine(QPointF(6, 18), QPointF(18, 6));
            arrow_head(QPointF(19, 5), QPointF(13.5, 6), QPointF(18, 10.5));
            arrow_head(QPointF(5, 19), QPointF(6, 13.5), QPointF(10.5, 18));
            break;
        case Icon::Skew:
        {
            QPainterPath path;
            path.moveTo(8, 6);
            path.lineTo(20, 6);
            path.lineTo(16, 18);
            path.lineTo(4, 18);
            path.closeSubpath();
            p.drawPath(path);
            break;
        }
        case Icon::FreeMove:
            /* Crosshair: move on the view plane. */
            p.drawEllipse(QPointF(12, 12), 6.5, 6.5);
            p.drawLine(QPointF(12, 3), QPointF(12, 8));
            p.drawLine(QPointF(12, 16), QPointF(12, 21));
            p.drawLine(QPointF(3, 12), QPointF(8, 12));
            p.drawLine(QPointF(16, 12), QPointF(21, 12));
            break;
        case Icon::Frame:
            /* Four corners around a dot. */
            p.drawPolyline(QPolygonF({QPointF(4, 9), QPointF(4, 4), QPointF(9, 4)}));
            p.drawPolyline(QPolygonF({QPointF(15, 4), QPointF(20, 4), QPointF(20, 9)}));
            p.drawPolyline(QPolygonF({QPointF(20, 15), QPointF(20, 20), QPointF(15, 20)}));
            p.drawPolyline(QPolygonF({QPointF(9, 20), QPointF(4, 20), QPointF(4, 15)}));
            p.setBrush(color);
            p.drawEllipse(QPointF(12, 12), 2.0, 2.0);
            break;
        case Icon::Home:
        {
            QPainterPath path;
            path.moveTo(4, 11.5);
            path.lineTo(12, 4.5);
            path.lineTo(20, 11.5);
            p.drawPath(path);
            p.drawPolyline(QPolygonF({QPointF(6.5, 10), QPointF(6.5, 19.5), QPointF(17.5, 19.5), QPointF(17.5, 10)}));
            p.drawRect(QRectF(10.5, 14, 3, 5.5));
            break;
        }
        case Icon::Keyboard:
            p.drawRoundedRect(QRectF(3, 6.5, 18, 11), 2, 2);
            p.setBrush(color);
            for(int row = 0; row < 2; ++row)
            {
                for(int col = 0; col < 5; ++col)
                {
                    p.drawRect(QRectF(5.5 + col * 2.9, 8.8 + row * 2.8, 1.2, 1.2));
                }
            }
            p.drawRect(QRectF(8, 14.4, 8, 1.2));
            break;
        case Icon::Volume:
        {
            QPainterPath path;
            path.moveTo(12, 3);
            path.lineTo(20, 7.5);
            path.lineTo(20, 16.5);
            path.lineTo(12, 21);
            path.lineTo(4, 16.5);
            path.lineTo(4, 7.5);
            path.closeSubpath();
            p.drawPath(path);
            p.drawLine(QPointF(4, 7.5), QPointF(12, 12));
            p.drawLine(QPointF(20, 7.5), QPointF(12, 12));
            p.drawLine(QPointF(12, 12), QPointF(12, 21));
            break;
        }
        case Icon::Audio:
            p.drawLine(QPointF(4, 10), QPointF(4, 14));
            p.drawLine(QPointF(8, 7), QPointF(8, 17));
            p.drawLine(QPointF(12, 4), QPointF(12, 20));
            p.drawLine(QPointF(16, 8), QPointF(16, 16));
            p.drawLine(QPointF(20, 10.5), QPointF(20, 13.5));
            break;
        case Icon::Shader:
        {
            QPainterPath path;
            path.moveTo(12, 3);
            path.cubicTo(13, 9, 15, 11, 21, 12);
            path.cubicTo(15, 13, 13, 15, 12, 21);
            path.cubicTo(11, 15, 9, 13, 3, 12);
            path.cubicTo(9, 11, 11, 9, 12, 3);
            p.drawPath(path);
            break;
        }
        case Icon::Reactive:
            p.drawRoundedRect(QRectF(3, 6, 18, 12), 2, 2);
            p.drawLine(QPointF(7, 10), QPointF(7.01, 10));
            p.drawLine(QPointF(11, 10), QPointF(11.01, 10));
            p.drawLine(QPointF(15, 10), QPointF(15.01, 10));
            p.drawLine(QPointF(8, 14), QPointF(16, 14));
            break;
        case Icon::Ambilight:
            p.drawRoundedRect(QRectF(3, 4, 18, 12), 2, 2);
            p.drawLine(QPointF(9, 20), QPointF(15, 20));
            p.drawLine(QPointF(12, 16), QPointF(12, 20));
            break;
        case Icon::MovieSync:
            p.drawRoundedRect(QRectF(4, 4, 16, 16), 2, 2);
            p.drawLine(QPointF(8, 4), QPointF(8, 20));
            p.drawLine(QPointF(16, 4), QPointF(16, 20));
            p.drawLine(QPointF(4, 12), QPointF(20, 12));
            break;
        case Icon::Game:
        {
            QPainterPath path;
            path.moveTo(7, 7);
            path.lineTo(17, 7);
            path.cubicTo(20, 7, 22, 10, 21, 15);
            path.cubicTo(20, 19, 17, 18, 15.5, 15);
            path.lineTo(8.5, 15);
            path.cubicTo(7, 18, 4, 19, 3, 15);
            path.cubicTo(2, 10, 4, 7, 7, 7);
            p.drawPath(path);
            p.drawLine(QPointF(7, 10), QPointF(7, 12.5));
            p.drawLine(QPointF(5.75, 11.25), QPointF(8.25, 11.25));
            p.drawLine(QPointF(16.5, 11), QPointF(16.51, 11));
            break;
        }
        case Icon::Layer:
        {
            QPainterPath top;
            top.moveTo(12, 4);
            top.lineTo(21, 9);
            top.lineTo(12, 14);
            top.lineTo(3, 9);
            top.closeSubpath();
            p.drawPath(top);
            QPainterPath lower;
            lower.moveTo(3, 14);
            lower.lineTo(12, 19);
            lower.lineTo(21, 14);
            p.drawPath(lower);
            break;
        }
    }
}

Icon IconForCategory(const QString& category)
{
    const QString c = category.toLower();
    if(c.contains(QStringLiteral("movie")))
    {
        return Icon::MovieSync;
    }
    if(c.contains(QStringLiteral("ambilight")) || c.contains(QStringLiteral("screen")))
    {
        return Icon::Ambilight;
    }
    if(c.contains(QStringLiteral("game")) || c.contains(QStringLiteral("minecraft")))
    {
        return Icon::Game;
    }
    if(c.contains(QStringLiteral("audio")))
    {
        return Icon::Audio;
    }
    if(c.contains(QStringLiteral("reactive")))
    {
        return Icon::Reactive;
    }
    if(c.contains(QStringLiteral("shader")) || c.contains(QStringLiteral("pattern")))
    {
        return Icon::Shader;
    }
    if(c.contains(QStringLiteral("volume")))
    {
        return Icon::Volume;
    }
    return Icon::Layer;
}

static QPixmap RenderIcon(Icon icon, const QColor& color, int size)
{
    const qreal dpr = qGuiApp && qGuiApp->primaryScreen() ? qGuiApp->primaryScreen()->devicePixelRatio() : 1.0;
    QPixmap pm(QSize(size, size) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.scale(size / 24.0, size / 24.0);
    DrawIcon(p, icon, color);
    return pm;
}

bool IsDark(const QPalette& palette)
{
    return palette.color(QPalette::Window).lightness() < 128;
}

QColor CardFill(const QPalette& palette)
{
    const QColor base = palette.color(QPalette::Base);
    return IsDark(palette) ? base.darker(118) : base;
}

QColor TileFill(const QPalette& palette)
{
    return IsDark(palette) ? CardFill(palette).darker(128) : palette.color(QPalette::Window).lighter(103);
}

namespace
{
/* Skips the spin box's own frame painting unless it is hovered or being typed into; the text
   (its line edit) still draws. */
class PlainValueFilter : public QObject
{
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        QAbstractSpinBox* spin = qobject_cast<QAbstractSpinBox*>(watched);
        if(!spin)
        {
            return false;
        }
        switch(event->type())
        {
        case QEvent::Paint:
            return !spin->hasFocus() && !spin->underMouse();
        case QEvent::Enter:
        case QEvent::Leave:
        case QEvent::FocusIn:
        case QEvent::FocusOut:
            spin->update();
            break;
        default:
            break;
        }
        return false;
    }
};
}

void MakePlainValueBox(QAbstractSpinBox* spin)
{
    if(!spin)
    {
        return;
    }
    static PlainValueFilter* filter = new PlainValueFilter(qApp);
    spin->installEventFilter(filter);
    spin->setAttribute(Qt::WA_Hover, true);
    spin->setFrame(false);
    QFont f = spin->font();
    f.setBold(true);
    spin->setFont(f);
}

QColor WithAlpha(QColor color, int alpha)
{
    color.setAlpha(alpha);
    return color;
}

QColor Line(const QPalette& palette, int light_alpha, int dark_alpha)
{
    return WithAlpha(palette.color(QPalette::Text), IsDark(palette) ? dark_alpha : light_alpha);
}

QColor Accent(const QPalette& palette)
{
    return palette.color(QPalette::Highlight);
}

QIcon MakeIcon(Icon icon, const QPalette& palette, int size)
{
    QIcon out;
    const QColor normal = palette.color(QPalette::Active, QPalette::ButtonText);
    out.addPixmap(RenderIcon(icon, normal, size), QIcon::Normal, QIcon::Off);
    out.addPixmap(RenderIcon(icon, normal, size), QIcon::Normal, QIcon::On);
    out.addPixmap(RenderIcon(icon, WithAlpha(normal, 90), size), QIcon::Disabled);
    return out;
}

QToolButton* MakeToolButton(Icon icon, const QString& tooltip, QWidget* parent, bool checkable)
{
    QToolButton* button = new QToolButton(parent);
    button->setIcon(MakeIcon(icon, parent ? parent->palette() : QPalette()));
    button->setIconSize(QSize(18, 18));
    button->setToolTip(tooltip);
    button->setAccessibleName(tooltip.section(QLatin1Char('('), 0, 0).trimmed());
    button->setCheckable(checkable);
    button->setAutoRaise(true);
    button->setFocusPolicy(Qt::TabFocus);
    button->setFixedSize(30, 28);
    return button;
}

namespace
{

/* Paints the flat toolbar look onto each QToolButton of a bar (no style sheet): clear until
   hovered, accent tint when checked, and a soft outlined box for menu buttons
   ("pluginMenuButton" property) with the arrow in its own space on the right. */
class FlatToolButtonPainter : public QObject
{
public:
    explicit FlatToolButtonPainter(QObject* parent) : QObject(parent) {}

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if(event->type() != QEvent::Paint)
            return false;
        QToolButton* b = qobject_cast<QToolButton*>(watched);
        if(!b)
            return false;
        paint(b);
        return true;
    }

private:
    static QColor Alpha(QColor c, int a)
    {
        c.setAlpha(a);
        return c;
    }

    static void paint(QToolButton* b)
    {
        const QPalette pal = b->palette();
        const QColor text = pal.color(QPalette::Text);
        const QColor accent = Accent(pal);
        const bool menu = b->property("pluginMenuButton").toBool();
        const bool enabled = b->isEnabled();
        const bool hover = enabled && b->underMouse();
        const bool down = enabled && b->isDown();
        const bool checked = b->isChecked();

        QColor fill = Qt::transparent;
        QColor edge = Qt::transparent;
        if(menu)
        {
            fill = Alpha(text, 12);
            edge = Alpha(text, 55);
            if(!enabled)
            {
                fill = Qt::transparent;
                edge = Alpha(text, 25);
            }
            else if(down)
            {
                fill = Alpha(accent, 70);
                edge = Alpha(accent, 170);
            }
            else if(hover)
            {
                fill = Alpha(text, 34);
                edge = Alpha(accent, 170);
            }
        }
        else if(checked)
        {
            fill = Alpha(accent, hover ? 95 : 70);
            edge = Alpha(accent, 170);
        }
        else if(down)
        {
            fill = Alpha(text, 64);
        }
        else if(hover)
        {
            fill = Alpha(text, 34);
        }
        if(b->hasFocus() && enabled)
            edge = Alpha(accent, 170);

        QPainter p(b);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = QRectF(b->rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        const qreal radius = menu ? 5.0 : 6.0;
        p.setPen(edge.alpha() > 0 ? QPen(edge, 1.0) : Qt::NoPen);
        p.setBrush(fill);
        p.drawRoundedRect(r, radius, radius);

        QStyleOptionToolButton opt;
        opt.initFrom(b);
        opt.state &= ~(QStyle::State_MouseOver | QStyle::State_Sunken | QStyle::State_On | QStyle::State_Raised);
        opt.text = b->text();
        opt.icon = b->icon();
        opt.iconSize = b->iconSize();
        opt.toolButtonStyle = b->toolButtonStyle();
        opt.font = b->font();
        opt.features = QStyleOptionToolButton::None;
        opt.rect = menu ? b->rect().adjusted(10, 2, -22, -2) : b->rect().adjusted(2, 2, -2, -2);
        b->style()->drawControl(QStyle::CE_ToolButtonLabel, &opt, &p, b);
        if(menu)
        {
            QStyleOption arrow;
            arrow.initFrom(b);
            arrow.state &= ~QStyle::State_MouseOver;
            arrow.rect = QRect(b->width() - 7 - 9, (b->height() - 9) / 2, 9, 9);
            b->style()->drawPrimitive(QStyle::PE_IndicatorArrowDown, &arrow, &p, b);
        }
    }
};

} // namespace

void ApplyFlatToolBar(QWidget* bar)
{
    if(!bar)
    {
        return;
    }
    static const QString kPainterName = QStringLiteral("pluginFlatToolButtonPainter");
    QObject* painter = bar->findChild<QObject*>(kPainterName, Qt::FindDirectChildrenOnly);
    if(!painter)
    {
        painter = new FlatToolButtonPainter(bar);
        painter->setObjectName(kPainterName);
    }
    const QList<QToolButton*> buttons = bar->findChildren<QToolButton*>();
    for(QToolButton* b : buttons)
    {
        b->setAttribute(Qt::WA_Hover, true);
        b->removeEventFilter(painter);
        b->installEventFilter(painter);
        if(b->property("pluginMenuButton").toBool())
        {
            /* Room for the text plus the arrow space on the right. */
            const int w = b->fontMetrics().horizontalAdvance(b->text()) + 10 + 22 + 4;
            b->setMinimumWidth(std::max(b->minimumWidth(), w));
        }
        b->update();
    }
}

QColor StatusColor(const QPalette& palette, Status status)
{
    const bool dark = IsDark(palette);
    switch(status)
    {
        case Status::Active:
            return Accent(palette);
        case Status::Warning:
            return dark ? QColor(0xF0, 0xB4, 0x4A) : QColor(0xB8, 0x74, 0x10);
        case Status::Error:
            return dark ? QColor(0xF0, 0x80, 0x78) : QColor(0xC0, 0x36, 0x2C);
        case Status::Off:
        default:
            return MutedText(palette);
    }
}

QColor MutedText(const QPalette& palette)
{
    return WithAlpha(palette.color(QPalette::WindowText), IsDark(palette) ? 150 : 165);
}

void MuteLabel(QLabel* label)
{
    if(!label)
    {
        return;
    }
    QPalette pal = label->palette();
    pal.setColor(QPalette::WindowText, MutedText(pal));
    label->setPalette(pal);
}

void PaintCardFrame(QPainter& painter, const QRectF& rect, const QColor& base, bool selected, bool ghost,
                    const QPalette& palette, qreal radius)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setBrush(Qt::NoBrush);
    const qreal width = selected ? 2.0 : 1.0;
    const QRectF r = rect.adjusted(width / 2.0, width / 2.0, -width / 2.0, -width / 2.0);
    QColor edge = selected ? Accent(palette).lighter(125) : base.darker(160);
    if(!selected)
    {
        edge.setAlpha(ghost ? 140 : 230);
    }
    painter.setPen(QPen(edge, width, ghost ? Qt::DashLine : Qt::SolidLine));
    painter.drawRoundedRect(r, radius, radius);
    painter.restore();
}

void PaintListRow(QPainter& painter, const QStyleOptionViewItem& option)
{
    const QPalette& pal = option.palette;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, false);
    if(option.state & QStyle::State_Selected)
    {
        painter.fillRect(option.rect, WithAlpha(Accent(pal), IsDark(pal) ? 90 : 60));
    }
    else if(option.state & QStyle::State_MouseOver)
    {
        painter.fillRect(option.rect, WithAlpha(pal.color(QPalette::WindowText), 16));
    }
    painter.setPen(Line(pal, 28, 28));
    painter.drawLine(option.rect.bottomLeft(), option.rect.bottomRight());
    if(option.state & QStyle::State_HasFocus)
    {
        painter.setPen(QPen(Accent(pal), 1.0, Qt::DotLine));
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(option.rect.adjusted(0, 0, -1, -2));
    }
    painter.restore();
}

void PaintGuideLine(QPainter& painter, qreal x, qreal top, qreal bottom, const QColor& color)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, false);
    QPen pen(color, 1.0, Qt::DashLine);
    pen.setDashPattern({3.0, 3.0});
    painter.setPen(pen);
    painter.drawLine(QPointF(std::round(x) + 0.5, top), QPointF(std::round(x) + 0.5, bottom));
    painter.restore();
}

} // namespace PluginTheme
