// SPDX-License-Identifier: GPL-2.0-or-later

#include "SetupWizardHowTo.h"
#include "SetupWizardDialog.h"
#include <QCheckBox>
#include <QElapsedTimer>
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

    QSize sizeHint() const override { return QSize(420, heightForWidth(420)); }
    bool  hasHeightForWidth() const override { return true; }
    int   heightForWidth(int width) const override
    {
        return (int)std::lround(std::min(width, 560) * kH / kW);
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
    QColor Line() const { return palette().color(QPalette::Text); }
    QColor Faint() const
    {
        QColor c = palette().color(QPalette::Text);
        c.setAlphaF(0.45f);
        return c;
    }
    QColor Accent() const { return palette().color(QPalette::Highlight); }

    /* Which phase is showing and how far its line has drawn (0..1). */
    static int Phase(float seconds, int phases, float* grow)
    {
        const int phase = (int)(seconds / kPhaseS) % phases;
        *grow = Ease(std::fmod(seconds, kPhaseS) / kGrowS);
        return phase;
    }

    void Caption(QPainter& p, const QString& text) const
    {
        QFont f = font();
        f.setPointSizeF(f.pointSizeF() * 1.05);
        p.setFont(f);
        p.setPen(Line());
        p.drawText(QRectF(4, 197, kW - 8, kH - 199), Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, text);
    }

    /* A dotted line from a towards b, drawn up to grow; its dots creep slowly along it. */
    void Measure(QPainter& p, QPointF a, QPointF b, float grow, const QString& label = QString(),
                 QPointF label_at = QPointF(0, -10)) const
    {
        const QPointF end = a + (b - a) * grow;
        QPen pen(Accent(), 2.5, Qt::CustomDashLine, Qt::RoundCap);
        pen.setDashPattern({2.5, 2.5});
        pen.setDashOffset(-time_ * 2.0);
        p.setPen(pen);
        p.drawLine(a, end);
        p.setPen(QPen(Accent(), 2.0));
        p.setBrush(Accent());
        p.drawEllipse(a, 2.5, 2.5);
        if(grow > 0.99f)
        {
            p.drawEllipse(b, 2.5, 2.5);
        }
        p.setBrush(Qt::NoBrush);
        if(!label.isEmpty() && grow > 0.6f)
        {
            QColor c = Line();
            c.setAlphaF((grow - 0.6f) / 0.4f);
            p.setPen(c);
            const QPointF at = (a + b) * 0.5 + label_at;
            p.drawText(QRectF(at.x() - 60, at.y() - 7, 120, 14), Qt::AlignCenter, label);
        }
    }

    void Head(QPainter& p, QPointF centre, bool from_above) const
    {
        p.setPen(QPen(Line(), 2.0));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(centre, 15.0, 15.0);
        p.setBrush(Line());
        if(from_above)
        {
            p.drawEllipse(centre + QPointF(-6, -8), 2.0, 2.0);
            p.drawEllipse(centre + QPointF(6, -8), 2.0, 2.0);
        }
        else
        {
            p.drawEllipse(centre + QPointF(-10, -3), 2.0, 2.0);
        }
        p.setBrush(Qt::NoBrush);
    }

    /* The room from behind your chair: you at your desk, looking at the front wall. */
    void DrawRoom(QPainter& p, float seconds) const
    {
        float grow = 0.0f;
        const int phase = Phase(seconds, 3, &grow);
        const QRectF front(QPointF(95, 35), QPointF(205, 125));
        QColor wash = Accent();
        wash.setAlphaF(0.16f);
        p.fillRect(front, wash);
        p.setPen(QPen(Faint(), 1.5));
        p.drawRect(front);
        p.drawLine(front.topLeft(), QPointF(15, 5));
        p.drawLine(front.topRight(), QPointF(285, 5));
        p.drawLine(front.bottomLeft(), QPointF(15, 190));
        p.drawLine(front.bottomRight(), QPointF(285, 190));
        p.setPen(Line());
        p.drawText(QRectF(front.left(), front.top() + 4, front.width(), 2 * p.fontMetrics().lineSpacing() + 4),
                   Qt::AlignHCenter | Qt::AlignTop,
                   tr("front wall\n(you face it)"));
        p.setPen(Faint());
        p.drawText(QRectF(15, 70, 70, 30), Qt::AlignCenter, tr("left wall"));
        p.drawText(QRectF(215, 70, 70, 30), Qt::AlignCenter, tr("right wall"));

        /* Desk and screen against the front wall, you in front of them. */
        p.setPen(QPen(Faint(), 2.0));
        p.drawLine(QPointF(112, 116), QPointF(188, 116));
        p.drawLine(QPointF(118, 116), QPointF(116, 128));
        p.drawLine(QPointF(182, 116), QPointF(184, 128));
        p.setPen(QPen(Line(), 2.0));
        p.drawRect(QRectF(133, 90, 34, 20));
        p.drawLine(QPointF(150, 110), QPointF(150, 116));
        p.setBrush(palette().color(QPalette::Base));
        QPainterPath shoulders;
        shoulders.moveTo(118, 192);
        shoulders.cubicTo(120, 168, 180, 168, 182, 192);
        p.drawPath(shoulders);
        p.drawEllipse(QPointF(150, 160), 14.0, 14.0);
        p.setBrush(Qt::NoBrush);

        switch(phase)
        {
        case 0:
            Measure(p, front.bottomLeft(), front.bottomRight(), grow, tr("width"), QPointF(0, -18));
            Caption(p, tr("Width: left wall to right wall"));
            break;
        case 1:
            Measure(p, front.bottomRight(), QPointF(285, 190), grow, tr("depth"), QPointF(22, -8));
            Caption(p, tr("Depth: front wall to the wall behind you"));
            break;
        default:
            Measure(p, front.bottomRight(), front.topRight(), grow, tr("height"), QPointF(26, 0));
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
            /* From the side: front wall on the left. */
            p.setPen(QPen(Faint(), 2.0));
            p.drawLine(QPointF(40, 15), QPointF(40, 175));
            p.drawLine(QPointF(25, 175), QPointF(290, 175));
            p.setPen(QPen(Faint(), 1.5));
            p.drawRect(QRectF(50, 120, 90, 5));                        /* desk */
            p.drawLine(QPointF(135, 125), QPointF(135, 175));
            p.drawRect(QRectF(58, 80, 5, 40));                         /* monitor */
            p.drawRect(QRectF(185, 130, 38, 5));                       /* chair */
            p.drawLine(QPointF(220, 135), QPointF(220, 175));
            p.drawLine(QPointF(224, 88), QPointF(224, 135));
            p.drawText(QRectF(44, 18, 80, 14), Qt::AlignLeft, tr("front wall"));
            Head(p, QPointF(200, 80), false);
            if(phase == 0)
            {
                Measure(p, QPointF(188, 77), QPointF(40, 77), grow, tr("to the wall"));
                Caption(p, tr("Between your eyes to the front wall"));
            }
            else
            {
                Measure(p, QPointF(188, 77), QPointF(188, 175), grow);
                Caption(p, tr("Between your eyes down to the floor"));
            }
        }
        else
        {
            /* From above: the side wall on the left. */
            p.setPen(QPen(Faint(), 2.0));
            p.drawLine(QPointF(25, 20), QPointF(290, 20));
            p.drawLine(QPointF(40, 10), QPointF(40, 190));
            p.setPen(QPen(Faint(), 1.5));
            p.drawRect(QRectF(95, 24, 120, 34));                       /* desk */
            p.drawLine(QPointF(130, 28), QPointF(180, 28));            /* monitor */
            p.drawText(QRectF(44, 160, 80, 14), Qt::AlignLeft, tr("side wall"));
            Head(p, QPointF(155, 100), true);
            Measure(p, QPointF(140, 100), QPointF(40, 100), grow, tr("to the wall"));
            Caption(p, tr("Seen from above: your eyes to a side wall"));
        }
    }

    void DrawScreens(QPainter& p, float seconds) const
    {
        float grow = 0.0f;
        const int phase = Phase(seconds, 3, &grow);
        if(phase < 2)
        {
            p.setPen(QPen(Faint(), 2.0));
            p.drawLine(QPointF(30, 15), QPointF(30, 180));
            p.drawLine(QPointF(15, 180), QPointF(290, 180));
            p.drawText(QRectF(36, 16, 90, 14), Qt::AlignLeft, tr("side wall"));
            p.setPen(QPen(Faint(), 1.5));
            p.drawRect(QRectF(70, 130, 190, 5));                       /* desk */
            p.drawLine(QPointF(80, 135), QPointF(80, 180));
            p.drawLine(QPointF(250, 135), QPointF(250, 180));
            p.setPen(QPen(Line(), 2.0));
            p.drawRect(QRectF(115, 60, 90, 52));                       /* screen */
            p.drawLine(QPointF(160, 112), QPointF(160, 130));
            p.setBrush(Accent());
            p.setPen(Qt::NoPen);
            p.drawEllipse(QPointF(160, 86), 3.0, 3.0);
            p.setBrush(Qt::NoBrush);
            if(phase == 0)
            {
                Measure(p, QPointF(160, 86), QPointF(30, 86), grow, tr("to the wall"));
                Caption(p, tr("Middle of the picture to a side wall"));
            }
            else
            {
                Measure(p, QPointF(160, 86), QPointF(160, 180), grow);
                Caption(p, tr("Middle of the picture up from the floor"));
            }
        }
        else
        {
            /* From above: the screen turns slowly; the arc shows by how much. */
            p.setPen(QPen(Faint(), 2.0));
            p.drawLine(QPointF(20, 30), QPointF(280, 30));
            p.drawText(QRectF(20, 12, 260, 14), Qt::AlignCenter, tr("front wall"));
            const float turn = 25.0f * std::sin(time_ * 0.7f);
            const float r = turn * 3.14159265f / 180.0f;
            const QPointF c(150, 95);
            const QPointF half(std::cos(r) * 55.0, std::sin(r) * 55.0);
            p.setPen(QPen(Faint(), 1.0, Qt::DashLine));
            p.drawLine(c - QPointF(55, 0), c + QPointF(55, 0));
            p.setPen(QPen(Line(), 3.0));
            p.drawLine(c - half, c + half);
            p.setPen(QPen(Accent(), 2.0));
            const int start = 0;
            const int span = (int)std::lround(-turn * 16.0f);
            p.drawArc(QRectF(c.x() - 40, c.y() - 40, 80, 80), start, span);
            Head(p, QPointF(150, 165), true);
            p.setPen(Line());
            p.drawText(QRectF(205, 85, 80, 20), Qt::AlignLeft | Qt::AlignVCenter,
                       tr("%1°").arg(std::lround(turn)));
            Caption(p, tr("How far it is turned (0° = flat to the front wall)"));
        }
    }

    void DrawDevices(QPainter& p, float seconds) const
    {
        float grow = 0.0f;
        const int phase = Phase(seconds, 3, &grow);
        p.setPen(QPen(Faint(), 2.0));
        p.drawLine(QPointF(30, 15), QPointF(30, 180));
        p.drawLine(QPointF(15, 180), QPointF(290, 180));
        p.drawText(QRectF(36, 16, 90, 14), Qt::AlignLeft, tr("side wall"));
        p.setPen(QPen(Line(), 2.0));
        const QRectF box(190, 80, 55, 100);                             /* a PC case */
        p.drawRect(box);
        p.drawEllipse(QPointF(217, 110), 14.0, 14.0);
        p.drawEllipse(QPointF(217, 148), 14.0, 14.0);
        if(phase == 2)
        {
            /* Identify: a slow rainbow along its LEDs, first (red) to last. Colours only drift. */
            for(int i = 0; i < 8; i++)
            {
                QColor led = QColor::fromHsvF(std::fmod(i / 9.0f + time_ * 0.05f, 1.0f), 0.85f, 0.95f);
                p.setPen(Qt::NoPen);
                p.setBrush(led);
                p.drawEllipse(QPointF(198, 90 + i * 11.5), 3.2, 3.2);
            }
            p.setBrush(Qt::NoBrush);
            Caption(p, tr("Identify lights just that device"));
            return;
        }
        p.setBrush(Accent());
        p.setPen(Qt::NoPen);
        p.drawEllipse(box.center(), 3.0, 3.0);
        p.setBrush(Qt::NoBrush);
        if(phase == 0)
        {
            Measure(p, box.center(), QPointF(30, box.center().y()), grow, tr("to the wall"));
            Caption(p, tr("Middle of the device to a side wall"));
        }
        else
        {
            Measure(p, box.center(), QPointF(box.center().x(), 180), grow);
            Caption(p, tr("Middle of the device up from the floor"));
        }
    }

    void DrawStrips(QPainter& p, float seconds) const
    {
        /* From above: the strip is drawn corner by corner, then a bend's LED steps onto it. */
        const QPointF corners[] = {QPointF(70, 60), QPointF(230, 60), QPointF(230, 140), QPointF(150, 140)};
        const float lengths[] = {160.0f, 80.0f, 80.0f};
        const float total = 320.0f;
        p.setPen(QPen(Faint(), 2.0));
        p.drawRect(QRectF(40, 25, 220, 160));
        p.drawText(QRectF(40, 8, 220, 14), Qt::AlignCenter, tr("front wall"));
        const float cycle = std::fmod(seconds, 2.0f * kPhaseS);
        const bool drawing = cycle < kPhaseS;
        const float grow = drawing ? Ease(cycle / (kPhaseS * 0.8f)) : 1.0f;
        float left = grow * total;
        p.setPen(QPen(Accent(), 3.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        for(int k = 0; k < 3 && left > 0.0f; k++)
        {
            const float part = std::min(1.0f, left / lengths[k]);
            p.drawLine(corners[k], corners[k] + (corners[k + 1] - corners[k]) * part);
            left -= lengths[k];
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
                p.setPen(QPen(Accent(), 2.0));
                p.setBrush(k == 0 ? Accent() : palette().color(QPalette::Base));
                p.drawEllipse(corners[k], 5.0, 5.0);
            }
        }
        p.setBrush(Qt::NoBrush);
        if(drawing)
        {
            Caption(p, tr("Click the start (its first LED), each bend, then the end"));
            return;
        }
        /* A white LED creeping to the first bend: LED 12 sits on it. */
        const float t = Ease((cycle - kPhaseS) / (kPhaseS * 0.7f));
        const QPointF led = corners[0] + (corners[1] - corners[0]) * (0.7f + 0.3f * t);
        p.setPen(QPen(Line(), 1.5));
        p.setBrush(palette().color(QPalette::Base));
        p.drawEllipse(led, 6.0, 6.0);
        p.setBrush(Qt::NoBrush);
        p.drawText(QRectF(led.x() - 40, led.y() + 9, 80, 14), Qt::AlignCenter,
                   tr("LED %1").arg(9 + (int)std::lround(t * 3.0f)));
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
    picture_ = new SetupWizardHowToPicture(this);
    v->addWidget(picture_);
    text_ = new QLabel(this);
    text_->setWordWrap(true);
    v->addWidget(text_);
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
