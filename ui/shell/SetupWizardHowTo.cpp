// SPDX-License-Identifier: GPL-2.0-or-later

#include "SetupWizardHowTo.h"
#include "SetupWizardDialog.h"
#include <QCheckBox>
#include <QElapsedTimer>
#include <QFontMetricsF>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace
{
constexpr float kW = 300.0f;        /* drawing space; scaled to fit */
constexpr float kH = 245.0f;        /* the drawing above 195, two lines of caption under it */
constexpr float kPhaseS = 4.5f;     /* each measurement shows this long */
constexpr float kGrowS = 1.8f;      /* the dotted line draws itself over this long */

float Ease(float t)
{
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
}

/* The drawing: a few phases, each a dotted line drawing itself slowly from one place to another,
   with a caption under it. */
class SetupWizardHowToPicture : public QWidget
{
public:
    explicit SetupWizardHowToPicture(QWidget* parent) : QWidget(parent)
    {
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        timer_.setInterval(40);
        QObject::connect(&timer_, &QTimer::timeout, this, [this]() { update(); });
    }

    void SetKind(int kind)
    {
        kind_ = kind;
        clock_.restart();
        update();
    }

    QSize sizeHint() const override { return QSize(560, heightForWidth(560)); }
    bool  hasHeightForWidth() const override { return true; }
    int   heightForWidth(int width) const override
    {
        return (int)std::lround(std::min(width, 640) * kH / kW);
    }

protected:
    void showEvent(QShowEvent*) override
    {
        clock_.restart();
        timer_.start();
    }
    void hideEvent(QHideEvent*) override { timer_.stop(); }

    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const float s = std::min(width() / kW, height() / kH);
        p.translate((width() - kW * s) * 0.5, (height() - kH * s) * 0.5);
        p.scale(s, s);
        const float seconds = clock_.isValid() ? clock_.elapsed() / 1000.0f : 0.0f;
        time_ = seconds;
        Backdrop(p);
        switch(kind_)
        {
        case SetupWizardHowTo::ROOM:    DrawRoom(p, seconds); break;
        case SetupWizardHowTo::SEAT:    DrawSeat(p, seconds); break;
        case SetupWizardHowTo::SCREENS: DrawScreens(p, seconds); break;
        case SetupWizardHowTo::DEVICES: DrawDevices(p, seconds); break;
        default:                        DrawStrips(p, seconds); break;
        }
    }

private:
    /* Colours: all from the palette, so the pictures follow the light or dark theme. */
    static QColor Mix(const QColor& a, const QColor& b, float t)
    {
        return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t, a.greenF() + (b.greenF() - a.greenF()) * t,
                                a.blueF() + (b.blueF() - a.blueF()) * t);
    }
    QColor Ink() const       { return palette().color(QPalette::Text); }
    QColor Paper() const     { return palette().color(QPalette::Base); }
    QColor Accent() const    { return palette().color(QPalette::Highlight); }
    QColor Shade(float t) const { return Mix(Paper(), Ink(), t); }
    QColor Edge() const      { return Shade(0.45f); }
    QColor Furniture() const { return Shade(0.16f); }
    QColor Body() const      { return Shade(0.60f); }
    QColor Bezel() const     { return Shade(0.04f).darker(160); }
    /* Furniture lit from above: lighter at the top. */
    QBrush Wood(const QRectF& r) const
    {
        QLinearGradient g(r.topLeft(), r.bottomLeft());
        g.setColorAt(0.0, Shade(0.22f));
        g.setColorAt(1.0, Shade(0.12f));
        return g;
    }

    /* Which phase is showing and how far its line has drawn (0..1). */
    static int Phase(float seconds, int phases, float* grow)
    {
        const int phase = (int)(seconds / kPhaseS) % phases;
        *grow = Ease(std::fmod(seconds, kPhaseS) / kGrowS);
        return phase;
    }

    /* The card the drawing sits on. */
    void Backdrop(QPainter& p) const
    {
        p.setPen(QPen(Shade(0.14f), 0.8));
        p.setBrush(Paper());
        p.drawRoundedRect(QRectF(1, 1, kW - 2, 193), 6, 6);
        p.setBrush(Qt::NoBrush);
    }

    void Caption(QPainter& p, const QString& text) const
    {
        QFont f = font();
        f.setPointSizeF(f.pointSizeF() * 1.05);
        p.setFont(f);
        p.setPen(Ink());
        p.drawText(QRectF(4, 199, kW - 8, kH - 201), Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, text);
        p.setFont(font());
    }

    /* A short label on a soft background, readable over anything. */
    void Pill(QPainter& p, QPointF centre, const QString& text, float alpha = 1.0f) const
    {
        p.save();
        QFont small = p.font();
        small.setPointSizeF(small.pointSizeF() * 0.85);
        p.setFont(small);
        const QFontMetricsF fm(small);
        const QRectF box(centre.x() - fm.horizontalAdvance(text) * 0.5 - 6, centre.y() - fm.height() * 0.5 - 1,
                         fm.horizontalAdvance(text) + 12, fm.height() + 2);
        QColor back = Paper();
        back.setAlphaF(0.85f * alpha);
        QColor edge = Accent();
        edge.setAlphaF(0.6f * alpha);
        QColor ink = Ink();
        ink.setAlphaF(alpha);
        p.setPen(QPen(edge, 0.8));
        p.setBrush(back);
        p.drawRoundedRect(box, box.height() * 0.5, box.height() * 0.5);
        p.setBrush(Qt::NoBrush);
        p.setPen(ink);
        p.drawText(box, Qt::AlignCenter, text);
        p.restore();
    }

    /* A wall or floor cut through: a filled band with light hatching. */
    void Solid(QPainter& p, const QRectF& band) const
    {
        p.setPen(Qt::NoPen);
        p.setBrush(Shade(0.22f));
        p.drawRect(band);
        p.setBrush(Qt::NoBrush);
        p.save();
        p.setClipRect(band);
        QColor hatch = Edge();
        hatch.setAlphaF(0.3f);
        p.setPen(QPen(hatch, 0.7));
        for(float x = band.left() - band.height(); x < band.right(); x += 4.0f)
        {
            p.drawLine(QPointF(x, band.bottom()), QPointF(x + band.height(), band.top()));
        }
        p.restore();
    }

    void WallLabel(QPainter& p, const QRectF& at, const QString& text, Qt::Alignment align = Qt::AlignLeft) const
    {
        p.setPen(Edge());
        p.drawText(at, align | Qt::AlignVCenter, text);
    }

    /* The spot measured from: a dot with a soft halo. */
    void Dot(QPainter& p, QPointF at) const
    {
        QColor halo = Accent();
        halo.setAlphaF(0.25f);
        p.setPen(Qt::NoPen);
        p.setBrush(halo);
        p.drawEllipse(at, 5.0, 5.0);
        p.setBrush(Accent());
        p.drawEllipse(at, 2.3, 2.3);
        p.setBrush(Qt::NoBrush);
    }

    /* A dotted line from a towards b, drawn up to grow; its dots creep slowly along it. */
    void Measure(QPainter& p, QPointF a, QPointF b, float grow, const QString& label = QString(),
                 QPointF label_at = QPointF(0, -12)) const
    {
        const QPointF end = a + (b - a) * grow;
        QColor glow = Accent();
        glow.setAlphaF(0.18f);
        p.setPen(QPen(glow, 4.0, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(a, end);
        QPen pen(Accent(), 1.5, Qt::CustomDashLine, Qt::RoundCap);
        pen.setDashPattern({3.0, 2.5});
        pen.setDashOffset(-time_ * 2.0);
        p.setPen(pen);
        p.drawLine(a, end);
        Dot(p, a);
        if(grow > 0.99f)
        {
            /* A short bar where it meets the wall or floor. */
            const QPointF dir = (b - a) / std::max(1.0, std::hypot(b.x() - a.x(), b.y() - a.y()));
            const QPointF across(-dir.y() * 5.0, dir.x() * 5.0);
            p.setPen(QPen(Accent(), 1.5, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(b - across, b + across);
        }
        if(!label.isEmpty() && grow > 0.6f)
        {
            Pill(p, (a + b) * 0.5 + label_at, label, (grow - 0.6f) / 0.4f);
        }
    }

    /* A desk seen from the front or side: top and legs. */
    void Desk(QPainter& p, float left, float right, float top, float floor, float leg_inset) const
    {
        p.setPen(QPen(Edge(), 0.9));
        p.setBrush(Furniture());
        p.drawRect(QRectF(left + leg_inset, top + 5, 4, floor - top - 5));
        p.drawRect(QRectF(right - leg_inset - 4, top + 5, 4, floor - top - 5));
        const QRectF board(left, top, right - left, 5);
        p.setBrush(Wood(board));
        p.drawRoundedRect(board, 1.5, 1.5);
        p.setBrush(Qt::NoBrush);
    }

    /* A monitor from the front: bezel, a lit picture, a stand down to the desk top. */
    void Monitor(QPainter& p, const QRectF& picture, float desk_top) const
    {
        const float cx = (float)picture.center().x();
        p.setPen(QPen(Edge(), 0.9));
        p.setBrush(Furniture());
        p.drawRect(QRectF(cx - 3, picture.bottom(), 6, desk_top - picture.bottom()));
        p.drawRoundedRect(QRectF(cx - picture.width() * 0.2, desk_top - 3, picture.width() * 0.4, 3), 1.5, 1.5);
        p.setBrush(Bezel());
        p.drawRoundedRect(picture.adjusted(-4, -4, 4, 5), 3, 3);
        QLinearGradient lit(picture.topLeft(), picture.bottomRight());
        QColor bright = Accent().lighter(135);
        QColor deep = Accent().darker(160);
        bright.setAlphaF(0.9f);
        deep.setAlphaF(0.9f);
        lit.setColorAt(0.0, bright);
        lit.setColorAt(1.0, deep);
        p.setPen(Qt::NoPen);
        p.setBrush(lit);
        p.drawRect(picture);
        p.setBrush(Qt::NoBrush);
    }

    /* You from above: chair, shoulders, head, nose towards the front wall (up). */
    void TopPerson(QPainter& p, QPointF head, bool chair) const
    {
        if(chair)
        {
            const QRectF seat(head.x() - 16, head.y() - 2, 32, 28);
            p.setPen(QPen(Edge(), 0.9));
            p.setBrush(Wood(seat));
            p.drawRoundedRect(seat, 6, 6);
            p.drawRoundedRect(QRectF(head.x() - 15, head.y() + 22, 30, 5), 2.5, 2.5);
        }
        p.setPen(QPen(Body().darker(115), 0.8));
        p.setBrush(Body());
        p.drawRoundedRect(QRectF(head.x() - 19, head.y() - 1, 38, 13), 6.5, 6.5);
        p.setBrush(Body().darker(120));
        p.drawEllipse(head + QPointF(0, -7.5), 2.2, 2.2);
        p.drawEllipse(head, 8.0, 8.5);
        p.setBrush(Qt::NoBrush);
    }

    /* A point in the room seen from behind your chair. x: left wall 0 .. right wall 1, y: floor 0 ..
       ceiling 1, z: front wall 0 .. towards you 1. */
    static QPointF Room(float x, float y, float z)
    {
        const float left = 95.0f - 80.0f * z;
        const float right = 205.0f + 80.0f * z;
        const float top = 35.0f - 30.0f * z;
        const float bottom = 125.0f + 65.0f * z;
        return QPointF(left + (right - left) * x, bottom - (bottom - top) * y);
    }

    /* The room from behind your chair: you at your desk, looking at the front wall. */
    void DrawRoom(QPainter& p, float seconds) const
    {
        float grow = 0.0f;
        const int phase = Phase(seconds, 3, &grow);
        const QRectF front(Room(0, 1, 0), Room(1, 0, 0));
        auto quad = [&p](QPointF a, QPointF b, QPointF c, QPointF d, const QBrush& fill) {
            QPainterPath path;
            path.moveTo(a);
            path.lineTo(b);
            path.lineTo(c);
            path.lineTo(d);
            path.closeSubpath();
            p.fillPath(path, fill);
        };
        QLinearGradient floor(0, front.bottom(), 0, 190);
        floor.setColorAt(0.0, Shade(0.14f));
        floor.setColorAt(1.0, Shade(0.05f));
        quad(Room(0, 0, 0), Room(1, 0, 0), Room(1, 0, 1), Room(0, 0, 1), floor);
        quad(Room(0, 1, 0), Room(0, 0, 0), Room(0, 0, 1), Room(0, 1, 1), Shade(0.07f));
        quad(Room(1, 1, 0), Room(1, 0, 0), Room(1, 0, 1), Room(1, 1, 1), Shade(0.07f));
        QColor wash = Mix(Paper(), Accent(), 0.22f);
        p.fillRect(front, wash);
        p.setPen(QPen(Edge(), 1.0));
        p.drawRect(front);
        p.drawLine(front.topLeft(), Room(0, 1, 1));
        p.drawLine(front.topRight(), Room(1, 1, 1));
        p.drawLine(front.bottomLeft(), Room(0, 0, 1));
        p.drawLine(front.bottomRight(), Room(1, 0, 1));
        p.setPen(Ink());
        p.drawText(QRectF(front.left(), front.top() + 4, front.width(), 2 * p.fontMetrics().lineSpacing() + 4),
                   Qt::AlignHCenter | Qt::AlignTop, tr("front wall\n(you face it)"));
        WallLabel(p, QRectF(15, 70, 70, 30), tr("left wall"), Qt::AlignHCenter);
        WallLabel(p, QRectF(215, 70, 70, 30), tr("right wall"), Qt::AlignHCenter);

        Desk(p, 112, 188, 112, 128, 4);
        Monitor(p, QRectF(134, 88, 32, 18), 112);
        /* You from behind. */
        p.setPen(Qt::NoPen);
        p.setBrush(Body());
        QPainterPath shoulders;
        shoulders.moveTo(116, 194);
        shoulders.cubicTo(118, 166, 182, 166, 184, 194);
        shoulders.closeSubpath();
        p.drawPath(shoulders);
        p.drawRect(QRectF(144, 160, 12, 12));
        p.setBrush(Body().darker(125));
        p.drawEllipse(QPointF(150, 152), 14.0, 15.0);
        p.setBrush(Qt::NoBrush);

        switch(phase)
        {
        case 0:
            Measure(p, front.bottomLeft(), front.bottomRight(), grow, tr("width"), QPointF(0, -20));
            Caption(p, tr("Width: left wall to right wall"));
            break;
        case 1:
            Measure(p, front.bottomRight(), Room(1, 0, 1), grow, tr("depth"), QPointF(24, -8));
            Caption(p, tr("Depth: front wall to the wall behind you"));
            break;
        default:
            Measure(p, front.bottomRight(), front.topRight(), grow, tr("height"), QPointF(28, 0));
            Caption(p, tr("Height: floor to ceiling"));
            break;
        }
    }

    void DrawSeat(QPainter& p, float seconds) const
    {
        float grow = 0.0f;
        const int phase = Phase(seconds, 3, &grow);
        if(phase < 2)
        {
            /* From the side: front wall on the left, you on your chair facing it. */
            Solid(p, QRectF(26, 8, 12, 172));
            Solid(p, QRectF(26, 178, 268, 10));
            WallLabel(p, QRectF(44, 10, 120, 16), tr("front wall"));
            Desk(p, 38, 140, 118, 178, 8);
            /* Monitor from the side, its picture facing you. */
            p.setPen(QPen(Edge(), 0.9));
            p.setBrush(Furniture());
            p.drawRect(QRectF(58, 104, 4, 14));
            p.drawRoundedRect(QRectF(50, 115, 22, 3), 1.5, 1.5);
            p.setBrush(Bezel());
            p.drawRoundedRect(QRectF(56, 62, 8, 44), 2, 2);
            p.setPen(QPen(Accent(), 2.0));
            p.drawLine(QPointF(65, 65), QPointF(65, 103));
            /* Chair. */
            p.setPen(QPen(Edge(), 0.9));
            p.setBrush(Furniture());
            p.drawRoundedRect(QRectF(222, 74, 8, 60), 3, 3);
            p.drawRect(QRectF(204, 138, 5, 32));
            p.drawRoundedRect(QRectF(188, 168, 38, 4), 2, 2);
            p.drawEllipse(QPointF(191, 175), 3.0, 3.0);
            p.drawEllipse(QPointF(223, 175), 3.0, 3.0);
            p.drawRoundedRect(QRectF(184, 131, 46, 7), 3, 3);
            /* You, sitting. */
            auto limb = [&p, this](QPointF a, QPointF b, float width) {
                p.setPen(QPen(Body(), width, Qt::SolidLine, Qt::RoundCap));
                p.drawLine(a, b);
            };
            limb(QPointF(212, 124), QPointF(170, 125), 10);   /* thigh */
            limb(QPointF(170, 125), QPointF(166, 168), 8);   /* shin */
            limb(QPointF(166, 172), QPointF(152, 173), 5);    /* foot */
            limb(QPointF(204, 90), QPointF(212, 124), 14);    /* body */
            limb(QPointF(200, 82), QPointF(203, 90), 6);      /* neck */
            limb(QPointF(204, 95), QPointF(190, 112), 6.5);     /* upper arm */
            limb(QPointF(190, 112), QPointF(142, 114), 5.5);    /* forearm, on the desk */
            p.setPen(Qt::NoPen);
            p.setBrush(Body().darker(125));
            p.drawEllipse(QPointF(197, 72), 11.0, 11.5);
            p.setBrush(Qt::NoBrush);
            const QPointF eyes(187, 69);
            Dot(p, eyes);
            if(phase == 0)
            {
                Measure(p, eyes, QPointF(38, 69), grow, tr("to the wall"), QPointF(0, -16));
                Caption(p, tr("Between your eyes, straight ahead to the front wall"));
            }
            else
            {
                Measure(p, eyes, QPointF(187, 178), grow, tr("to the floor"), QPointF(-34, 0));
                Caption(p, tr("Between your eyes, down to the floor"));
            }
            return;
        }
        /* From above: front wall at the top, a side wall on the left. */
        Solid(p, QRectF(26, 8, 268, 10));
        Solid(p, QRectF(26, 8, 10, 186));
        WallLabel(p, QRectF(236, 20, 60, 16), tr("front wall"));
        WallLabel(p, QRectF(42, 172, 120, 16), tr("side wall"));
        p.setPen(QPen(Edge(), 0.9));
        p.setBrush(Furniture());
        p.drawRoundedRect(QRectF(95, 18, 120, 36), 2, 2);              /* desk */
        p.drawRoundedRect(QRectF(132, 40, 46, 9), 2, 2);               /* keyboard */
        p.setBrush(Bezel());
        p.drawRoundedRect(QRectF(124, 24, 62, 6), 2, 2);               /* monitor */
        p.setPen(QPen(Accent(), 2.0));
        p.drawLine(QPointF(127, 31), QPointF(183, 31));
        TopPerson(p, QPointF(155, 96), true);
        p.setPen(QPen(Body(), 4.5, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(139, 99), QPointF(142, 56));
        p.drawLine(QPointF(171, 99), QPointF(168, 56));
        Measure(p, QPointF(150, 96), QPointF(36, 96), grow, tr("to the wall"), QPointF(0, -14));
        Caption(p, tr("Seen from above: your eyes to the nearer side wall"));
    }

    void DrawScreens(QPainter& p, float seconds) const
    {
        float grow = 0.0f;
        const int phase = Phase(seconds, 4, &grow);
        if(phase < 3)
        {
            /* Facing the front wall: a side wall on the left, the screen on the desk. */
            Solid(p, QRectF(20, 8, 12, 172));
            Solid(p, QRectF(20, 178, 274, 10));
            WallLabel(p, QRectF(38, 10, 120, 16), tr("side wall"));
            Desk(p, 62, 270, 128, 178, 10);
            const QRectF picture(112, 54, 96, 54);
            Monitor(p, picture, 128);
            const QPointF middle = picture.center();
            if(phase == 0)
            {
                Measure(p, middle, QPointF(32, middle.y()), grow, tr("to the wall"), QPointF(0, -14));
                Caption(p, tr("Middle of the picture to the nearer side wall"));
            }
            else if(phase == 1)
            {
                Measure(p, middle, QPointF(middle.x(), 178), grow, tr("up from the floor"), QPointF(52, 18));
                Caption(p, tr("Middle of the picture up from the floor"));
            }
            else
            {
                Measure(p, QPointF(picture.left(), 42), QPointF(picture.right(), 42), grow, tr("width"),
                        QPointF(0, -10));
                Measure(p, QPointF(222, picture.top()), QPointF(222, picture.bottom()), grow, tr("height"),
                        QPointF(30, 0));
                Caption(p, tr("Width and height of the lit picture, not the frame"));
            }
            return;
        }
        /* From above: the screen turns slowly; the arc shows by how much. */
        Solid(p, QRectF(20, 8, 260, 10));
        WallLabel(p, QRectF(20, 20, 260, 16), tr("front wall"), Qt::AlignHCenter);
        p.setPen(QPen(Edge(), 0.9));
        p.setBrush(Furniture());
        p.drawRoundedRect(QRectF(70, 52, 160, 56), 3, 3);              /* desk */
        p.setBrush(Qt::NoBrush);
        const float turn = 25.0f * std::sin(time_ * 0.7f);
        const float r = turn * 3.14159265f / 180.0f;
        const QPointF c(150, 78);
        const QPointF half(std::cos(r) * 55.0, std::sin(r) * 55.0);
        const QPointF face(-std::sin(r) * 4.0, std::cos(r) * 4.0);  /* towards you */
        QPen straight(Edge(), 1.0, Qt::DashLine);
        p.setPen(straight);
        p.drawLine(c - QPointF(62, 0), c + QPointF(62, 0));
        QColor arc = Accent();
        arc.setAlphaF(0.25f);
        p.setPen(Qt::NoPen);
        p.setBrush(arc);
        p.drawPie(QRectF(c.x() - 44, c.y() - 44, 88, 88), 0, (int)std::lround(-turn * 16.0f));
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(Bezel(), 5.0, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(c - half, c + half);
        p.setPen(QPen(Accent(), 1.6, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(c - half * 0.92 + face, c + half * 0.92 + face);
        Pill(p, QPointF(246, 78), tr("%1°").arg(std::lround(turn)));
        TopPerson(p, QPointF(150, 150), true);
        Caption(p, tr("How far it is turned (0° = flat to the front wall)"));
    }

    void DrawDevices(QPainter& p, float seconds) const
    {
        float grow = 0.0f;
        const int phase = Phase(seconds, 3, &grow);
        Solid(p, QRectF(20, 8, 12, 172));
        Solid(p, QRectF(20, 178, 274, 10));
        WallLabel(p, QRectF(38, 10, 120, 16), tr("side wall"));
        /* A PC case on the floor: glass side, two fans, an LED strip down its front edge. */
        const QRectF box(180, 64, 66, 114);
        p.setPen(QPen(Edge(), 1.0));
        p.setBrush(Shade(0.10f));
        p.drawRoundedRect(box, 4, 4);
        QColor glass = Mix(Paper(), Accent(), 0.08f);
        p.setBrush(glass);
        p.drawRoundedRect(box.adjusted(6, 6, -18, -6), 2, 2);
        p.setBrush(Qt::NoBrush);
        const bool identify = phase == 2;
        const QPointF fans[] = {QPointF(207, 96), QPointF(207, 146)};
        for(int f = 0; f < 2; f++)
        {
            const QColor ring = identify ? QColor::fromHsvF(std::fmod(f * 0.4f + time_ * 0.05f, 1.0f), 0.8f, 0.95f)
                                         : Edge();
            p.setPen(QPen(ring, 1.4));
            p.drawEllipse(fans[f], 15.0, 15.0);
            p.setPen(QPen(Edge(), 0.8));
            for(int b = 0; b < 4; b++)
            {
                const float a = time_ * 0.8f + b * 1.5708f;
                QPainterPath blade;
                blade.moveTo(fans[f]);
                blade.quadTo(fans[f] + QPointF(std::cos(a) * 11.0, std::sin(a) * 11.0),
                             fans[f] + QPointF(std::cos(a + 0.7f) * 12.0, std::sin(a + 0.7f) * 12.0));
                p.drawPath(blade);
            }
            p.setBrush(Edge());
            p.drawEllipse(fans[f], 3.0, 3.0);
            p.setBrush(Qt::NoBrush);
        }
        for(int i = 0; i < 9; i++)
        {
            const QPointF led(238, box.top() + 10 + i * (box.height() - 20) / 8.0f);
            if(identify)
            {
                /* Identify: a slow rainbow, first (red) to last. Colours only drift, nothing blinks. */
                QColor c = QColor::fromHsvF(std::fmod(i / 10.0f + time_ * 0.05f, 1.0f), 0.85f, 0.95f);
                QColor halo = c;
                halo.setAlphaF(0.3f);
                p.setPen(Qt::NoPen);
                p.setBrush(halo);
                p.drawEllipse(led, 4.5, 4.5);
                p.setBrush(c);
                p.drawEllipse(led, 2.0, 2.0);
            }
            else
            {
                p.setPen(Qt::NoPen);
                p.setBrush(Edge());
                p.drawEllipse(led, 1.6, 1.6);
            }
            p.setBrush(Qt::NoBrush);
        }
        if(identify)
        {
            Caption(p, tr("Identify lights just that device, so you know which one it is"));
            return;
        }
        const QPointF middle = box.center();
        if(phase == 0)
        {
            Measure(p, middle, QPointF(32, middle.y()), grow, tr("to the wall"), QPointF(0, -14));
            Caption(p, tr("Middle of the device to the nearer side wall"));
        }
        else
        {
            Measure(p, middle, QPointF(middle.x(), 178), grow, tr("to the floor"), QPointF(-50, 0));
            Caption(p, tr("Middle of the device up from the floor"));
        }
    }

    void DrawStrips(QPainter& p, float seconds) const
    {
        /* From above: the strip is drawn corner by corner, then a bend's LED steps onto it. */
        const QPointF corners[] = {QPointF(70, 64), QPointF(230, 64), QPointF(230, 144), QPointF(150, 144)};
        const float lengths[] = {160.0f, 80.0f, 80.0f};
        const float total = 320.0f;
        p.setPen(QPen(Edge(), 0.9));
        p.setBrush(Shade(0.05f));
        p.drawRect(QRectF(36, 26, 228, 164));
        p.setBrush(Qt::NoBrush);
        Solid(p, QRectF(36, 18, 228, 8));
        WallLabel(p, QRectF(36, 2, 228, 16), tr("front wall (seen from above)"), Qt::AlignHCenter);
        p.setPen(QPen(Edge(), 0.9));
        p.setBrush(Furniture());
        p.drawRoundedRect(QRectF(66, 26, 168, 34), 2, 2);              /* desk */
        p.setBrush(Bezel());
        p.drawRoundedRect(QRectF(120, 32, 60, 6), 2, 2);               /* monitor */
        p.setBrush(Qt::NoBrush);
        TopPerson(p, QPointF(110, 116), true);

        const float cycle = std::fmod(seconds, 2.0f * kPhaseS);
        const bool drawing = cycle < kPhaseS;
        const float grow = drawing ? Ease(cycle / (kPhaseS * 0.8f)) : 1.0f;
        /* The strip so far: a soft glow, the strip, its LEDs. */
        QPainterPath strip;
        strip.moveTo(corners[0]);
        float left = grow * total;
        for(int k = 0; k < 3 && left > 0.0f; k++)
        {
            const float part = std::min(1.0f, left / lengths[k]);
            strip.lineTo(corners[k] + (corners[k + 1] - corners[k]) * part);
            left -= lengths[k];
        }
        QColor glow = Accent();
        glow.setAlphaF(0.16f);
        p.setPen(QPen(glow, 6.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(strip);
        p.setPen(QPen(Accent().darker(140), 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(strip);
        p.setPen(Qt::NoPen);
        p.setBrush(Accent().lighter(160));
        for(float d = 0.0f; d < grow * total; d += 7.0f)
        {
            p.drawEllipse(strip.pointAtPercent(std::min(1.0, (double)(d / (grow * total)))), 0.9, 0.9);
        }
        for(int k = 0; k < 4; k++)
        {
            float before = 0.0f;
            for(int j = 0; j < k; j++)
            {
                before += lengths[j];
            }
            if(grow * total + 0.5f >= before)
            {
                p.setPen(QPen(Accent(), 1.3));
                p.setBrush(k == 0 ? Accent() : Paper());
                p.drawEllipse(corners[k], 3.8, 3.8);
            }
        }
        p.setBrush(Qt::NoBrush);
        if(drawing)
        {
            Caption(p, tr("Click the start (its first LED), each bend, then the end"));
            return;
        }
        /* A lit LED creeping to the first bend: LED 12 sits on it. */
        const float t = Ease((cycle - kPhaseS) / (kPhaseS * 0.7f));
        const QPointF led = corners[0] + (corners[1] - corners[0]) * (0.7f + 0.3f * t);
        QColor halo = Ink();
        halo.setAlphaF(0.25f);
        p.setPen(Qt::NoPen);
        p.setBrush(halo);
        p.drawEllipse(led, 6.5, 6.5);
        p.setPen(QPen(Ink(), 1.0));
        p.setBrush(Paper());
        p.drawEllipse(led, 3.2, 3.2);
        p.setBrush(Qt::NoBrush);
        Pill(p, led + QPointF(0, 16), tr("LED %1").arg(9 + (int)std::lround(t * 3.0f)));
        Caption(p, tr("Step the bend's LED until it sits on the bend"));
    }

    int           kind_ = SetupWizardHowTo::ROOM;
    QTimer        timer_;
    QElapsedTimer clock_;
    mutable float time_ = 0.0f;
};

SetupWizardHowTo::SetupWizardHowTo(QWidget* parent)
    : QWidget(parent)
{
    QVBoxLayout* v = new QVBoxLayout(this);
    title_ = new QLabel(this);
    QFont big = title_->font();
    big.setPointSizeF(big.pointSizeF() * 1.3);
    big.setBold(true);
    title_->setFont(big);
    v->addWidget(title_);
    text_ = new QLabel(this);
    text_->setWordWrap(true);
    v->addWidget(text_);
    picture_ = new SetupWizardHowToPicture(this);
    v->addWidget(picture_);
    example_ = new QLabel(this);
    example_->setWordWrap(true);
    v->addWidget(example_);
    needs_ = new QLabel(this);
    needs_->setWordWrap(true);
    needs_->setTextFormat(Qt::RichText);
    v->addWidget(needs_);
    v->addStretch(1);
    hide_ = new QCheckBox(tr("Don't show these again"), this);
    hide_->setToolTip(tr("Turn them back on in the Setup tab: Wizard"));
    v->addWidget(hide_);
    SetKind(ROOM);
}

void SetupWizardHowTo::SetKind(int kind)
{
    picture_->SetKind(kind);
    auto L = [](float mm) { return SetupWizardLengthText(mm); };
    needs_->setVisible(kind == ROOM);
    switch(kind)
    {
    case ROOM:
        title_->setText(tr("Measuring the room"));
        text_->setText(tr("The front wall is the wall you look at when you sit at your desk; the back wall is behind "
                          "you. Measure wall to wall along the floor (width, then depth), then floor to ceiling. "
                          "Rough is fine to start: every number can be fine-tuned later."));
        example_->setText(tr("Example: %1 wide, %2 deep, %3 high.").arg(L(3600), L(4000), L(2400)));
        needs_->setText(tr("<b>You'll need</b><ul>"
                           "<li>A long tape measure (5 m / 16 ft) or a laser measure</li>"
                           "<li>A phone measuring app is fine for rough distances</li>"
                           "<li>A helper makes the long ones easier</li></ul>"));
        break;
    case SEAT:
        title_->setText(tr("Measuring where you sit"));
        text_->setText(tr("Sit the way you normally do. Measure from the spot between your eyes: straight ahead to the "
                          "front wall, sideways to the nearer side wall, and down to the floor. Lighting effects are "
                          "aimed at this point."));
        example_->setText(tr("Example: %1 from the front wall, %2 from the left wall, %3 up.")
                              .arg(L(900), L(1500), L(1150)));
        break;
    case SCREENS:
        title_->setText(tr("Measuring your screens"));
        text_->setText(tr("Find the middle of the picture. Measure from it to the nearer side wall, to the front wall, "
                          "and down to the floor. Then measure the picture's width and height: the lit area, not the "
                          "frame."));
        example_->setText(tr("Example: a 27-inch monitor, picture %1 × %2, middle %3 up and %4 from the front wall.")
                              .arg(L(597), L(336), L(1100), L(300)));
        break;
    case DEVICES:
        title_->setText(tr("Measuring devices"));
        text_->setText(tr("Tick Place on a device and press Identify: only that device lights up, so you know which one "
                          "you're measuring. Measure to its middle from a side wall, the front wall and the floor, "
                          "then pick which way it faces. Something in separate pieces, like a pair of speakers, can "
                          "be placed one zone at a time."));
        example_->setText(tr("Example: a PC case on the floor, middle %1 up, %2 from the right wall, %3 from the "
                             "front wall.").arg(L(250), L(400), L(500)));
        break;
    default:
        title_->setText(tr("Drawing strips"));
        text_->setText(tr("Click where the strip starts (its first LED), each bend, and where it ends. Use the view "
                          "tabs to follow it up a wall or over the ceiling. Then light each bend's LED on the real "
                          "strip and nudge it with the arrows until it sits on the bend."));
        example_->setText(tr("Example: under the desk edge, starting %1 from the left wall, %2 to the right, then "
                             "%3 towards you.").arg(L(900), L(1200), L(600)));
        break;
    }
}
