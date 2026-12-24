// SPDX-License-Identifier: GPL-2.0-or-later

#include "SetupWizardStripPath.h"
#include "PluginTheme.h"
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

static constexpr float kMarginPx = 22.0f;   /* room for the wall names round the edge */
static constexpr float kGrabPx = 9.0f;      /* how near a click must be to take a corner */
static constexpr float kAlignPx = 8.0f;     /* a corner this near a neighbour's line snaps onto it */
static constexpr float kSnapMm = 10.0f;     /* dragging snaps to 10 mm; the point rows set exact mm */

SetupWizardStripPath::SetupWizardStripPath(QWidget* parent)
    : QWidget(parent)
{
    setCursor(Qt::CrossCursor);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    setToolTip(tr("Click to add the next corner, drag a corner to move it, right-click a corner to remove it."));
}

void SetupWizardStripPath::SetStrip(const SetupWizardStrip& strip)
{
    strip_ = strip;
    selected_ = std::clamp(selected_, 0, std::max(0, (int)strip_.corners.size() - 1));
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
    auto same_screen = [](const SetupWizardScreen& a, const SetupWizardScreen& b) {
        return a.use == b.use && a.name == b.name && a.width_mm == b.width_mm && a.height_mm == b.height_mm
               && a.x_mm == b.x_mm && a.y_mm == b.y_mm && a.z_mm == b.z_mm && a.yaw_deg == b.yaw_deg;
    };
    const bool same = !resized && state.seat_x_mm == context_.seat_x_mm && state.seat_y_mm == context_.seat_y_mm
                      && state.seat_z_mm == context_.seat_z_mm
                      && std::equal(state.screens.begin(), state.screens.end(), context_.screens.begin(),
                                    context_.screens.end(), same_screen);
    if(same)
    {
        return;
    }
    context_.width_mm = state.width_mm;
    context_.depth_mm = state.depth_mm;
    context_.height_mm = state.height_mm;
    context_.seat_x_mm = state.seat_x_mm;
    context_.seat_y_mm = state.seat_y_mm;
    context_.seat_z_mm = state.seat_z_mm;
    context_.screens = state.screens;
    if(resized)
    {
        updateGeometry();
    }
    update();
}

void SetupWizardStripPath::SetView(int view)
{
    view_ = std::clamp(view, (int)TOP, (int)RIGHT);
    updateGeometry();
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

float SetupWizardStripPath::ExtentU() const
{
    return (view_ == LEFT || view_ == RIGHT) ? context_.depth_mm : context_.width_mm;
}

float SetupWizardStripPath::ExtentV() const
{
    return view_ == TOP ? context_.depth_mm : context_.height_mm;
}

QSize SetupWizardStripPath::sizeHint() const
{
    return QSize(420, heightForWidth(420));
}

int SetupWizardStripPath::heightForWidth(int width) const
{
    const float eu = std::max(1.0f, ExtentU());
    const float ev = std::max(1.0f, ExtentV());
    const float h = (width - 2.0f * kMarginPx) * ev / eu + 2.0f * kMarginPx;
    return std::clamp((int)std::lround(h), 160, 420);
}

float SetupWizardStripPath::Scale() const
{
    const float eu = std::max(1.0f, ExtentU());
    const float ev = std::max(1.0f, ExtentV());
    return std::max(0.001f, std::min((width() - 2.0f * kMarginPx) / eu, (height() - 2.0f * kMarginPx) / ev));
}

/* The room as you see it from inside: walls from the middle of the room, the floor plan from
   above with the front wall at the top. */
void SetupWizardStripPath::ToView(float x, float y, float z, float& u, float& v) const
{
    const float w = context_.width_mm;
    const float h = context_.height_mm;
    const float d = context_.depth_mm;
    switch(view_)
    {
    case TOP:   u = x;     v = z;     break;
    case FRONT: u = x;     v = h - y; break;
    case BACK:  u = w - x; v = h - y; break;
    case LEFT:  u = d - z; v = h - y; break;
    default:    u = z;     v = h - y; break;
    }
}

QPointF SetupWizardStripPath::ViewToPixel(float u, float v) const
{
    const float s = Scale();
    const float left = (width() - ExtentU() * s) * 0.5f;
    const float top = (height() - ExtentV() * s) * 0.5f;
    return QPointF(left + u * s, top + v * s);
}

QPointF SetupWizardStripPath::ToPixel(float x, float y, float z) const
{
    float u = 0.0f;
    float v = 0.0f;
    ToView(x, y, z, u, v);
    return ViewToPixel(u, v);
}

QPointF SetupWizardStripPath::CornerPixel(const SetupWizardStripCorner& corner) const
{
    return ToPixel(corner.x_mm, corner.y_mm, corner.z_mm);
}

int SetupWizardStripPath::CornerAt(QPointF pixel) const
{
    /* Corners one behind the other in this view: the chosen one wins, then the first. */
    if(selected_ >= 0 && selected_ < (int)strip_.corners.size())
    {
        const QPointF p = CornerPixel(strip_.corners[(size_t)selected_]);
        if(std::hypot(p.x() - pixel.x(), p.y() - pixel.y()) <= kGrabPx)
        {
            return selected_;
        }
    }
    int best = -1;
    float best_d = kGrabPx;
    for(size_t i = 0; i < strip_.corners.size(); i++)
    {
        const QPointF p = CornerPixel(strip_.corners[i]);
        const float d = (float)std::hypot(p.x() - pixel.x(), p.y() - pixel.y());
        if(d < best_d)
        {
            best = (int)i;
            best_d = d;
        }
    }
    return best;
}

QColor SetupWizardStripPath::WallColour(int view, const QPalette& palette)
{
    const bool dark = palette.color(QPalette::Base).lightnessF() < 0.5f;
    int hue = -1;
    switch(view)
    {
    case FRONT: hue = 215; break;  /* blue */
    case BACK:  hue = 35;  break;  /* amber */
    case LEFT:  hue = 320; break;  /* pink */
    case RIGHT: hue = 175; break;  /* teal */
    default: break;
    }
    if(hue < 0)
    {
        return PluginTheme::MutedText(palette);
    }
    return QColor::fromHslF(hue / 360.0f, 0.65f, dark ? 0.66f : 0.4f);
}

/* The grid that is drawn: 100 mm when there is room for it, else a metre. */
float SetupWizardStripPath::GridStep() const
{
    return 100.0f * Scale() >= 6.0f ? 100.0f : 1000.0f;
}

/* Moves a corner in this view's two directions; its depth (the third) stays. */
void SetupWizardStripPath::PlaceCorner(int corner, QPointF pixel)
{
    const float s = Scale();
    const float left = (width() - ExtentU() * s) * 0.5f;
    const float top = (height() - ExtentV() * s) * 0.5f;
    const float snap = snap_ ? GridStep() : kSnapMm;
    float u = std::clamp(std::round(((float)pixel.x() - left) / s / snap) * snap, 0.0f, ExtentU());
    float v = std::clamp(std::round(((float)pixel.y() - top) / s / snap) * snap, 0.0f, ExtentV());
    /* Line up with the corner before or after when nearly straight, so runs come out square. */
    const float near_mm = kAlignPx / s;
    for(int other : {corner - 1, corner + 1})
    {
        if(other >= 0 && other < (int)strip_.corners.size())
        {
            const SetupWizardStripCorner& o = strip_.corners[(size_t)other];
            float ou = 0.0f;
            float ov = 0.0f;
            ToView(o.x_mm, o.y_mm, o.z_mm, ou, ov);
            if(std::fabs(u - ou) < near_mm)
            {
                u = ou;
            }
            if(std::fabs(v - ov) < near_mm)
            {
                v = ov;
            }
        }
    }
    const float w = context_.width_mm;
    const float h = context_.height_mm;
    const float d = context_.depth_mm;
    SetupWizardStripCorner& c = strip_.corners[(size_t)corner];
    switch(view_)
    {
    case TOP:   c.x_mm = u;     c.z_mm = v;     break;
    case FRONT: c.x_mm = u;     c.y_mm = h - v; break;
    case BACK:  c.x_mm = w - u; c.y_mm = h - v; break;
    case LEFT:  c.z_mm = d - u; c.y_mm = h - v; break;
    default:    c.z_mm = u;     c.y_mm = h - v; break;
    }
}

void SetupWizardStripPath::mousePressEvent(QMouseEvent* event)
{
    const QPointF at = event->position();
    const int hit = CornerAt(at);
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
    /* Clicking only ever moves the chosen point there: bends are added with "Add a bend". */
    if(selected_ < 0 || selected_ >= (int)strip_.corners.size())
    {
        return;
    }
    dragging_ = selected_;
    PlaceCorner(dragging_, at);
    update();
    emit Changed();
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
    const QColor muted = PluginTheme::MutedText(pal);
    const QColor accent = PluginTheme::Accent(pal);
    QFont small = font();
    small.setPointSizeF(std::max(7.0, small.pointSizeF() * 0.85));
    p.setFont(small);

    const float s = Scale();
    const QRectF area(ViewToPixel(0.0f, 0.0f), QSizeF(ExtentU() * s, ExtentV() * s));
    p.fillRect(area, pal.color(QPalette::Base));

    /* Grid: every 100 mm when there is room for it, stronger every metre. */
    for(int major = 0; major < 2; major++)
    {
        const float step = major ? 1000.0f : 100.0f;
        if(step * s < 6.0f)
        {
            continue;
        }
        p.setPen(QPen(major ? PluginTheme::Line(pal, 56, 56) : PluginTheme::Line(pal, 20, 20), 1.0));
        for(float u = step; u < ExtentU(); u += step)
        {
            p.drawLine(QPointF(area.left() + u * s, area.top()), QPointF(area.left() + u * s, area.bottom()));
        }
        for(float v = step; v < ExtentV(); v += step)
        {
            p.drawLine(QPointF(area.left(), area.top() + v * s), QPointF(area.right(), area.top() + v * s));
        }
    }
    p.setPen(QPen(pal.color(QPalette::Mid), 1.0));
    p.drawRect(area);

    /* Which wall is where, round the edge: each wall in its own colour with a stripe along its
       edge, and which axis it is (X left to right, Y floor to ceiling, Z front to back). */
    struct Edge
    {
        int     wall;   /* a View, TOP for floor and ceiling */
        QString name;
        QString axis;
        float   at_mm;
    };
    const float w_mm = context_.width_mm;
    const float h_mm = context_.height_mm;
    const float d_mm = context_.depth_mm;
    const Edge ceiling{TOP, tr("ceiling"), QStringLiteral("Y"), h_mm};
    const Edge floor{TOP, tr("floor"), QStringLiteral("Y"), 0.0f};
    const Edge left_wall{LEFT, tr("left wall"), QStringLiteral("X"), 0.0f};
    const Edge right_wall{RIGHT, tr("right wall"), QStringLiteral("X"), w_mm};
    const Edge front_wall{FRONT, tr("front wall"), QStringLiteral("Z"), 0.0f};
    const Edge back_wall{BACK, tr("back wall"), QStringLiteral("Z"), d_mm};
    Edge edges[4] = {ceiling, floor, left_wall, right_wall};   /* top, bottom, left, right */
    switch(view_)
    {
    case TOP:   edges[0] = front_wall; edges[0].name = tr("front wall (your screen)"); edges[1] = back_wall; break;
    case BACK:  edges[2] = right_wall; edges[3] = left_wall; break;
    case LEFT:  edges[2] = back_wall;  edges[3] = front_wall; break;
    case RIGHT: edges[2] = front_wall; edges[3] = back_wall; break;
    default: break;
    }
    auto edge_text = [](const Edge& e) {
        return tr("%1 · %2 = %3").arg(e.name, e.axis, SetupWizardLengthText(e.at_mm));
    };
    const QLineF lines[4] = {QLineF(area.topLeft(), area.topRight()), QLineF(area.bottomLeft(), area.bottomRight()),
                             QLineF(area.topLeft(), area.bottomLeft()), QLineF(area.topRight(), area.bottomRight())};
    QFont bold = small;
    bold.setBold(true);
    p.setFont(bold);
    for(int e = 0; e < 4; e++)
    {
        const QColor colour = WallColour(edges[e].wall, pal);
        if(edges[e].wall != TOP)
        {
            p.setPen(QPen(colour, 3.0, Qt::SolidLine, Qt::FlatCap));
            p.drawLine(lines[e]);
        }
        p.setPen(colour);
        if(e < 2)
        {
            const QRectF r = e == 0 ? QRectF(area.left(), area.top() - kMarginPx, area.width(), kMarginPx)
                                    : QRectF(area.left(), area.bottom(), area.width(), kMarginPx);
            p.drawText(r, Qt::AlignCenter, edge_text(edges[e]));
            continue;
        }
        p.save();
        const bool right_side = e == 3;
        const float x = right_side ? (float)area.right() + kMarginPx * 0.5f : (float)area.left() - kMarginPx * 0.5f;
        p.translate(x, area.center().y());
        p.rotate(right_side ? 90.0 : -90.0);
        p.drawText(QRectF(-area.height() * 0.5, -kMarginPx * 0.5, area.height(), kMarginPx), Qt::AlignCenter,
                   edge_text(edges[e]));
        p.restore();
    }
    p.setFont(small);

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
        const float hy = view_ == TOP ? 0.0f : screen.height_mm * 0.5f;
        const QPointF a = ToPixel(screen.x_mm - hx, screen.y_mm - hy, screen.z_mm - hz);
        const QPointF b = ToPixel(screen.x_mm + hx, screen.y_mm + hy, screen.z_mm + hz);
        QPointF label_at = (a + b) * 0.5;
        if(view_ == TOP)
        {
            p.drawLine(a, b);
        }
        else
        {
            const QRectF box = QRectF(a, b).normalized();
            p.drawRect(box.width() < 2.0 ? box.adjusted(-1, 0, 1, 0) : box);
            label_at = box.center();
        }
        p.drawText(QRectF(label_at.x() - 80, label_at.y() + 2, 160, 16), Qt::AlignHCenter | Qt::AlignTop,
                   QString::fromStdString(screen.name));
    }
    const QPointF seat = ToPixel(context_.seat_x_mm, context_.seat_y_mm, context_.seat_z_mm);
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
        const QPointF c = CornerPixel(strip_.corners[i]);
        i ? path.lineTo(c) : path.moveTo(c);
    }
    p.setPen(QPen(accent, 3.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(path);

    /* Lengths beside each run (the real length, even for a run going into the view). */
    p.setPen(text);
    for(size_t i = 0; i + 1 < strip_.corners.size(); i++)
    {
        const QPointF c = CornerPixel(strip_.corners[i]);
        const QPointF n = CornerPixel(strip_.corners[i + 1]);
        const QPointF dir = n - c;
        const double len = std::hypot(dir.x(), dir.y());
        if(len > 30.0)
        {
            const QPointF normal(-dir.y() / len, dir.x() / len);
            const QPointF mid = (c + n) * 0.5 + normal * 11.0;
            p.drawText(QRectF(mid.x() - 50, mid.y() - 8, 100, 16), Qt::AlignCenter,
                       SetupWizardLengthText(SetupWizardStripSpan(strip_.corners[i], strip_.corners[i + 1])));
        }
    }

    /* Corners: the chosen one last so it sits on top of any behind it. */
    const std::vector<int> leds = SetupWizardStripCornerLeds(strip_, led_count_);
    std::vector<size_t> order;
    for(size_t i = 0; i < strip_.corners.size(); i++)
    {
        if((int)i != selected_)
        {
            order.push_back(i);
        }
    }
    if(selected_ >= 0 && selected_ < (int)strip_.corners.size())
    {
        order.push_back((size_t)selected_);
    }
    for(size_t i : order)
    {
        const QPointF c = CornerPixel(strip_.corners[i]);
        const bool selected = (int)i == selected_;
        const double r = selected ? 7.0 : 5.0;
        p.setPen(QPen(accent, selected ? 3.0 : 2.0));
        p.setBrush(i == 0 ? accent : pal.color(QPalette::Base));
        p.drawEllipse(c, r, r);
        p.setBrush(Qt::NoBrush);
        const QString name = i == 0 ? tr("Start") : i + 1 == strip_.corners.size() ? tr("End") : tr("Bend %1").arg(i);
        const QString label = i < leds.size() ? tr("%1 · LED %2").arg(name).arg(leds[i]) : name;
        p.setPen(selected ? text : muted);
        p.drawText(QRectF(c.x() + 9, c.y() - 20, 130, 16), Qt::AlignLeft | Qt::AlignVCenter, label);
    }
}
