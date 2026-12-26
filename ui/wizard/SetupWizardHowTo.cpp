// SPDX-License-Identifier: GPL-2.0-or-later

#include "SetupWizardHowTo.h"
#include "SetupWizardDialog.h"
#include <QCheckBox>
#include <QElapsedTimer>
#include <QFontInfo>
#include <QFontMetricsF>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <vector>

static constexpr float kW = 640.0f;      /* drawing space; scaled to fit */
static constexpr float kScene = 360.0f;  /* the picture; the step's caption sits on it, the phase dots under it */
static constexpr float kH = 382.0f;
static constexpr float kFloor = 320.0f;  /* side views: where the floor starts */
static constexpr float kPhaseS = 5.0f;   /* each measurement shows this long */
static constexpr float kGrowS = 2.2f;    /* the tape draws itself over this long */
static constexpr float kPi = 3.14159265f;

static float Ease(float t)
{
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

static QPointF Along(QPointF a, QPointF b, float t)
{
    return a + (b - a) * t;
}

static QColor Alpha(QColor c, float a)
{
    c.setAlphaF(std::clamp(a, 0.0f, 1.0f));
    return c;
}

/* LED colours: hues that drift slowly round the wheel. Nothing blinks or flashes. */
static QColor Hue(float degrees, float light = 0.6f, float alpha = 1.0f)
{
    float h = std::fmod(degrees / 360.0f, 1.0f);
    if(h < 0.0f)
    {
        h += 1.0f;
    }
    return QColor::fromHslF(h, 0.88f, light, alpha);
}

/* Black plastic (screens, cases, keyboards) looks dark in either theme. */
static QColor Plastic(float t)
{
    const int v = (int)std::lround(13.0f + 70.0f * t);
    return QColor(v, v, v);
}

static const QColor kScreenLight(110, 170, 255);
static const QColor kShadow(0, 0, 0, 90);
static const QColor kBrown(150, 118, 86);

static QLinearGradient Lin(QPointF a, QPointF b, const QColor& from, const QColor& to)
{
    QLinearGradient g(a, b);
    g.setColorAt(0.0, from);
    g.setColorAt(1.0, to);
    return g;
}

namespace
{
/* What a scene shows under itself: which phase, how many, and its caption. */
struct Footing
{
    int     phase;
    int     phases;
    QString caption;
};
} // namespace

/* The drawing: a small room scene; a tape measure draws itself from one place to another while the
   LEDs drift slowly through their colours. */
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

    QSize sizeHint() const override { return QSize(520, heightForWidth(520)); }
    bool  hasHeightForWidth() const override { return true; }
    int   heightForWidth(int width) const override
    {
        return (int)std::lround(std::min(width, 580) * kH / kW);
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
        scale_ = std::min(width() / kW, height() / kH);
        p.translate((width() - kW * scale_) * 0.5, (height() - kH * scale_) * 0.5);
        p.scale(scale_, scale_);
        const float seconds = clock_.isValid() ? clock_.elapsed() / 1000.0f : 0.0f;
        p.save();
        QPainterPath card;
        card.addRoundedRect(QRectF(0, 0, kW, kScene), 8, 8);
        p.setClipPath(card);
        Footing foot;
        switch(kind_)
        {
        case SetupWizardHowTo::ROOM:    foot = DrawRoom(p, seconds); break;
        case SetupWizardHowTo::SEAT:    foot = DrawSeat(p, seconds); break;
        case SetupWizardHowTo::SCREENS: foot = DrawScreens(p, seconds); break;
        case SetupWizardHowTo::DEVICES: foot = DrawDevices(p, seconds); break;
        default:                        foot = DrawStrips(p, seconds); break;
        }
        Vignette(p);
        Banner(p, foot);
        p.restore();
        Footer(p, foot);
    }

private:
    /* ---- Colours. Walls, floor, people and labels come from the palette, so the pictures follow
       the light or dark theme; lights, screens and black plastic keep their own colours. ---- */
    static QColor Mix(const QColor& a, const QColor& b, float t)
    {
        return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t, a.greenF() + (b.greenF() - a.greenF()) * t,
                                a.blueF() + (b.blueF() - a.blueF()) * t);
    }
    QColor Ink() const        { return palette().color(QPalette::Text); }
    QColor Paper() const      { return palette().color(QPalette::Base); }
    QColor Accent() const     { return palette().color(QPalette::Highlight); }
    QColor Shade(float t) const { return Mix(Paper(), Ink(), std::clamp(t, 0.0f, 1.0f)); }
    bool   DarkTheme() const  { return Paper().lightnessF() < 0.5f; }
    /* People and chairs: greys that stand out from the walls in either theme. */
    QColor Tone(float t) const { return Shade(DarkTheme() ? t : 0.12f + t * 1.6f); }
    QColor Muted() const      { return Shade(0.5f); }
    QColor WoodTop() const    { return Mix(Shade(0.32f), kBrown, 0.55f); }
    QColor WoodLow() const    { return WoodTop().darker(150); }
    QColor WoodDark() const   { return WoodTop().darker(190); }
    QColor FloorTop() const   { return Mix(Shade(0.14f), kBrown, 0.18f); }
    QColor FloorLow() const   { return Mix(Shade(0.06f), kBrown, 0.12f); }

    /* ---- Small drawing helpers. ---- */
    static void Box(QPainter& p, const QRectF& r, float radius, const QBrush& fill)
    {
        p.setPen(Qt::NoPen);
        p.setBrush(fill);
        p.drawRoundedRect(r, radius, radius);
    }
    static void Oval(QPainter& p, QPointF c, float rx, float ry, const QBrush& fill)
    {
        p.setPen(Qt::NoPen);
        p.setBrush(fill);
        p.drawEllipse(c, rx, ry);
    }
    static void Stroke(QPainter& p, QPointF a, QPointF b, const QColor& colour, float width)
    {
        p.setPen(QPen(colour, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawLine(a, b);
    }
    static void Curve(QPainter& p, QPointF a, QPointF control, QPointF b, const QColor& colour, float width)
    {
        QPainterPath path;
        path.moveTo(a);
        path.quadTo(control, b);
        p.setPen(QPen(colour, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
    }
    /* Soft light falling on whatever is under it. */
    static void Pool(QPainter& p, QPointF c, float r, const QColor& colour)
    {
        QRadialGradient g(c, r);
        g.setColorAt(0.0, colour);
        g.setColorAt(1.0, Alpha(colour, 0.0f));
        p.fillRect(QRectF(c.x() - r, c.y() - r, 2 * r, 2 * r), g);
    }
    /* A lit LED: a halo and a bright dot or bar. */
    static void Led(QPainter& p, const QRectF& r, const QColor& colour, float halo)
    {
        Pool(p, r.center(), halo, Alpha(colour, 0.45f));
        Box(p, r, (float)std::min(r.width(), r.height()) * 0.5f, colour);
    }
    static void Quad(QPainter& p, QPointF a, QPointF b, QPointF c, QPointF d, const QBrush& fill)
    {
        QPainterPath path;
        path.moveTo(a);
        path.lineTo(b);
        path.lineTo(c);
        path.lineTo(d);
        path.closeSubpath();
        p.fillPath(path, fill);
    }

    /* Text stays about the size of the rest of the dialog, whatever size the picture is drawn at. */
    QFont LabelFont(float scale = 1.0f, int weight = QFont::Normal) const
    {
        QFont f = font();
        const float px = std::clamp(QFontInfo(font()).pixelSize() / std::max(0.1f, scale_), 13.0f, 16.0f) * scale;
        f.setPixelSize(std::max(1, (int)std::lround(px)));
        f.setWeight((QFont::Weight)weight);
        return f;
    }
    void Label(QPainter& p, const QString& text, QPointF at, Qt::Alignment align, const QColor& colour,
               float scale = 1.0f, int weight = QFont::Normal) const
    {
        const QFont f = LabelFont(scale, weight);
        p.setFont(f);
        const float w = (float)QFontMetricsF(f).horizontalAdvance(text);
        float x = (float)at.x();
        if(align & Qt::AlignHCenter)
        {
            x -= w * 0.5f;
        }
        else if(align & Qt::AlignRight)
        {
            x -= w;
        }
        p.setPen(colour);
        p.drawText(QPointF(x, at.y()), text);
    }
    /* A short label on a rounded tag, readable over anything. */
    void Pill(QPainter& p, QPointF c, const QString& text) const
    {
        const QFont f = LabelFont(1.0f, QFont::DemiBold);
        p.setFont(f);
        const QFontMetricsF fm(f);
        const float w = (float)fm.horizontalAdvance(text) + 18.0f;
        const float h = (float)fm.height() + 6.0f;
        const QRectF box(c.x() - w * 0.5f, c.y() - h * 0.5f, w, h);
        p.setPen(QPen(Alpha(Accent(), 0.75f), 1.0));
        p.setBrush(Alpha(Paper(), 0.92f));
        p.drawRoundedRect(box, h * 0.5f, h * 0.5f);
        p.setPen(Ink());
        p.drawText(box, Qt::AlignCenter, text);
    }
    /* A wall cut through: a band with light hatching. */
    void Hatch(QPainter& p, const QRectF& band) const
    {
        p.fillRect(band, Shade(0.13f));
        p.save();
        p.setClipRect(band, Qt::IntersectClip);
        p.setPen(QPen(Alpha(Ink(), 0.08f), 1.0));
        for(float i = (float)-band.height(); i < band.width() + band.height(); i += 7.0f)
        {
            p.drawLine(QPointF(band.left() + i, band.bottom()), QPointF(band.left() + i + band.height(), band.top()));
        }
        p.restore();
    }
    /* A tape measure from a towards b, drawn up to grow, with its reading on a tag. */
    void Measure(QPainter& p, QPointF a, QPointF b, float grow, const QString& label, float mm, QPointF offset) const
    {
        const QPointF end = Along(a, b, grow);
        const float dx = (float)(b.x() - a.x());
        const float dy = (float)(b.y() - a.y());
        const float len = std::max(1.0f, (float)std::hypot(dx, dy));
        const QPointF across(-dy / len, dx / len);
        Stroke(p, a, end, Alpha(Accent(), 0.25f), 5.0f);
        Stroke(p, a, end, Accent(), 1.6f);
        p.setPen(QPen(Alpha(Accent(), 0.7f), 1.0));
        const int ticks = (int)(len * grow / 8.0f);
        for(int i = 1; i <= ticks; i++)
        {
            const QPointF q = Along(a, b, i * 8.0f / len);
            const float k = (i % 5) ? 2.5f : 5.5f;
            p.drawLine(q - across * k, q + across * k);
        }
        auto anchor = [&](QPointF q) {
            Oval(p, q, 7, 7, Alpha(Accent(), 0.25f));
            Oval(p, q, 3, 3, Accent());
        };
        anchor(a);
        if(grow > 0.995f)
        {
            anchor(end);
        }
        else
        {
            Pool(p, end, 9, Alpha(Accent(), 0.8f));
            Oval(p, end, 2.4f, 2.4f, QColor(Qt::white));
        }
        if(!label.isEmpty() && grow > 0.05f)
        {
            Pill(p, Along(a, b, 0.5f) + offset, label + QStringLiteral("  ") + SetupWizardLengthText(mm * grow));
        }
    }
    void Vignette(QPainter& p) const
    {
        if(!DarkTheme())
        {
            return;
        }
        QRadialGradient g(QPointF(kW * 0.5f, kScene * 0.5f), kScene * 0.95f);
        g.setColorAt(0.37, QColor(0, 0, 0, 0));
        g.setColorAt(1.0, QColor(0, 0, 0, 128));
        p.fillRect(QRectF(0, 0, kW, kScene), g);
    }
    /* On the picture, over the floor at the bottom: the step's number and what to do, in a card
       that stands out from the scene. Centred and only as wide as its text, so the tapes and their
       ends (on the floor or out at the sides) stay in view. */
    void Banner(QPainter& p, const Footing& foot) const
    {
        if(foot.caption.isEmpty())
        {
            return;
        }
        const QFont f = LabelFont(1.12f, QFont::DemiBold);
        const QFontMetricsF fm(f);
        const float badge = (float)fm.height() + 4.0f;
        const float pad = 9.0f;
        const float max_text = kW - 90.0f - badge - pad * 3.0f;
        const QRectF text = fm.boundingRect(QRectF(0, 0, max_text, 400), Qt::TextWordWrap | Qt::AlignLeft, foot.caption);
        const float h = std::max(badge, (float)text.height()) + 10.0f;
        const float w = badge + pad * 3.0f + (float)text.width() + 2.0f;
        const QRectF box(kW * 0.5f - w * 0.5f, kScene - 7.0f - h, w, h);
        p.setPen(QPen(Alpha(Accent(), 0.85f), 1.3));
        p.setBrush(Alpha(Paper(), 0.94f));
        p.drawRoundedRect(box, 9, 9);
        const QPointF c(box.left() + pad + badge * 0.5f, box.center().y());
        Oval(p, c, badge * 0.5f, badge * 0.5f, Accent());
        QFont number = f;
        number.setWeight(QFont::Bold);
        p.setFont(number);
        p.setPen(palette().color(QPalette::HighlightedText));
        p.drawText(QRectF(c.x() - badge * 0.5f, c.y() - badge * 0.5f, badge, badge), Qt::AlignCenter,
                   QString::number(foot.phase + 1));
        p.setFont(f);
        p.setPen(Ink());
        p.drawText(QRectF(box.left() + pad * 2.0f + badge, box.top(), (float)text.width() + 2.0f, h),
                   Qt::AlignLeft | Qt::AlignVCenter | Qt::TextWordWrap, foot.caption);
    }
    /* Under the picture: one dot per step, the current one long. */
    void Footer(QPainter& p, const Footing& foot) const
    {
        float x = kW * 0.5f - (18.0f + (foot.phases - 1) * 13.0f) * 0.5f;
        for(int i = 0; i < foot.phases; i++)
        {
            const float w = i == foot.phase ? 18.0f : 7.0f;
            Box(p, QRectF(x, kScene + 10, w, 7), 3.5f, i == foot.phase ? Accent() : Shade(0.3f));
            x += w + 6.0f;
        }
    }
    /* A card drawn over the scene for a view from above. */
    void Card(QPainter& p, const QRectF& r) const
    {
        p.setPen(QPen(Shade(0.25f), 1.0));
        p.setBrush(Alpha(Shade(0.02f), 0.96f));
        p.drawRoundedRect(r, 10, 10);
    }

    /* Which phase is showing, how far its tape has drawn (0..1) and seconds into it. */
    static int Phase(float seconds, int phases, float* grow, float* local)
    {
        *local = std::fmod(seconds, kPhaseS);
        *grow = Ease(*local / kGrowS);
        return (int)(seconds / kPhaseS) % phases;
    }

    /* ---- Furniture and people. ---- */
    /* A side view: a side wall on the left, the room's wall behind, the floor. */
    void SideScene(QPainter& p) const
    {
        p.fillRect(QRectF(0, 0, kW, kScene), Shade(0.03f));
        p.fillRect(QRectF(70, 0, kW - 70, kFloor), Lin(QPointF(0, 0), QPointF(0, kFloor), Shade(0.05f), Shade(0.08f)));
        p.fillRect(QRectF(40, kFloor, kW - 40, kScene - kFloor),
                   Lin(QPointF(0, kFloor), QPointF(0, kScene), FloorTop(), FloorLow()));
        Hatch(p, QRectF(40, 0, 30, kFloor));
    }
    void DeskFront(QPainter& p, float x0, float x1, float top, float thick = 7.0f) const
    {
        Oval(p, QPointF((x0 + x1) * 0.5f, kFloor + 2), (x1 - x0) * 0.55f, 5, kShadow);
        p.fillRect(QRectF(x0 + 10, top + thick - 1, 6, kFloor - top - thick + 1), WoodDark());
        p.fillRect(QRectF(x1 - 16, top + thick - 1, 6, kFloor - top - thick + 1), WoodDark());
        Box(p, QRectF(x0, top, x1 - x0, thick), 2, Lin(QPointF(0, top), QPointF(0, top + thick), WoodTop(), WoodLow()));
    }
    /* A set of drawers under a desk. */
    void Pedestal(QPainter& p, float x0, float x1, float top) const
    {
        const float h = kFloor - top - 2;
        Box(p, QRectF(x0, top, x1 - x0, h), 2, Lin(QPointF(x0, 0), QPointF(x1, 0), WoodLow(), WoodDark()));
        p.setPen(QPen(kShadow, 1.0));
        for(int i = 1; i < 3; i++)
        {
            p.drawLine(QPointF(x0 + 2, top + i * h / 3), QPointF(x1 - 2, top + i * h / 3));
        }
        for(int i = 0; i < 3; i++)
        {
            Box(p, QRectF((x0 + x1) * 0.5f - 8, top + i * h / 3 + h / 6 - 1.5f, 16, 3), 1.5f, WoodTop().lighter(115));
        }
    }
    void Plant(QPainter& p, float x, float base, float size) const
    {
        p.save();
        p.translate(x, base);
        p.scale(size, size);
        Oval(p, QPointF(0, 1), 18, 3, kShadow);
        const float angles[] = {-0.95f, -0.6f, -0.3f, 0.0f, 0.3f, 0.6f, 0.95f};
        const QColor leaves[] = {QColor(44, 84, 51), QColor(58, 109, 66), QColor(47, 92, 55), QColor(65, 120, 74)};
        for(int i = 0; i < 7; i++)
        {
            p.save();
            p.translate(0, -28);
            p.rotate(angles[i] * 180.0f / kPi);
            Oval(p, QPointF(0, -22 - (i % 2) * 6), 6.5f, 20, leaves[i == 3 ? 3 : i % 3]);
            p.restore();
        }
        Box(p, QRectF(-13, -28, 26, 28), 3, Lin(QPointF(-13, 0), QPointF(13, 0), Tone(0.3f), Tone(0.18f)));
        p.restore();
    }
    /* A bookshelf with a little light under each shelf. */
    void Shelf(QPainter& p, float x0, float x1, float top, float hue) const
    {
        Oval(p, QPointF((x0 + x1) * 0.5f, kFloor + 1), (x1 - x0) * 0.6f, 4, kShadow);
        Box(p, QRectF(x0, top, x1 - x0, kFloor - top), 2, WoodDark());
        const float h = (kFloor - top) / 4.0f;
        const QColor books[] = {QColor(91, 74, 107), QColor(63, 93, 116), QColor(107, 74, 63),
                                QColor(77, 107, 74), QColor(107, 99, 64), QColor(74, 79, 107)};
        for(int i = 0; i < 4; i++)
        {
            const float y = top + i * h;
            p.fillRect(QRectF(x0 + 4, y + 4, x1 - x0 - 8, h - 7), WoodDark().darker(170));
            Pool(p, QPointF((x0 + x1) * 0.5f, y + 6), (x1 - x0) * 0.5f, Hue(hue + i * 40, 0.55f, 0.14f));
            p.fillRect(QRectF(x0 + 5, y + 4, x1 - x0 - 10, 1.2), Hue(hue + i * 40, 0.6f, 0.7f));
            float bx = x0 + 7;
            for(int k = 0; bx < x1 - 14 && k < 9; k++)
            {
                if(i == 1 && k == 4)
                {
                    Oval(p, QPointF(bx + 7, y + h - 10), 6, 6, Tone(0.3f));
                    bx += 18;
                    continue;
                }
                const float bw = 4.0f + (float)((i * 7 + k * 3) % 4);
                const float bh = h - 14.0f - (float)((i + k) % 3) * 4.0f;
                p.fillRect(QRectF(bx, y + h - 3 - bh, bw, bh), books[(i * 3 + k) % 6]);
                bx += bw + 1;
            }
        }
    }
    /* A monitor from the front: a bezel and a desktop picture. */
    void MonitorFront(QPainter& p, const QRectF& r, float seconds) const
    {
        p.setPen(QPen(Plastic(0.55f), 1.0));
        p.setBrush(Plastic(0.0f));
        p.drawRoundedRect(r.adjusted(-5, -5, 5, 6), 4, 4);
        QLinearGradient lit(r.topLeft(), r.bottomRight());
        lit.setColorAt(0.0, Hue(210 + std::sin(seconds * 0.3f) * 20, 0.55f));
        lit.setColorAt(0.55, Hue(240, 0.35f));
        lit.setColorAt(1.0, Hue(280 + std::sin(seconds * 0.4f) * 30, 0.3f));
        p.fillRect(r, lit);
        const float w = (float)r.width();
        const float h = (float)r.height();
        Box(p, QRectF(r.x() + w * 0.08f, r.y() + h * 0.12f, w * 0.38f, h * 0.5f), 2, QColor(255, 255, 255, 36));
        Box(p, QRectF(r.x() + w * 0.52f, r.y() + h * 0.3f, w * 0.4f, h * 0.55f), 2, QColor(255, 255, 255, 20));
        p.fillRect(QRectF(r.x(), r.bottom() - h * 0.08f, w, h * 0.08f), kShadow);
        QPainterPath sheen;
        sheen.moveTo(r.topLeft());
        sheen.lineTo(r.x() + w * 0.45f, r.y());
        sheen.lineTo(r.x() + w * 0.2f, r.bottom());
        sheen.lineTo(r.bottomLeft());
        sheen.closeSubpath();
        p.fillPath(sheen, QColor(255, 255, 255, 15));
    }
    /* On a desk seen from the front: the monitor stand, keyboard, mouse and a mug of coffee. */
    void DeskKit(QPainter& p, float cx, float top, float seconds) const
    {
        p.fillRect(QRectF(cx - 6, top - 16, 12, 16), Plastic(0.15f));
        Box(p, QRectF(cx - 34, top - 4, 68, 4), 2, Plastic(0.15f));
        Box(p, QRectF(cx - 58, top - 5, 92, 5), 2, Plastic(0.08f));
        for(int i = 0; i < 14; i++)
        {
            p.fillRect(QRectF(cx - 55 + i * 6.3f, top - 4.5f, 4.4f, 1.6f), Plastic(0.33f));
        }
        Oval(p, QPointF(cx + 52, top - 2.5f), 8, 3.5f,
             Lin(QPointF(0, top - 6), QPointF(0, top), Plastic(0.47f), Plastic(0.15f)));
        Box(p, QRectF(cx + 78, top - 17, 13, 17), 2, Lin(QPointF(cx + 78, 0), QPointF(cx + 91, 0), Tone(0.42f), Tone(0.27f)));
        p.setPen(QPen(Tone(0.35f), 2.2));
        p.setBrush(Qt::NoBrush);
        p.drawArc(QRectF(cx + 87.5f, top - 13.5f, 9, 9), -80 * 16, 160 * 16);
        const float steam = std::fmod(seconds * 0.8f, 3.0f);
        for(int i = 0; i < 2; i++)
        {
            const float k = std::fmod(steam + i * 1.5f, 3.0f) / 3.0f;
            Curve(p, QPointF(cx + 83 + i * 4, top - 19 - k * 16), QPointF(cx + 80 + i * 4, top - 25 - k * 16),
                  QPointF(cx + 84 + i * 4, top - 31 - k * 16), Alpha(Ink(), 0.18f * (1.0f - k)), 1.2f);
        }
    }
    void Speaker(QPainter& p, float x, float top, float w = 16.0f, float h = 26.0f) const
    {
        Box(p, QRectF(x, top - h, w, h), 3, Lin(QPointF(x, 0), QPointF(x + w, 0), Plastic(0.25f), Plastic(0.1f)));
        Oval(p, QPointF(x + w * 0.5f, top - h * 0.65f), w * 0.28f, w * 0.28f, Plastic(0.0f));
        Oval(p, QPointF(x + w * 0.5f, top - h * 0.27f), w * 0.19f, w * 0.19f, Plastic(0.0f));
    }
    /* You from behind, lit by the screen. */
    void PersonBack(QPainter& p, float cx, float base, float size) const
    {
        p.save();
        p.translate(cx, base);
        p.scale(size, size);
        QPainterPath shoulders;
        shoulders.moveTo(-82, 10);
        shoulders.cubicTo(-78, -58, 78, -58, 82, 10);
        shoulders.closeSubpath();
        p.fillPath(shoulders, Lin(QPointF(0, -58), QPointF(0, 10), Tone(0.2f), Tone(0.06f)));
        p.fillRect(QRectF(-10, -78, 20, 26), Tone(0.12f));
        QRadialGradient head(QPointF(0, -108), 32);
        head.setColorAt(0.0, Tone(0.25f));
        head.setColorAt(1.0, Tone(0.1f));
        Oval(p, QPointF(0, -92), 24, 27, head);
        p.setPen(QPen(Alpha(kScreenLight, 0.4f), 1.6));
        p.setBrush(Qt::NoBrush);
        p.drawArc(QRectF(-24, -119, 48, 54), (int)(21.6f * 16), (int)(136.8f * 16));
        QPainterPath rim;
        rim.moveTo(-60, -36);
        rim.cubicTo(-30, -50, 30, -50, 60, -36);
        p.drawPath(rim);
        p.restore();
    }
    /* You from above, small, for the views from above. */
    void TopYou(QPainter& p, QPointF at, float size) const
    {
        p.save();
        p.translate(at);
        p.scale(size, size);
        Box(p, QRectF(-16, 6, 32, 30), 7, Tone(0.12f));
        Box(p, QRectF(-24, 2, 48, 14), 7, Tone(0.22f));
        Oval(p, QPointF(0, 6), 10, 10, Tone(0.28f));
        Oval(p, QPointF(0, -6), 2.5f, 2.5f, Tone(0.28f));
        p.restore();
    }

    /* A point in the room seen from behind your chair. x: left wall 0 .. right wall 1, y: floor 0 ..
       ceiling 1, z: front wall 0 .. towards you 1. */
    static QPointF Room(float x, float y, float z)
    {
        const float left = 225.0f + (30.0f - 225.0f) * z;
        const float right = 415.0f + (610.0f - 415.0f) * z;
        const float top = 70.0f + (8.0f - 70.0f) * z;
        const float bottom = 225.0f + (352.0f - 225.0f) * z;
        return QPointF(left + (right - left) * x, bottom + (top - bottom) * y);
    }

    /* ---- The scenes. ---- */
    /* The room from behind your chair: you at your desk, looking at the front wall. */
    Footing DrawRoom(QPainter& p, float seconds) const
    {
        float grow = 0.0f;
        float local = 0.0f;
        const int phase = Phase(seconds, 3, &grow, &local);
        const float hue = seconds * 20.0f;
        p.fillRect(QRectF(0, 0, kW, kScene), Shade(0.02f));
        Quad(p, Room(0, 0, 0), Room(1, 0, 0), Room(1, 0, 1), Room(0, 0, 1),
             Lin(QPointF(0, 225), QPointF(0, 352), FloorLow(), FloorTop()));
        p.setPen(QPen(Alpha(Ink(), 0.045f), 1.0));
        for(int i = 1; i < 12; i++)
        {
            p.drawLine(Room(i / 12.0f, 0, 0), Room(i / 12.0f, 0, 1));
        }
        Quad(p, Room(0, 1, 0), Room(0, 0, 0), Room(0, 0, 1), Room(0, 1, 1), Shade(0.07f));
        Quad(p, Room(1, 1, 0), Room(1, 0, 0), Room(1, 0, 1), Room(1, 1, 1), Shade(0.07f));
        Quad(p, Room(0, 1, 0), Room(1, 1, 0), Room(1, 1, 1), Room(0, 1, 1), Shade(0.04f));
        const QRectF front(Room(0, 1, 0), Room(1, 0, 0));
        p.fillRect(front, Lin(front.topLeft(), front.bottomLeft(), Mix(Paper(), Accent(), 0.16f), Mix(Paper(), Accent(), 0.26f)));
        Pool(p, QPointF(320, 205), 150, Hue(hue, 0.55f, 0.3f));
        Pool(p, QPointF(320, 160), 110, Alpha(kScreenLight, 0.22f));
        Pool(p, QPointF(320, 280), 120, Hue(hue, 0.5f, 0.12f));
        p.setPen(QPen(Alpha(Ink(), 0.22f), 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawRect(front);
        p.drawLine(Room(0, 1, 0), Room(0, 1, 1));
        p.drawLine(Room(1, 1, 0), Room(1, 1, 1));
        p.drawLine(Room(0, 0, 0), Room(0, 0, 1));
        p.drawLine(Room(1, 0, 0), Room(1, 0, 1));
        Label(p, tr("front wall"), QPointF(320, 92), Qt::AlignHCenter, Ink(), 1.05f, QFont::DemiBold);
        Label(p, tr("you face it"), QPointF(320, 109), Qt::AlignHCenter, Accent(), 0.92f);
        Label(p, tr("left wall"), QPointF(95, 150), Qt::AlignHCenter, Muted());
        Label(p, tr("right wall"), QPointF(545, 150), Qt::AlignHCenter, Muted());
        Label(p, tr("back wall: behind you"), QPointF(320, 30), Qt::AlignHCenter, Shade(0.4f));

        /* A computer desk, not a TV across the room: the desk sits a little out from the front wall
           and you sit right up to it, the monitor just above your head. */
        const float desk_top = 230.0f;
        const float desk_floor = Room(0, 0, 0.38f).y();
        Oval(p, QPointF(320, desk_floor + 2), 140, 6, kShadow);
        p.fillRect(QRectF(204, desk_top + 6, 7, desk_floor - desk_top - 6), WoodDark());
        p.fillRect(QRectF(429, desk_top + 6, 7, desk_floor - desk_top - 6), WoodDark());
        Box(p, QRectF(194, desk_top, 252, 8), 2, Lin(QPointF(0, desk_top), QPointF(0, desk_top + 8), WoodTop(), WoodLow()));
        for(int i = 0; i < 40; i++)
        {
            Led(p, QRectF(198 + i * 6.1f, desk_top + 8.5f, 3.0f, 1.8f), Hue(hue + i * 6), 6);
        }
        Speaker(p, 214, desk_top, 18, 30);
        Speaker(p, 408, desk_top, 18, 30);
        MonitorFront(p, QRectF(262, 152, 116, 58), seconds);
        DeskKit(p, 320, desk_top, seconds);

        /* The measuring lines go behind you, so you stay in front of them. */
        Footing foot;
        switch(phase)
        {
        case 0:
            Measure(p, Room(0, 0, 0.62f), Room(1, 0, 0.62f), grow, tr("width"), 3600, QPointF(150, -16));
            foot = {phase, 3, tr("Width (X): left wall to right wall, across the room")};
            break;
        case 1:
            Measure(p, Room(1, 0, 0), Room(1, 0, 1), grow, tr("depth"), 4000, QPointF(46, -6));
            foot = {phase, 3, tr("Depth (Z): front wall to the wall behind you")};
            break;
        default:
            Measure(p, Room(1, 0, 0), Room(1, 1, 0), grow, tr("height"), 2400, QPointF(52, 0));
            foot = {phase, 3, tr("Height (Y): floor to ceiling")};
            break;
        }
        PersonBack(p, 320, 352, 1.0f);
        return foot;
    }

    /* From the side: the front wall on the left, you on your chair at the desk facing it. */
    Footing DrawSeat(QPainter& p, float seconds) const
    {
        float grow = 0.0f;
        float local = 0.0f;
        const int phase = Phase(seconds, 3, &grow, &local);
        const float hue = seconds * 25.0f;
        SideScene(p);
        Label(p, tr("front wall"), QPointF(80, 24), Qt::AlignLeft, Muted());
        Hatch(p, QRectF(610, 0, 30, kFloor));
        Label(p, tr("back wall"), QPointF(602, 24), Qt::AlignRight, Muted());
        const float top = 198.0f;
        QPainterPath beam;
        beam.moveTo(150, 128);
        beam.lineTo(330, 92);
        beam.lineTo(330, 200);
        beam.lineTo(150, 190);
        beam.closeSubpath();
        p.fillPath(beam, Alpha(kScreenLight, 0.09f));
        Pool(p, QPointF(170, 320), 120, Hue(hue, 0.55f, 0.18f));
        Pool(p, QPointF(110, 240), 90, Hue(hue + 60, 0.55f, 0.15f));
        Shelf(p, 520, 600, 140, hue);
        Plant(p, 468, kFloor, 1.0f);
        DeskFront(p, 70, 262, top, 5);
        Pedestal(p, 84, 138, top + 5);
        for(int i = 0; i < 34; i++)
        {
            Led(p, QRectF(74 + i * 5.4f, top + 5, 2.6f, 1.4f), Hue(hue + i * 7), 6);
        }
        /* Speaker, monitor (side on, its picture facing you), keyboard and mouse. */
        Box(p, QRectF(78, top - 38, 22, 38), 3, Lin(QPointF(78, 0), QPointF(100, 0), Plastic(0.25f), Plastic(0.1f)));
        Oval(p, QPointF(89, top - 25), 6, 6, Plastic(0.0f));
        Oval(p, QPointF(89, top - 10), 4, 4, Plastic(0.0f));
        Box(p, QRectF(132, 124, 9, 64), 3, Plastic(0.0f));
        Led(p, QRectF(141, 128, 2.5f, 56), Hue(220, 0.55f), 14);
        p.fillRect(QRectF(130, 186, 6, 12), Plastic(0.2f));
        Box(p, QRectF(118, top - 3, 32, 3), 1.5f, Plastic(0.2f));
        Box(p, QRectF(196, top - 4, 40, 4), 1.5f, Plastic(0.08f));
        p.fillRect(QRectF(198, top - 1, 36, 1), Hue(hue + 120, 0.55f, 0.8f));
        Oval(p, QPointF(248, top - 2.5f), 7, 3, Plastic(0.12f));

        /* The chair and you, sitting up to the desk. */
        p.save();
        p.translate(-62, 0);
        Oval(p, QPointF(430, 322), 50, 5, kShadow);
        Box(p, QRectF(440, 120, 14, 128), 5, Tone(0.14f));
        Box(p, QRectF(378, 244, 90, 13), 5, Lin(QPointF(0, 244), QPointF(0, 257), Tone(0.18f), Tone(0.09f)));
        /* Gas lift and a star base seen from the side (three of its legs show), in light metal so
           they stand out on the dark floor. */
        Box(p, QRectF(420, 257, 9, 50), 2, Lin(QPointF(420, 0), QPointF(429, 0), Tone(0.42f), Tone(0.22f)));
        const QPointF hub(424.5f, 306);
        const QPointF feet[] = {QPointF(390, 315), QPointF(459, 315), QPointF(424.5f, 318)};
        for(const QPointF& foot : feet)
        {
            Stroke(p, hub, foot, Tone(0.32f), 4);
        }
        Oval(p, hub, 7, 4, Tone(0.38f));
        for(const QPointF& foot : feet)
        {
            Oval(p, foot + QPointF(0, 3), 3.5f, 3.5f, Tone(0.26f));
        }
        Stroke(p, QPointF(408, 236), QPointF(336, 238), Tone(0.18f), 20);   /* thigh */
        Stroke(p, QPointF(336, 238), QPointF(330, 316), Tone(0.15f), 15);   /* shin */
        Stroke(p, QPointF(330, 318), QPointF(308, 320), Tone(0.1f), 10);    /* foot */
        QPainterPath body;
        body.moveTo(392, 160);
        body.cubicTo(420, 170, 424, 220, 412, 244);
        body.lineTo(380, 244);
        body.cubicTo(372, 210, 372, 176, 392, 160);
        p.fillPath(body, Lin(QPointF(370, 0), QPointF(425, 0), Tone(0.25f), Tone(0.13f)));
        Stroke(p, QPointF(396, 178), QPointF(380, 212), Tone(0.21f), 11);   /* upper arm */
        Stroke(p, QPointF(380, 212), QPointF(306, 194), Tone(0.21f), 9);    /* forearm, on the desk */
        QRadialGradient head(QPointF(380, 118), 30);
        head.setColorAt(0.0, Tone(0.33f));
        head.setColorAt(1.0, Tone(0.11f));
        Oval(p, QPointF(388, 128), 22, 24, head);
        p.fillRect(QRectF(382, 147, 14, 14), Tone(0.14f));
        p.setPen(QPen(Alpha(kScreenLight, 0.45f), 1.6));
        p.setBrush(Qt::NoBrush);
        p.drawArc(QRectF(366, 104, 44, 48), -108 * 16, -153 * 16);
        p.setPen(QPen(Plastic(0.1f), 4.0, Qt::SolidLine, Qt::RoundCap));
        p.drawArc(QRectF(363, 101, 50, 50), -189 * 16, -162 * 16);   /* headphones */
        Box(p, QRectF(398, 118, 9, 18), 4, Plastic(0.12f));
        p.fillRect(QRectF(404, 122, 1.5, 10), Hue(hue + 200));
        p.restore();

        const QPointF eyes(307, 124);
        Oval(p, eyes, 8, 8, Alpha(Accent(), 0.3f));
        if(phase == 0)
        {
            Measure(p, eyes, QPointF(70, 124), grow, tr("to the front wall"), 900, QPointF(0, -22));
            return {phase, 3, tr("Between your eyes, straight ahead to the front wall")};
        }
        if(phase == 1)
        {
            Measure(p, eyes, QPointF(307, kFloor), grow, tr("to the floor"), 1150, QPointF(66, 0));
            return {phase, 3, tr("Between your eyes, down to the floor")};
        }
        const float fade = Ease(local / 0.6f);
        p.setOpacity(fade);
        TopCard(p, true);
        p.setOpacity(1.0);
        if(fade > 0.9f)
        {
            Measure(p, QPointF(310, 200), QPointF(132, 200), Ease((local - 0.6f) / 2.0f), tr("to the side wall"), 1500,
                    QPointF(0, -18));
        }
        return {phase, 3, tr("Seen from above: sideways to the nearer side wall")};
    }

    /* Facing the front wall, the same room for the screens and the devices: side wall on the
       left, the desk with its LED strip along the front edge, the monitor in the middle, a speaker,
       a plant and the shelf on the right. lit = false keeps the strip and shelf dark (Identify
       lights just one device). Returns the monitor's lit area. */
    static constexpr float kDeskTop = 174.0f;
    QRectF FrontRoom(QPainter& p, float seconds, bool lit) const
    {
        const float hue = seconds * 20.0f;
        const float top = kDeskTop;
        const QRectF picture(226, 86, 128, 72);
        SideScene(p);
        Label(p, tr("side wall"), QPointF(80, 24), Qt::AlignLeft, Muted());
        Pool(p, picture.center(), 120, Alpha(kScreenLight, 0.16f));
        if(lit)
        {
            Pool(p, QPointF(270, top + 10), 150, Hue(hue, 0.55f, 0.16f));
        }
        Shelf(p, 530, 612, 120, lit ? hue : 0.0f);
        Plant(p, 488, kFloor, 1.0f);
        DeskFront(p, 100, 440, top);
        Pedestal(p, 372, 428, top + 7);
        for(int i = 0; i < 60; i++)
        {
            const QRectF led(104 + i * 5.55f, top + 7, 2.6f, 1.4f);
            if(lit)
            {
                Led(p, led, Hue(hue + i * 6), 6);
            }
            else
            {
                p.fillRect(led, Plastic(0.3f));
            }
        }
        DeskKit(p, (float)picture.center().x(), top, seconds);
        Speaker(p, 412, top);
        MonitorFront(p, picture, seconds);
        return picture;
    }

    /* Facing the front wall: a side wall on the left, the screen on the desk. */
    Footing DrawScreens(QPainter& p, float seconds) const
    {
        float grow = 0.0f;
        float local = 0.0f;
        const int phase = Phase(seconds, 5, &grow, &local);
        const QRectF picture = FrontRoom(p, seconds, true);
        const float cx = (float)picture.center().x();
        const float cy = (float)picture.center().y();
        const QPointF middle(cx, cy);
        if(phase < 2)
        {
            Oval(p, middle, 8, 8, Alpha(Accent(), 0.35f));
        }
        switch(phase)
        {
        case 0:
            Measure(p, middle, QPointF(70, cy), grow, tr("to the wall"), 1100, QPointF(-20, -20));
            return {phase, 5, tr("From the middle of the screen (not its edge) to the nearer side wall")};
        case 1:
            Measure(p, middle, QPointF(cx, kFloor), grow, tr("up from the floor"), 1100, QPointF(86, 0));
            return {phase, 5, tr("From the middle of the screen (not its bottom) down to the floor")};
        case 2:
            Measure(p, QPointF(picture.left(), picture.top() - 20), QPointF(picture.right(), picture.top() - 20), grow,
                    tr("width"), 597, QPointF(0, -16));
            Measure(p, QPointF(picture.right() + 24, picture.top()), QPointF(picture.right() + 24, picture.bottom()),
                    grow, tr("height"), 336, QPointF(56, 0));
            return {phase, 5, tr("Width and height of the lit area, not the frame")};
        default:
            break;
        }
        /* From above: first the distance to the front wall, then how far the screen is turned. */
        p.setOpacity(Ease(local / 0.6f));
        TopCard(p, false, false);
        const QPointF c(320, 100);
        if(phase == 3)
        {
            Box(p, QRectF(c.x() - 60, c.y() - 4, 120, 8), 3, Plastic(0.0f));
            Led(p, QRectF(c.x() - 55, c.y() + 4, 110, 2.5f), Hue(220), 14);
            Oval(p, c, 6, 6, Alpha(Accent(), 0.5f));
            Label(p, tr("screen"), c + QPointF(-70, 5), Qt::AlignRight, Ink(), 0.85f);
            p.setOpacity(1.0);
            Measure(p, c, QPointF(c.x(), kTopWall), grow, tr("to the front wall"), 300, QPointF(100, 0));
            return {phase, 5, tr("From above: the middle of the screen to the front wall")};
        }
        /* An angled screen: measure each end to the front wall; the turn follows from the two
           (the nearer end is the way it turns). Same scale as the step before: 48 px = 300 mm. */
        const float turn = 22.0f;
        const float rad = turn * kPi / 180.0f;
        const float half = 60.0f;
        const float mm_per_px = 300.0f / ((float)c.y() - kTopWall);
        const QPointF right_end = c + QPointF(half * std::cos(rad), -half * std::sin(rad));
        const QPointF left_end = c + QPointF(-half * std::cos(rad), half * std::sin(rad));
        QPen straight(Shade(0.4f), 1.0, Qt::DashLine);
        p.setPen(straight);
        p.drawLine(c - QPointF(80, 0), c + QPointF(80, 0));
        p.save();
        p.translate(c);
        p.rotate(-turn);
        Box(p, QRectF(-half, -4, half * 2.0f, 8), 3, Plastic(0.0f));
        Led(p, QRectF(-55, 4, 110, 2.5f), Hue(220), 14);
        p.restore();
        p.setOpacity(1.0);
        Measure(p, left_end, QPointF(left_end.x(), kTopWall), grow, tr("left end"),
                std::round(((float)left_end.y() - kTopWall) * mm_per_px), QPointF(-70, 0));
        Measure(p, right_end, QPointF(right_end.x(), kTopWall), grow, tr("right end"),
                std::round(((float)right_end.y() - kTopWall) * mm_per_px), QPointF(70, 0));
        const float shown = Ease(std::clamp((local - kGrowS) / 0.8f, 0.0f, 1.0f));
        if(shown > 0.0f)
        {
            p.setOpacity(shown);
            p.setPen(Qt::NoPen);
            p.setBrush(Alpha(Accent(), 0.18f));
            p.drawPie(QRectF(c.x() - 50, c.y() - 50, 100, 100), 0, (int)std::lround(turn * 16.0f));
            Pill(p, QPointF(450, 190), tr("turn %1°").arg(std::lround(turn)));
            p.setOpacity(1.0);
        }
        return {phase, 5, tr("Angled screen? Measure both ends to the front wall: the turn is worked out")};
    }

    /* A PC on the desk, against the side wall; Identify lights just it. */
    Footing DrawDevices(QPainter& p, float seconds) const
    {
        float grow = 0.0f;
        float local = 0.0f;
        const int phase = Phase(seconds, 4, &grow, &local);
        const bool identify = phase == 0;
        const float hue = seconds * 25.0f;
        if(phase == 3)
        {
            DrawDeviceFromAbove(p, grow, local);
            return {phase, 4, tr("Z, from above: the middle of the device to the front wall")};
        }
        FrontRoom(p, seconds, !identify);
        const float top = kDeskTop;

        const QRectF box(112, top - 88, 50, 85);
        const QPointF middle(box.center().x(), top - 44);
        if(identify)
        {
            Pool(p, middle, 130, Hue(hue, 0.55f, 0.3f));
            Pool(p, QPointF(middle.x(), top), 80, Hue(hue + 90, 0.55f, 0.22f));
        }
        Oval(p, QPointF(middle.x(), top), 30, 3, QColor(0, 0, 0, 115));
        p.fillRect(QRectF(box.left() + 5, top - 3, 7, 3), Plastic(0.05f));
        p.fillRect(QRectF(box.right() - 12, top - 3, 7, 3), Plastic(0.05f));
        p.setPen(QPen(Plastic(0.6f), 1.0));
        p.setBrush(Lin(box.topLeft(), box.topRight(), Plastic(0.27f), Plastic(0.05f)));
        p.drawRoundedRect(box, 4, 4);
        p.setPen(QPen(QColor(255, 255, 255, 30), 1.0));
        p.setBrush(QColor(120, 160, 200, 18));
        p.drawRoundedRect(QRectF(box.left() + 4, box.top() + 4, box.width() - 15, box.height() - 8), 3, 3);
        const QPointF fans[] = {QPointF(box.left() + 21, box.top() + 24), QPointF(box.left() + 21, box.top() + 61)};
        for(int f = 0; f < 2; f++)
        {
            const QColor ring = identify ? Hue(hue + f * 120) : Plastic(0.55f);
            if(identify)
            {
                p.setPen(QPen(Alpha(ring, 0.3f), 5.0));
                p.setBrush(Qt::NoBrush);
                p.drawEllipse(fans[f], 13.0, 13.0);
            }
            p.setPen(QPen(ring, 1.6));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(fans[f], 13.0, 13.0);
            for(int b = 0; b < 7; b++)
            {
                const float a = seconds * 2.2f + b * 2.0f * kPi / 7.0f;
                Curve(p, fans[f] + QPointF(std::cos(a) * 3, std::sin(a) * 3),
                      fans[f] + QPointF(std::cos(a + 0.5f) * 8, std::sin(a + 0.5f) * 8),
                      fans[f] + QPointF(std::cos(a + 0.9f) * 11, std::sin(a + 0.9f) * 11), QColor(200, 200, 200, 90), 1.0f);
            }
            Oval(p, fans[f], 3, 3, Plastic(0.25f));
        }
        for(int i = 0; i < 8; i++)
        {
            const QRectF led(box.right() - 7.5f, box.top() + 8.5f + i * (box.height() - 19) / 7.0f, 3, 3);
            if(identify)
            {
                /* Identify: a slow rainbow, first to last. Colours only drift, nothing blinks. */
                Led(p, led, Hue(hue + i * 20), 6);
            }
            else
            {
                Oval(p, led.center(), 1.5f, 1.5f, Plastic(0.33f));
            }
        }
        QPainterPath sheen;
        sheen.moveTo(box.left() + 4, box.top() + 4);
        sheen.lineTo(box.left() + 24, box.top() + 4);
        sheen.lineTo(box.left() + 4, box.top() + 42);
        sheen.closeSubpath();
        p.fillPath(sheen, QColor(255, 255, 255, 15));

        if(identify)
        {
            /* The Identify button is on the device's card in the wizard's list, not on the device. */
            const QRectF row(300, 14, 320, 44);
            Card(p, row);
            Label(p, tr("PC case"), QPointF(row.left() + 12, row.top() + 19), Qt::AlignLeft, Ink(), 0.95f, QFont::DemiBold);
            Label(p, tr("in the wizard's list"), QPointF(row.left() + 12, row.top() + 35), Qt::AlignLeft, Muted(), 0.85f);
            const QRectF button(row.right() - 118, row.top() + 10, 76, 24);
            p.setPen(QPen(Accent(), 1.2));
            p.setBrush(Alpha(Accent(), 0.3f));
            p.drawRoundedRect(button, 4, 4);
            p.setPen(Ink());
            p.setFont(LabelFont(0.9f, QFont::DemiBold));
            p.drawText(button, Qt::AlignCenter, tr("Identify"));
            Label(p, QStringLiteral("+"), QPointF(row.right() - 22, row.top() + 28), Qt::AlignHCenter, Ink(), 1.3f, QFont::DemiBold);
            /* A pointer on the button. */
            const QPointF tip = button.center() + QPointF(8, 6);
            QPainterPath arrow;
            arrow.moveTo(tip);
            arrow.lineTo(tip + QPointF(0, 17));
            arrow.lineTo(tip + QPointF(4.5f, 13));
            arrow.lineTo(tip + QPointF(8, 20));
            arrow.lineTo(tip + QPointF(10.5f, 19));
            arrow.lineTo(tip + QPointF(7, 12));
            arrow.lineTo(tip + QPointF(12.5f, 12));
            arrow.closeSubpath();
            p.setPen(QPen(QColor(0, 0, 0, 200), 1.0));
            p.setBrush(QColor(255, 255, 255));
            p.drawPath(arrow);
            Curve(p, QPointF(row.left() + 20, row.bottom() + 4), QPointF(230, 70), QPointF(middle.x() + 20, box.top() - 6),
                  Alpha(Accent(), 0.7f), 1.4f);
            return {phase, 4, tr("On the next page, press Identify: only that device lights up")};
        }
        Oval(p, middle, 6, 6, Alpha(Accent(), 0.35f));
        if(phase == 1)
        {
            Measure(p, middle, QPointF(70, middle.y()), grow, tr("to the wall"), 340, QPointF(40, -62));
            return {phase, 4, tr("X: from the middle of the device (not its edge) to the nearer side wall")};
        }
        Measure(p, middle, QPointF(middle.x(), kFloor), grow, tr("up from the floor"), 970, QPointF(96, 30));
        return {phase, 4, tr("Y: from the middle of the device (not its bottom) down to the floor")};
    }

    /* Every view from above is the same card: the front wall along the top (and the side wall
       down the left when it is measured to), the desk against the front wall, keyboard, and you
       in the same place. The caller draws what is measured on top. */
    static constexpr float kTopWall = 52.0f;          /* the front wall's inside edge */
    void TopCard(QPainter& p, bool side_wall, bool monitor = true) const
    {
        Card(p, QRectF(110, 30, 420, 260));
        Hatch(p, QRectF(122, 42, 396, 10));
        if(side_wall)
        {
            Hatch(p, QRectF(122, 42, 10, 236));
        }
        Label(p, tr("seen from above: the front wall is at the top"), QPointF(320, 282), Qt::AlignHCenter, Muted());
        Box(p, QRectF(190, 84, 260, 70), 3, Lin(QPointF(0, 84), QPointF(0, 154), WoodTop(), WoodLow()));
        Label(p, tr("desk"), QPointF(440, 148), Qt::AlignRight, Ink(), 0.85f);
        if(monitor)
        {
            Box(p, QRectF(272, 96, 96, 8), 2, Plastic(0.05f));
        }
        Box(p, QRectF(290, 126, 60, 14), 3, Plastic(0.15f));          /* keyboard */
        TopYou(p, QPointF(320, 205), 1.1f);
        Label(p, tr("you"), QPointF(320, 262), Qt::AlignHCenter, Muted());
    }

    /* From above: the desk against the front wall, the PC case on it, and the tape from its middle
       to the front wall. */
    void DrawDeviceFromAbove(QPainter& p, float grow, float local) const
    {
        SideScene(p);
        p.setOpacity(Ease(local / 0.6f));
        TopCard(p, false);
        const QRectF pc(202, 92, 44, 56);
        Box(p, pc, 3, Lin(pc.topLeft(), pc.topRight(), Plastic(0.27f), Plastic(0.05f)));
        Label(p, tr("PC case"), QPointF(pc.center().x(), pc.bottom() + 16), Qt::AlignHCenter, Ink(), 0.85f);
        p.setOpacity(1.0);
        const QPointF middle = pc.center();
        Oval(p, middle, 6, 6, Alpha(Accent(), 0.5f));
        Measure(p, middle, QPointF(middle.x(), kTopWall), grow, tr("to the front wall"), 450, QPointF(90, -10));
    }

    /* You from above, in your chair at the desk, hands on the keyboard and mouse. */
    void TopChair(QPainter& p) const
    {
        const QPointF c(320, 190);
        Oval(p, c + QPointF(0, 4), 46, 34, kShadow);
        for(int i = 0; i < 5; i++)
        {
            const float a = -kPi / 2 + i * 2.0f * kPi / 5.0f + 0.3f;
            const QPointF foot = c + QPointF(std::cos(a) * 38, std::sin(a) * 34);
            Stroke(p, c, foot, Tone(0.05f), 5);
            Oval(p, foot, 4, 4, Tone(0.0f));
        }
        Box(p, QRectF(294, 160, 52, 44), 12, Lin(QPointF(0, 160), QPointF(0, 204), Tone(0.14f), Tone(0.08f)));
        Box(p, QRectF(284, 168, 9, 30), 4, Tone(0.1f));
        Box(p, QRectF(347, 168, 9, 30), 4, Tone(0.1f));
        Box(p, QRectF(301, 130, 15, 48), 7, Tone(0.13f));   /* legs, under the desk */
        Box(p, QRectF(324, 130, 15, 48), 7, Tone(0.13f));
        Box(p, QRectF(288, 200, 64, 14), 7, Lin(QPointF(0, 200), QPointF(0, 214), Tone(0.18f), Tone(0.1f)));
    }
    void TopPerson(QPainter& p) const
    {
        Curve(p, QPointF(296, 182), QPointF(290, 148), QPointF(306, 114), Tone(0.2f), 7);   /* to the keyboard */
        Curve(p, QPointF(344, 182), QPointF(364, 150), QPointF(379, 111), Tone(0.2f), 7);   /* to the mouse */
        Oval(p, QPointF(306, 114), 4, 4, Tone(0.24f));
        Oval(p, QPointF(379, 111), 4, 4, Tone(0.24f));
        Oval(p, QPointF(320, 188), 29, 13, Lin(QPointF(0, 175), QPointF(0, 201), Tone(0.25f), Tone(0.15f)));
        QRadialGradient head(QPointF(316, 179), 14);
        head.setColorAt(0.0, Tone(0.3f));
        head.setColorAt(1.0, Tone(0.15f));
        Oval(p, QPointF(320, 184), 12.5f, 12.5f, head);
        Oval(p, QPointF(320, 171), 2.4f, 2.4f, Tone(0.15f));
    }

    /* From above: the strip is clicked in corner by corner round the back of the desk, then a bend's
       LED steps onto its bend. */
    Footing DrawStrips(QPainter& p, float seconds) const
    {
        const float cycle = std::fmod(seconds, 2.0f * kPhaseS);
        const bool drawing = cycle < kPhaseS;
        const float hue = seconds * 30.0f;
        p.fillRect(QRectF(0, 0, kW, kScene), Shade(0.02f));
        const QRectF floor(70, 40, 500, 305);
        Box(p, floor, 6, Mix(Shade(0.08f), kBrown, 0.15f));
        p.save();
        p.setClipRect(floor, Qt::IntersectClip);
        p.setPen(QPen(Alpha(Ink(), 0.035f), 1.0));
        for(float x = 70; x < 570; x += 24)
        {
            p.drawLine(QPointF(x, 40), QPointF(x, 345));
        }
        p.restore();
        Hatch(p, QRectF(70, 28, 500, 12));
        Label(p, tr("front wall (seen from above)"), QPointF(320, 20), Qt::AlignHCenter, Muted());
        /* A rug under the chair. */
        p.setPen(QPen(Alpha(Ink(), 0.06f), 1.0));
        p.setBrush(QColor(120, 110, 150, 30));
        p.drawRoundedRect(QRectF(236, 170, 168, 150), 10, 10);
        p.setPen(QPen(Alpha(Ink(), 0.04f), 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(244, 178, 152, 134), 7, 7);

        /* The strip so far: up the left side of the desk, along the back, down the right side. */
        const QPointF corners[] = {QPointF(186, 150), QPointF(186, 56), QPointF(454, 56), QPointF(454, 150)};
        const float lengths[] = {94.0f, 268.0f, 94.0f};
        const float total = 456.0f;
        const float grow = drawing ? Ease(cycle / (kPhaseS * 0.85f)) : 1.0f;
        std::vector<QPointF> points{corners[0]};
        float left = grow * total;
        for(int k = 0; k < 3 && left > 0.0f; k++)
        {
            points.push_back(Along(corners[k], corners[k + 1], std::min(1.0f, left / lengths[k])));
            left -= lengths[k];
        }
        struct Lit
        {
            QPointF at;
            float   along;
        };
        std::vector<Lit> leds;
        float along = 0.0f;
        for(size_t k = 0; k + 1 < points.size(); k++)
        {
            const float l = (float)std::hypot(points[k + 1].x() - points[k].x(), points[k + 1].y() - points[k].y());
            for(float d = 0.0f; d < l; d += 9.0f)
            {
                leds.push_back({Along(points[k], points[k + 1], d / l), along + d});
            }
            along += l;
        }
        for(size_t i = 0; i < leds.size(); i += 3)
        {
            const QPointF at = leds[i].at - QPointF(0, leds[i].at.y() < 60 ? 10 : 0);
            Pool(p, at, 32, Hue(hue + leds[i].along * 0.6f, 0.55f, 0.18f));
        }

        p.save();
        p.translate(0, 20);
        TopChair(p);
        p.restore();
        /* The desk and what is on it. */
        Box(p, QRectF(196, 66, 252, 86), 6, QColor(0, 0, 0, 100));
        p.setPen(QPen(QColor(255, 255, 255, 20), 1.0));
        p.setBrush(Lin(QPointF(0, 60), QPointF(0, 150), WoodTop(), WoodLow()));
        p.drawRoundedRect(QRectF(190, 60, 260, 90), 4, 4);
        Box(p, QRectF(270, 70, 100, 10), 3, Plastic(0.02f));
        Led(p, QRectF(273, 80, 94, 2), Alpha(kScreenLight, 0.8f), 12);
        for(const float sx : {246.0f, 380.0f})
        {
            Box(p, QRectF(sx, 68, 14, 14), 3, Plastic(0.07f));
            Oval(p, QPointF(sx + 7, 75), 4, 4, Plastic(0.0f));
        }
        p.setPen(QPen(Plastic(0.33f), 1.0));
        p.setBrush(Plastic(0.04f));
        p.drawRoundedRect(QRectF(204, 76, 30, 58), 3, 3);
        for(int i = 0; i < 2; i++)
        {
            const QPointF fan(219, 92 + i * 26);
            const QColor ring = Hue(hue + i * 120);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(Alpha(ring, 0.3f), 4.0));
            p.drawEllipse(fan, 8.0, 8.0);
            p.setPen(QPen(ring, 1.4));
            p.drawEllipse(fan, 8.0, 8.0);
        }
        Box(p, QRectF(280, 118, 80, 20), 3, Plastic(0.08f));
        for(int r = 0; r < 3; r++)
        {
            for(int c = 0; c < 12; c++)
            {
                p.fillRect(QRectF(284 + c * 6.3f, 121 + r * 5.6f, 4.6f, 4), Plastic(0.13f));
            }
        }
        Box(p, QRectF(374, 120, 12, 18), 6, Plastic(0.08f));
        Box(p, QRectF(402, 116, 14, 18), 2, Tone(0.3f));
        Oval(p, QPointF(409, 125), 5, 5, QColor(42, 31, 24));
        p.save();
        p.translate(0, 20);
        TopPerson(p);
        p.restore();

        QPainterPath strip;
        strip.moveTo(points[0]);
        for(size_t k = 1; k < points.size(); k++)
        {
            strip.lineTo(points[k]);
        }
        p.setPen(QPen(Plastic(0.03f), 5.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPath(strip);
        for(const Lit& led : leds)
        {
            Led(p, QRectF(led.at.x() - 2, led.at.y() - 2, 4, 4), Hue(hue + led.along * 0.6f, 0.62f), 7);
        }
        const QString names[] = {tr("start"), tr("bend 1"), tr("bend 2"), tr("end")};
        const QPointF name_at[] = {QPointF(-30, 5), QPointF(-34, 5), QPointF(34, 5), QPointF(26, 5)};
        float before = 0.0f;
        for(int k = 0; k < 4; k++)
        {
            if(k > 0)
            {
                before += lengths[k - 1];
            }
            if(grow * total + 0.5f < before)
            {
                continue;
            }
            p.setPen(QPen(Accent(), 1.5));
            p.setBrush(k == 0 ? Accent() : Shade(0.05f));
            p.drawEllipse(corners[k], 5.5, 5.5);
            const float since = (grow * total - before) / 110.0f;
            if(drawing && since < 1.0f)
            {
                /* The click: a ring that widens and fades. */
                p.setPen(QPen(Alpha(Accent(), 1.0f - since), 1.5));
                p.setBrush(Qt::NoBrush);
                p.drawEllipse(corners[k], 6.0 + since * 18.0, 6.0 + since * 18.0);
            }
            Label(p, names[k], corners[k] + name_at[k], Qt::AlignHCenter, Muted());
        }
        Label(p, tr("you"), QPointF(320, 266), Qt::AlignHCenter, Muted());

        const QPointF cursor = (drawing ? points.back() : QPointF(530, 300)) + QPointF(4, 4);
        QPainterPath arrow;
        arrow.moveTo(cursor);
        arrow.lineTo(cursor + QPointF(0, 16));
        arrow.lineTo(cursor + QPointF(4, 12));
        arrow.lineTo(cursor + QPointF(7, 19));
        arrow.lineTo(cursor + QPointF(9.5, 18));
        arrow.lineTo(cursor + QPointF(6.5, 11));
        arrow.lineTo(cursor + QPointF(12, 11));
        arrow.closeSubpath();
        p.setPen(QPen(QColor(17, 17, 17), 1.0));
        p.setBrush(QColor(242, 242, 242));
        p.drawPath(arrow);
        if(drawing)
        {
            return {0, 2, tr("Click the start (its first LED), each bend, then the end")};
        }

        /* A lit LED stepping up the left side onto the first bend, LED 12 to 15. */
        const float t = Ease((cycle - kPhaseS) / (kPhaseS * 0.7f));
        const QPointF lit = Along(corners[0], corners[1], 0.7f + 0.3f * t);
        Pool(p, lit, 40, QColor(255, 255, 255, 64));
        p.setPen(QPen(Plastic(0.3f), 1.0));
        p.setBrush(QColor(Qt::white));
        p.drawEllipse(lit, 5.0, 5.0);
        Pill(p, lit + QPointF(-50, 18), tr("LED %1").arg(12 + (int)std::lround(t * 3.0f)));
        for(int i = 0; i < 2; i++)
        {
            /* The arrow being pressed stays lit while the LED moves; it never flashes. */
            const bool pressed = i == 1 && t < 0.98f;
            const QRectF button(472 + i * 34, 312, 28, 22);
            p.setPen(QPen(pressed ? Accent() : Shade(0.35f), 1.0));
            p.setBrush(pressed ? Mix(Shade(0.12f), Accent(), 0.35f) : Shade(0.12f));
            p.drawRoundedRect(button, 4, 4);
            const QPointF m = button.center();
            const float d = i == 0 ? -1.0f : 1.0f;
            QPainterPath tri;
            tri.moveTo(m + QPointF(4 * d, 0));
            tri.lineTo(m + QPointF(-3 * d, -4.5));
            tri.lineTo(m + QPointF(-3 * d, 4.5));
            tri.closeSubpath();
            p.fillPath(tri, Ink());
        }
        return {1, 2, tr("Step the bend's LED until it sits on the bend")};
    }

    int           kind_ = SetupWizardHowTo::ROOM;
    QTimer        timer_;
    QElapsedTimer clock_;
    mutable float scale_ = 1.0f;
};

SetupWizardHowTo::SetupWizardHowTo(QWidget* parent)
    : QWidget(parent)
{
    /* One centred column as wide as the picture draws, so the title, picture and text share the
       same left and right edges however wide the dialog is. */
    QVBoxLayout* outer = new QVBoxLayout(this);
    QHBoxLayout* centre = new QHBoxLayout();
    QWidget* column = new QWidget(this);
    column->setMaximumWidth(580);
    centre->addStretch(1);
    centre->addWidget(column, 100);
    centre->addStretch(1);
    outer->addLayout(centre);
    outer->addStretch(1);
    QVBoxLayout* v = new QVBoxLayout(column);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(10);
    title_ = new QLabel(this);
    QFont big = title_->font();
    big.setPointSizeF(big.pointSizeF() * 1.3);
    big.setBold(true);
    title_->setFont(big);
    v->addWidget(title_);
    /* The picture shows each step; the text under it sums up the whole step for readers. */
    picture_ = new SetupWizardHowToPicture(this);
    v->addWidget(picture_);
    text_ = new QLabel(this);
    text_->setTextFormat(Qt::RichText);
    text_->setWordWrap(true);
    v->addWidget(text_);
    example_ = new QLabel(this);
    example_->setWordWrap(true);
    example_->setForegroundRole(QPalette::PlaceholderText);
    v->addWidget(example_);
    needs_ = new QLabel(this);
    needs_->setWordWrap(true);
    needs_->setTextFormat(Qt::RichText);
    v->addWidget(needs_);
    hide_ = new QCheckBox(tr("Don't show these again"), this);
    hide_->setToolTip(tr("Turn them back on in the Setup tab: Wizard"));
    outer->addWidget(hide_);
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
                          "you. Three numbers make the room's size:<ul>"
                          "<li><b>Width (X)</b>: how wide the room is. Left wall to right wall, along the floor.</li>"
                          "<li><b>Depth (Z)</b>: how long the room is. Front wall to back wall, along the floor.</li>"
                          "<li><b>Height (Y)</b>: how tall the room is. Floor to ceiling.</li></ul>"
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
        text_->setText(tr("Find the middle of the screen: the centre of the lit area. Measure from that point, not "
                          "the screen's edges: across to the nearer side wall, down to the floor, and (from above) "
                          "straight to the front wall. Then measure the lit area's width and height, not the frame. "
                          "Is the screen angled towards you, like a second monitor? Measure its left end and its "
                          "right end to the front wall: the wizard works out the turn from the two. Or press Face me "
                          "and it gives you the two distances, so you can set the screen to match."));
        example_->setText(tr("Example: a 27-inch monitor, lit area %1 × %2, middle %3 up and %4 from the front wall.")
                              .arg(L(597), L(336), L(1100), L(300)));
        break;
    case DEVICES:
        title_->setText(tr("Measuring devices"));
        text_->setText(tr("On the next page every device is a card in a list. Press the <b>Identify</b> button on a "
                          "card and that device lights up on its own, so you know which card is which (you don't "
                          "touch the device itself). Press <b>+</b> to put it in the room, and its settings appear."
                          "<br><br>Then find the middle of the device: the centre of the PC case, keyboard or fan. "
                          "Measure from that point, not its edges:<ul>"
                          "<li><b>X</b>: across to the nearer side wall</li>"
                          "<li><b>Y</b>: down to the floor</li>"
                          "<li><b>Z</b>: straight to the front wall (easiest seen from above)</li></ul>"
                          "Last, pick which way it faces.<br><br>"
                          "<b>One device in two places?</b> Speakers often show up as one device. Set <i>Put in the "
                          "room</i> to <i>Just one zone</i> and pick the left speaker, then press <i>Add the next "
                          "piece</i> for the right one. Most devices don't need this."));
        example_->setText(tr("Example: a PC case on the desk, middle %1 from the left wall (X), %2 up (Y), %3 from "
                             "the front wall (Z).").arg(L(340), L(970), L(450)));
        break;
    default:
        title_->setText(tr("Drawing strips"));
        text_->setText(tr("You tell the wizard where the strip runs one point at a time: its <b>start</b>, any "
                          "<b>bends</b> (corners), and its <b>end</b>.<ul>"
                          "<li>Pick a point. Its LED lights up on your real strip, so you can see where it is.</li>"
                          "<li>Click the drawing where that LED really is, or measure it with the sliders.</li>"
                          "<li>The strip turns a corner? Press <b>Add a bend</b>, then move the lit LED onto the corner "
                          "with ◀ ▶ and click where the corner is.</li></ul>"
                          "Clicking the drawing only moves the chosen point, never adds one. A strip up a wall or "
                          "on the ceiling? Pick that wall's tab first."));
        example_->setText(tr("Example: round the back of the desk, %1 up the left side, %2 along the back, then "
                             "%3 down the right side.").arg(L(600), L(1600), L(600)));
        break;
    }
}
