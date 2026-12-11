// SPDX-License-Identifier: GPL-2.0-or-later

#include "SetupWizardStripPath.h"
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

namespace
{
constexpr float kMarginPx = 22.0f;   /* room for the wall names round the edge */
constexpr float kGrabPx = 9.0f;      /* how near a click must be to take a corner */
constexpr float kAlignPx = 8.0f;     /* a corner this near a neighbour's line snaps onto it */
constexpr float kSnapMm = 10.0f;
}

SetupWizardStripPath::SetupWizardStripPath(QWidget* parent)
    : QWidget(parent)
{
    setMouseTracking(false);
    setCursor(Qt::CrossCursor);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    setToolTip(tr("Click to add the next corner, drag a corner to move it, right-click a corner to remove it."));
}

void SetupWizardStripPath::SetStrip(const SetupWizardStrip& strip)
{
    strip_ = strip;
    selected_ = std::clamp(selected_, 0, std::max(0, (int)strip_.corners.size() - 1));
    updateGeometry();
    update();
}

void SetupWizardStripPath::SetLedCount(int led_count)
{
    led_count_ = led_count;
    update();
}

void SetupWizardStripPath::SetContext(const SetupWizardState& state)
{
    const bool resized = state.width_mm != context_.width_mm || state.depth_mm != context_.depth_mm
                         || state.height_mm != context_.height_mm;
    context_ = state;
    if(resized)
    {
        updateGeometry();
    }
    update();
}

void SetupWizardStripPath::SetSelected(int corner)
{
    corner = std::clamp(corner, 0, std::max(0, (int)strip_.corners.size() - 1));
    if(corner != selected_)
    {
        selected_ = corner;
        update();
        emit SelectedChanged(selected_);
    }
}

float SetupWizardStripPath::ExtentA() const
{
    switch(strip_.surface)
    {
    case SetupWizardStrip::LEFT_WALL:
    case SetupWizardStrip::RIGHT_WALL: return context_.depth_mm;
    default:                           return context_.width_mm;
    }
}

float SetupWizardStripPath::ExtentB() const
{
    return strip_.surface == SetupWizardStrip::FLAT ? context_.depth_mm : context_.height_mm;
}

QSize SetupWizardStripPath::sizeHint() const
{
    return QSize(420, heightForWidth(420));
}

int SetupWizardStripPath::heightForWidth(int width) const
{
    const float ea = std::max(1.0f, ExtentA());
    const float eb = std::max(1.0f, ExtentB());
    const float h = (width - 2.0f * kMarginPx) * eb / ea + 2.0f * kMarginPx;
    return std::clamp((int)std::lround(h), 160, 420);
}

float SetupWizardStripPath::Scale() const
{
    const float ea = std::max(1.0f, ExtentA());
    const float eb = std::max(1.0f, ExtentB());
    return std::max(0.001f, std::min((width() - 2.0f * kMarginPx) / ea, (height() - 2.0f * kMarginPx) / eb));
}

/* The surface as you see it from inside the room: walls from the middle of the room, the
   desk or ceiling from above with the front wall at the top. */
QPointF SetupWizardStripPath::ToPixel(float a, float b) const
{
    float u = a;
    float v = context_.height_mm - b;
    switch(strip_.surface)
    {
    case SetupWizardStrip::FLAT:      v = b; break;
    case SetupWizardStrip::BACK_WALL: u = context_.width_mm - a; break;
    case SetupWizardStrip::LEFT_WALL: u = context_.depth_mm - a; break;
    default: break;
    }
    const float s = Scale();
    const float left = (width() - ExtentA() * s) * 0.5f;
    const float top = (height() - ExtentB() * s) * 0.5f;
    return QPointF(left + u * s, top + v * s);
}

void SetupWizardStripPath::FromPixel(QPointF pixel, float& a, float& b) const
{
    const float s = Scale();
    const float left = (width() - ExtentA() * s) * 0.5f;
    const float top = (height() - ExtentB() * s) * 0.5f;
    const float u = ((float)pixel.x() - left) / s;
    const float v = ((float)pixel.y() - top) / s;
    a = u;
    b = context_.height_mm - v;
    switch(strip_.surface)
    {
    case SetupWizardStrip::FLAT:      b = v; break;
    case SetupWizardStrip::BACK_WALL: a = context_.width_mm - u; break;
    case SetupWizardStrip::LEFT_WALL: a = context_.depth_mm - u; break;
    default: break;
    }
}

QPointF SetupWizardStripPath::Project(float x, float y, float z) const
{
    switch(strip_.surface)
    {
    case SetupWizardStrip::FLAT:       return ToPixel(x, z);
    case SetupWizardStrip::LEFT_WALL:
    case SetupWizardStrip::RIGHT_WALL: return ToPixel(z, y);
    default:                           return ToPixel(x, y);
    }
}

int SetupWizardStripPath::CornerAt(QPointF pixel) const
{
    int best = -1;
    float best_d = kGrabPx;
    for(size_t i = 0; i < strip_.corners.size(); i++)
    {
        const QPointF p = ToPixel(strip_.corners[i].a_mm, strip_.corners[i].b_mm);
        const float d = (float)std::hypot(p.x() - pixel.x(), p.y() - pixel.y());
        if(d <= best_d)
        {
            best = (int)i;
            best_d = d;
        }
    }
    return best;
}

void SetupWizardStripPath::PlaceCorner(int corner, QPointF pixel)
{
    float a = 0.0f;
    float b = 0.0f;
    FromPixel(pixel, a, b);
    a = std::round(a / kSnapMm) * kSnapMm;
    b = std::round(b / kSnapMm) * kSnapMm;
    /* Line up with the corner before or after when nearly straight, so runs come out square. */
    const float near_mm = kAlignPx / Scale();
    for(int other : {corner - 1, corner + 1})
    {
        if(other >= 0 && other < (int)strip_.corners.size())
        {
            const SetupWizardStripCorner& o = strip_.corners[(size_t)other];
            if(std::fabs(a - o.a_mm) < near_mm)
            {
                a = o.a_mm;
            }
            if(std::fabs(b - o.b_mm) < near_mm)
            {
                b = o.b_mm;
            }
        }
    }
    SetupWizardStripCorner& c = strip_.corners[(size_t)corner];
    c.a_mm = std::clamp(a, 0.0f, ExtentA());
    c.b_mm = std::clamp(b, 0.0f, ExtentB());
}

void SetupWizardStripPath::mousePressEvent(QMouseEvent* event)
{
    const QPointF at = event->position();
    const int hit = CornerAt(at);
    if(event->button() == Qt::RightButton)
    {
        if(hit >= 0 && strip_.corners.size() > 2)
        {
            strip_.corners.erase(strip_.corners.begin() + hit);
            selected_ = std::min(selected_, (int)strip_.corners.size() - 1);
            update();
            emit Changed();
            emit SelectedChanged(selected_);
        }
        return;
    }
    if(event->button() != Qt::LeftButton)
    {
        return;
    }
    if(hit >= 0)
    {
        dragging_ = hit;
        SetSelected(hit);
        return;
    }
    /* A new corner after the last one: the old end becomes a bend. */
    strip_.corners.push_back(SetupWizardStripCorner());
    dragging_ = (int)strip_.corners.size() - 1;
    PlaceCorner(dragging_, at);
    update();
    emit Changed();
    SetSelected(dragging_);
}

void SetupWizardStripPath::mouseMoveEvent(QMouseEvent* event)
{
    if(dragging_ >= 0 && dragging_ < (int)strip_.corners.size())
    {
        PlaceCorner(dragging_, event->position());
        update();
        emit Changed();
    }
}

void SetupWizardStripPath::mouseReleaseEvent(QMouseEvent*)
{
    dragging_ = -1;
}

void SetupWizardStripPath::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QPalette& pal = palette();
    const QColor text = pal.color(QPalette::Text);
    const QColor muted = pal.color(QPalette::PlaceholderText);
    const QColor accent = pal.color(QPalette::Highlight);
    QFont small = font();
    small.setPointSizeF(std::max(7.0, small.pointSizeF() * 0.85));
    p.setFont(small);

    const float s = Scale();
    const QPointF tl = ToPixel(strip_.surface == SetupWizardStrip::BACK_WALL ? context_.width_mm
                               : strip_.surface == SetupWizardStrip::LEFT_WALL ? context_.depth_mm : 0.0f,
                               strip_.surface == SetupWizardStrip::FLAT ? 0.0f : context_.height_mm);
    const QRectF area(tl, QSizeF(ExtentA() * s, ExtentB() * s));
    p.fillRect(area, pal.color(QPalette::Base));

    /* Grid: every 100 mm when there is room for it, stronger every metre. */
    for(int major = 0; major < 2; major++)
    {
        const float step = major ? 1000.0f : 100.0f;
        if(step * s < 6.0f)
        {
            continue;
        }
        QColor line = text;
        line.setAlphaF(major ? 0.22f : 0.08f);
        p.setPen(QPen(line, 1.0));
        for(float u = step; u < ExtentA(); u += step)
        {
            p.drawLine(QPointF(area.left() + u * s, area.top()), QPointF(area.left() + u * s, area.bottom()));
        }
        for(float v = step; v < ExtentB(); v += step)
        {
            p.drawLine(QPointF(area.left(), area.top() + v * s), QPointF(area.right(), area.top() + v * s));
        }
    }
    p.setPen(QPen(pal.color(QPalette::Mid), 1.0));
    p.drawRect(area);

    /* Which wall is where, round the edge. */
    QString top = tr("ceiling");
    QString bottom = tr("floor");
    QString left = tr("left wall");
    QString right = tr("right wall");
    switch(strip_.surface)
    {
    case SetupWizardStrip::FLAT:       top = tr("front wall (your screen)"); bottom = tr("back wall"); break;
    case SetupWizardStrip::BACK_WALL:  left = tr("right wall"); right = tr("left wall"); break;
    case SetupWizardStrip::LEFT_WALL:  left = tr("back wall"); right = tr("front wall"); break;
    case SetupWizardStrip::RIGHT_WALL: left = tr("front wall"); right = tr("back wall"); break;
    default: break;
    }
    p.setPen(muted);
    p.drawText(QRectF(area.left(), area.top() - kMarginPx, area.width(), kMarginPx), Qt::AlignCenter, top);
    p.drawText(QRectF(area.left(), area.bottom(), area.width(), kMarginPx), Qt::AlignCenter, bottom);
    for(int side = 0; side < 2; side++)
    {
        p.save();
        const float x = side ? (float)area.right() + kMarginPx * 0.5f : (float)area.left() - kMarginPx * 0.5f;
        p.translate(x, area.center().y());
        p.rotate(side ? 90.0 : -90.0);
        p.drawText(QRectF(-area.height() * 0.5, -kMarginPx * 0.5, area.height(), kMarginPx), Qt::AlignCenter,
                   side ? right : left);
        p.restore();
    }

    /* Where you sit and the screens, faint, to trace against. */
    p.setPen(QPen(muted, 1.5));
    for(const SetupWizardScreen& screen : context_.screens)
    {
        if(!screen.use)
        {
            continue;
        }
        const float yaw = screen.yaw_deg * 3.14159265f / 180.0f;
        const float hx = std::cos(yaw) * screen.width_mm * 0.5f;
        const float hz = -std::sin(yaw) * screen.width_mm * 0.5f;
        const float hy = screen.height_mm * 0.5f;
        QPointF label_at;
        if(strip_.surface == SetupWizardStrip::FLAT)
        {
            const QPointF a = Project(screen.x_mm - hx, 0.0f, screen.z_mm - hz);
            const QPointF b = Project(screen.x_mm + hx, 0.0f, screen.z_mm + hz);
            p.drawLine(a, b);
            label_at = (a + b) * 0.5;
        }
        else
        {
            const QPointF a = Project(screen.x_mm - hx, screen.y_mm - hy, screen.z_mm - hz);
            const QPointF b = Project(screen.x_mm + hx, screen.y_mm + hy, screen.z_mm + hz);
            const QRectF box = QRectF(a, b).normalized();
            p.drawRect(box.width() < 2.0 ? box.adjusted(-1, 0, 1, 0) : box);
            label_at = box.center();
        }
        p.drawText(QRectF(label_at.x() - 80, label_at.y() + 2, 160, 16), Qt::AlignHCenter | Qt::AlignTop,
                   QString::fromStdString(screen.name));
    }
    const QPointF seat = Project(context_.seat_x_mm, context_.seat_y_mm, context_.seat_z_mm);
    p.setBrush(muted);
    p.drawEllipse(seat, 4.0, 4.0);
    p.setBrush(Qt::NoBrush);
    p.drawText(QRectF(seat.x() - 40, seat.y() + 5, 80, 16), Qt::AlignHCenter | Qt::AlignTop, tr("you"));

    /* The strip. */
    if(strip_.corners.empty())
    {
        return;
    }
    QPainterPath path;
    for(size_t i = 0; i < strip_.corners.size(); i++)
    {
        const QPointF c = ToPixel(strip_.corners[i].a_mm, strip_.corners[i].b_mm);
        i ? path.lineTo(c) : path.moveTo(c);
    }
    p.setPen(QPen(accent, 3.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(path);

    const std::vector<int> leds = SetupWizardStripCornerLeds(strip_, led_count_);
    for(size_t i = 0; i < strip_.corners.size(); i++)
    {
        const SetupWizardStripCorner& corner = strip_.corners[i];
        const QPointF c = ToPixel(corner.a_mm, corner.b_mm);
        if(i + 1 < strip_.corners.size())
        {
            const SetupWizardStripCorner& next = strip_.corners[i + 1];
            const QPointF n = ToPixel(next.a_mm, next.b_mm);
            const float mm = std::hypot(next.a_mm - corner.a_mm, next.b_mm - corner.b_mm);
            QPointF dir = n - c;
            const double len = std::hypot(dir.x(), dir.y());
            if(len > 30.0)
            {
                const QPointF normal(-dir.y() / len, dir.x() / len);
                const QPointF mid = (c + n) * 0.5 + normal * 11.0;
                p.setPen(text);
                p.drawText(QRectF(mid.x() - 50, mid.y() - 8, 100, 16), Qt::AlignCenter,
                           tr("%1 mm").arg(mm, 0, 'f', 0));
            }
        }
        const bool selected = (int)i == selected_;
        const double r = selected ? 7.0 : 5.0;
        p.setPen(QPen(accent, selected ? 3.0 : 2.0));
        p.setBrush(i == 0 ? accent : pal.color(QPalette::Base));
        p.drawEllipse(c, r, r);
        p.setBrush(Qt::NoBrush);
        const QString label = i == 0 ? tr("start") : (i < leds.size() ? tr("LED %1").arg(leds[i]) : QString());
        p.setPen(selected ? text : muted);
        p.drawText(QRectF(c.x() + 9, c.y() - 20, 90, 16), Qt::AlignLeft | Qt::AlignVCenter, label);
    }
}
