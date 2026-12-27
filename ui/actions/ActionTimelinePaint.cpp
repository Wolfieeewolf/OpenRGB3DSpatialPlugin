// SPDX-License-Identifier: GPL-2.0-or-later

#include "ActionTimelineWidget.h"
#include "ControllerLayout3D.h"
#include "DeviceLedSender.h"
#include "gpu/EffectGpu.h"
#include "ActionMedia.h"
#include "ActionScript.h"
#include "PluginTheme.h"

#include <QElapsedTimer>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>

static QColor RgbToQColor(RGBColor c)
{
    return QColor(RGBGetRValue(c), RGBGetGValue(c), RGBGetBValue(c));
}

static quint32 MixHash(quint32 h, quint32 v)
{
    h ^= v;
    h *= 16777619u;
    return h;
}

static quint32 HashFloatBits(quint32 h, float v)
{
    quint32 bits = 0;
    static_assert(sizeof(bits) == sizeof(v), "float size");
    std::memcpy(&bits, &v, sizeof(bits));
    return MixHash(h, bits);
}

static quint32 HashText(quint32 h, const std::string& text)
{
    for(char c : text)
    {
        h = MixHash(h, (quint32)(unsigned char)c);
    }
    return MixHash(h, (quint32)text.size());
}

/** Everything of a clip that its picture shows. */
static quint32 HashClipLook(const Action::Clip& clip)
{
    quint32 h = 2166136261u;
    for(float v : {clip.speed, clip.intensity, clip.min_intensity, clip.max_intensity, clip.pulse_length,
                   clip.origin_offset_x, clip.origin_offset_y, clip.origin_offset_z, clip.effect_size,
                   clip.axis_yaw_deg, clip.axis_pitch_deg})
    {
        h = HashFloatBits(h, v);
    }
    for(quint32 v : {(quint32)clip.start_ms, (quint32)clip.end_ms, (quint32)clip.period_ms, (quint32)clip.color,
                     (quint32)clip.color_from, (quint32)clip.color_to, (quint32)clip.direction, (quint32)clip.axis_space,
                     (quint32)clip.axis_mode, (quint32)clip.play_bounds, (quint32)clip.reverse, (quint32)clip.flip_h,
                     (quint32)clip.flip_v, (quint32)clip.rotate_quarters, (quint32)clip.media_scroll,
                     (quint32)clip.motion_linear})
    {
        h = MixHash(h, v);
    }
    for(const auto& [key, value] : clip.settings)
    {
        h = HashFloatBits(HashText(h, key), value);
    }
    h = HashText(h, clip.origin_ref);
    h = HashText(h, clip.media_path);
    h = HashText(h, clip.media_text);
    for(const Action::GradientStop& s : clip.gradient)
    {
        h = MixHash(HashFloatBits(h, s.pos), (quint32)s.color);
    }
    for(const std::vector<Action::CurvePoint>* curve : {&clip.intensity_curve, &clip.period_curve})
    {
        h = MixHash(h, (quint32)curve->size());
        for(const Action::CurvePoint& s : *curve)
        {
            h = HashFloatBits(HashFloatBits(h, s.pos), s.value);
        }
    }
    for(const Action::MotionKey& k : clip.motion)
    {
        for(float v : {k.at, k.offset_x, k.offset_y, k.offset_z, k.size, k.yaw_deg, k.pitch_deg})
        {
            h = HashFloatBits(h, v);
        }
    }
    return h;
}

const Action::ApplySpatialContext* ActionTimelineWidget::room() const
{
    return room_bounds_.has_world_bounds ? &room_bounds_ : nullptr;
}

QImage ActionTimelineWidget::drawFieldThumb(const ThumbRequest& req) const
{
    const int rows = (int)req.points.lights;
    QImage img(req.width, rows, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::black);

    constexpr int kMostMoments = 8;
    static EffectGpu::Output outputs[kMostMoments];
    const int moments = std::clamp(req.width, 4, kMostMoments);
    const int dur = std::max(1, req.clip.end_ms - req.clip.start_ms);
    std::vector<int> asked;
    if(!Action::field::Prepare(Action::script::FileId(req.clip)) && EffectGpu::TakeSkipped())
    {
        return QImage(); /* its shader is still compiling */
    }
    for(int k = 0; k < moments; ++k)
    {
        const int ms = std::min(req.clip.start_ms + (int)std::lround(k * (double)dur / (moments - 1)), req.clip.end_ms - 1);
        /* Motion keys: each moment shows the clip where it is then. */
        Action::Clip at = req.clip;
        Action::ApplyClipMotion(&at, ms);
        Action::BindClipOrigin(at, room());
        if(!Action::field::Ask(at, ms, req.points, outputs[k]))
        {
            break;
        }
        asked.push_back(ms);
    }

    for(int k = 0; k < (int)asked.size(); ++k)
    {
        QByteArray rgba = outputs[k].Take();
        if(rgba.size() != (qsizetype)rows * 4)
        {
            if(EffectGpu::TakeSkipped())
            {
                return QImage();
            }
            break;
        }
        Action::field::Colour(req.clip, &rgba);
        float intensity = std::clamp(req.clip.intensity, 0.0f, 1.0f);
        Action::ModulateClipIntensity(req.clip, Action::ClipSpanProgress(req.clip, asked[(size_t)k]),
                                      Action::ClipPeriodProgress(req.clip, asked[(size_t)k]), &intensity);
        const float level = std::clamp(intensity, 0.0f, 1.0f);
        const int x0 = (k * req.width) / moments;
        const int x1 = ((k + 1) * req.width) / moments;
        for(int row = 0; row < rows; ++row)
        {
            const uchar* const from = reinterpret_cast<const uchar*>(rgba.constData()) + row * 4;
            const QColor pixel((int)std::lround(from[0] * level), (int)std::lround(from[1] * level),
                               (int)std::lround(from[2] * level));
            for(int x = x0; x < x1; ++x)
            {
                img.setPixelColor(x, row, pixel);
            }
        }
    }
    return img;
}

void ActionTimelineWidget::pumpThumbQueue()
{
    thumb_pump_scheduled_ = false;
    // Spend a short budget filling thumbs without freezing the UI thread.
    QElapsedTimer budget;
    budget.start();
    constexpr qint64 kBudgetMs = 12;
    bool any = false;
    bool compiling = false;
    while(!thumb_queue_.isEmpty() && !compiling && budget.elapsed() < kBudgetMs)
    {
        ThumbRequest req = thumb_queue_.takeFirst();
        const QImage thumb = drawFieldThumb(req);
        compiling = thumb.isNull();
        if(compiling)
        {
            thumb_queue_.push_back(std::move(req));
        }
        else
        {
            thumbs_.insert(req.key, thumb);
            any = true;
        }
    }
    if(any)
    {
        content_dirty_ = true;
        update();
    }
    scheduleThumbPump(compiling ? 100 : 0);
}

void ActionTimelineWidget::scheduleThumbPump(int delay_ms)
{
    if(!thumb_queue_.isEmpty() && !thumb_pump_scheduled_)
    {
        thumb_pump_scheduled_ = true;
        QTimer::singleShot(delay_ms, this, &ActionTimelineWidget::pumpThumbQueue);
    }
}

/** The lights of a clip's row: where they are for it, sorted along its direction. */
struct ActionTimelineWidget::ClipLights : Action::TargetLights
{
    std::vector<int>   order; /* empty = no lights known: an even strip of `count` */
    int                count = 1;
};

ActionTimelineWidget::ClipLights ActionTimelineWidget::lightsOf(const PaintClip& pc, const Action::Clip& clip) const
{
    ClipLights lights;
    if(pc.single_led_row)
    {
        return lights;
    }
    if(transforms_ && !DeviceLedSender::IsPaused()) /* paused: OpenRGB may be freeing the devices */
    {
        static_cast<Action::TargetLights&>(lights) = Action::LightsOfTarget(
            pack_, pack_.tracks[(size_t)pc.track].target, clip, *transforms_, zone_manager_, room());
    }
    lights.order.resize(lights.axes.size());
    std::iota(lights.order.begin(), lights.order.end(), 0);
    std::stable_sort(lights.order.begin(), lights.order.end(),
                     [&](int a, int b) { return lights.axes[(size_t)a] < lights.axes[(size_t)b]; });
    lights.count = !lights.order.empty() ? (int)lights.order.size() : (pc.led_count > 1 ? pc.led_count : 24);
    return lights;
}

/** Which lights get a row of the picture: odd steps, so a pattern on every other light still shows. */
static int LightStep(int lights, int max_rows)
{
    const int step = (lights + max_rows - 1) / max_rows;
    return step > 1 && step % 2 == 0 ? step + 1 : step;
}

Action::field::Points ActionTimelineWidget::fieldPoints(const PaintClip& pc, const Action::Clip& clip, int max_rows) const
{
    const ClipLights lights = lightsOf(pc, clip);
    Action::field::Points points;
    points.box = lights.box;
    for(int slot = 0; slot < lights.count; slot += LightStep(lights.count, max_rows))
    {
        const int index = pc.single_led_row ? pc.led_index : slot;
        const int count = pc.single_led_row ? pc.led_count : lights.count;
        float nx = count <= 1 ? 0.5f : (float)index / (float)(count - 1);
        float ny = 0.45f + 0.1f * nx;
        float nz = 0.5f;
        if(!lights.order.empty())
        {
            const size_t light = (size_t)lights.order[(size_t)slot];
            nx = lights.nx[light];
            ny = lights.ny[light];
            nz = lights.nz[light];
        }
        Action::ApplyClipUvTransform(clip, &nx, &ny);
        points.xyz.insert(points.xyz.end(), {nx, ny, nz});
        ++points.lights;
    }
    return points;
}

QImage ActionTimelineWidget::drawScriptThumb(const PaintClip& pc, const Action::Clip& clip, int width, int max_rows) const
{
    ClipLights lights = lightsOf(pc, clip);
    const int step = LightStep(lights.count, max_rows);
    const int rows = (lights.count + step - 1) / step;
    const int dur = std::max(1, clip.end_ms - clip.start_ms);
    const bool media = Action::IsMediaClip(clip);
    const bool world = media || Action::script::UsesWorld(Action::script::FileId(clip));
    QImage img(width, rows, QImage::Format_ARGB32_Premultiplied);
    Action::Clip now = clip;

    auto light_color = [&](int slot, int ms) {
        RGBColor color = 0;
        float intensity = 0.0f;
        bool lit = false;
        if(pc.single_led_row)
        {
            /* This light's place among its neighbours, so wipes match the real row. */
            lit = Action::EvaluateClipAtLed(now, ms, pc.led_index, pc.led_count, &color, &intensity);
        }
        else if(lights.order.empty())
        {
            const float axis = lights.count <= 1 ? 0.5f : (float)slot / (float)(lights.count - 1);
            lit = world || now.play_bounds == Action::PlayBounds::RoomBox
                ? Action::EvaluateClipAtAxis(now, ms, axis, slot, &color, &intensity)
                : Action::EvaluateClipAtLed(now, ms, slot, lights.count, &color, &intensity);
        }
        else
        {
            const size_t light = (size_t)lights.order[(size_t)slot];
            lit = world
                ? Action::EvaluateClipAtWorld(now, ms, lights.nx[light], lights.ny[light], lights.nz[light],
                                              0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 1.0f, lights.seeds[light], &color, &intensity)
                : Action::EvaluateClipAtAxis(now, ms, lights.axes[light], lights.seeds[light], &color, &intensity);
        }
        return lit && intensity >= 0.02f ? RgbToQColor(color) : QColor(0, 0, 0);
    };

    const int media_step = std::max(1, width / 6);
    const int axis_step = std::max(1, width / 12);
    for(int x = 0; x < width; ++x)
    {
        const double t = width <= 1 ? 0.0 : (double)x / (width - 1);
        const int ms = std::min(clip.start_ms + (int)std::lround(t * dur), clip.end_ms - 1);
        /* Motion keys: each column plays the clip where it is then. A dozen looks at where the
           lights are along its axis is plenty; their order stays put. */
        if(!clip.motion.empty())
        {
            Action::ApplyClipMotion(&now, ms);
            if(!world && !lights.order.empty() && x % axis_step == 0)
            {
                lights.axes = lightsOf(pc, now).axes;
            }
        }
        if(x == 0 || !clip.motion.empty())
        {
            Action::BindClipOrigin(now, room());
        }
        if(media && x % media_step == 0)
        {
            Action::PrepareMediaForClip(now, ms);
        }
        for(int row = 0; row < rows; ++row)
        {
            const int slot = row * step;
            QColor color = light_color(slot, ms);
            /* A row that stands for several lights shows two of them in turn, so an on / off
               pattern doesn't turn into one solid colour. */
            if(step > 1 && slot + 1 < lights.count && ((x + row) & 1) == 0)
            {
                color = light_color(slot + 1, ms);
            }
            img.setPixelColor(x, row, color);
        }
    }
    return img;
}

void ActionTimelineWidget::paintClipLights(QPainter& p, const QRect& br, const PaintClip& pc, const Action::Clip& clip)
{
    const bool field = Action::field::Uses(Action::script::FileId(clip));
    const int width = std::min(br.width(), field ? 32 : 96);
    const int max_rows = pc.single_led_row ? 1 : std::clamp(br.height(), 2, field ? 8 : 16);
    const QString key = QStringLiteral("%1|%2|%3|%4|%5|%6|%7|%8|%9")
        .arg(QString::fromStdString(Action::script::FileId(clip)), TargetKey(pack_.tracks[(size_t)pc.track].target))
        .arg(width)
        .arg(max_rows)
        .arg(pc.single_led_row ? pc.led_index : -1)
        .arg(pc.led_count)
        .arg(HashClipLook(clip), 0, 16)
        .arg(ControllerLayout3D::LayoutRevision())
        .arg(DeviceLedSender::IsPaused() ? 1 : 0);
    thumbs_in_use_.insert(key);
    QHash<QString, QImage>::const_iterator thumb = thumbs_.constFind(key);
    if(thumb == thumbs_.cend())
    {
        if(field)
        {
            /* The same fields that light the LEDs draw these, a few at a time after this paint. */
            p.fillRect(br, Qt::black);
            const bool waiting = std::any_of(thumb_queue_.begin(), thumb_queue_.end(),
                                             [&](const ThumbRequest& req) { return req.key == key; });
            if(!waiting)
            {
                thumb_queue_.push_back({key, clip, fieldPoints(pc, clip, max_rows), width});
            }
            return;
        }
        thumb = thumbs_.insert(key, drawScriptThumb(pc, clip, width, max_rows));
    }
    p.setRenderHint(QPainter::SmoothPixmapTransform, false);
    p.drawImage(br, thumb.value());
}

/** Guide line only: the picture under it already has the curve in it. */
static void PaintIntensityCurve(QPainter& p, const QRect& br, const Action::Clip& clip)
{
    if(clip.intensity_curve.empty() || br.width() < 4)
    {
        return;
    }
    const int steps = std::max(8, br.width());
    QPolygon line;
    line.reserve(steps);
    for(int i = 0; i < steps; ++i)
    {
        const float level = std::clamp(Action::SampleCurve(clip.intensity_curve, (i + 0.5f) / (float)steps), 0.0f, 1.0f);
        line << QPoint(br.left() + (i * br.width()) / steps, br.bottom() - (int)std::lround(level * (br.height() - 1)));
    }
    p.setPen(QPen(QColor(255, 255, 255, 180), 1));
    p.setBrush(Qt::NoBrush);
    p.drawPolyline(line);
}

static QColor MixColor(const QColor& a, const QColor& b, double t)
{
    return QColor((int)std::lround(a.red() + (b.red() - a.red()) * t),
                  (int)std::lround(a.green() + (b.green() - a.green()) * t),
                  (int)std::lround(a.blue() + (b.blue() - a.blue()) * t));
}

static QString FormatRulerTime(int ms, int step_ms)
{
    const int decimals = step_ms >= 1000 ? 0 : (step_ms % 100 == 0 ? 1 : 2);
    QString text = QString::number(ms / 1000.0, 'f', decimals);
    if(text.contains(QLatin1Char('.')))
    {
        while(text.endsWith(QLatin1Char('0')))
        {
            text.chop(1);
        }
        if(text.endsWith(QLatin1Char('.')))
        {
            text.chop(1);
        }
    }
    return text + QStringLiteral("s");
}

static const QColor kPlayheadColor(235, 80, 80);
static const QColor kMarkerColor(250, 190, 60);

void ActionTimelineWidget::paintClipVisual(QPainter& p, const QRect& br, const PaintClip& pc, bool selected)
{
    Action::Clip sample = *pc.clip;
    Action::EnsureClipGradient(&sample);

    /* Rounded card: the LED preview is clipped to the card shape, the frame drawn on top. */
    const qreal radius = std::min({5.0, br.height() / 3.0, br.width() / 2.0});
    QPainterPath shape;
    shape.addRoundedRect(QRectF(br), radius, radius);

    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setClipPath(shape, Qt::IntersectClip);
    p.setRenderHint(QPainter::Antialiasing, false);
    paintClipLights(p, br, pc, sample);

    const bool is_text = sample.effect_id == "media_text";
    if(is_text && br.width() > 32)
    {
        /* The words themselves, for when the lights are few or dark mid-scroll. */
        const QString label = sample.media_text.empty() ? QStringLiteral("(no text)")
                                                        : QString::fromStdString(sample.media_text);
        p.setPen(QColor(20, 20, 24, 180));
        p.drawText(br.adjusted(5, 1, -3, 1), Qt::AlignLeft | Qt::AlignVCenter, label);
        p.setPen(QColor(240, 230, 160, 220));
        p.drawText(br.adjusted(4, 0, -4, 0), Qt::AlignLeft | Qt::AlignVCenter, label);
    }

    const int grip = std::clamp(br.width() / 10, 2, 3);
    p.fillRect(br.left(), br.top(), grip, br.height(), QColor(255, 255, 255, 28));
    p.fillRect(br.right() - grip + 1, br.top(), grip, br.height(), QColor(255, 255, 255, 28));

    PaintIntensityCurve(p, br, sample);

    /* Name tag on a soft dark pill so it reads over bright effects. */
    if(!is_text && br.width() >= 46 && br.height() >= 14)
    {
        QFont font = p.font();
        font.setPointSizeF(std::max(6.5, font.pointSizeF() - 0.5));
        font.setBold(true);
        p.setFont(font);
        const QFontMetrics fm(font);
        const QString name = fm.elidedText(effectDisplayName(sample), Qt::ElideRight, br.width() - 14);
        const QRect pill(br.left() + 5, br.top() + (br.height() - fm.height()) / 2 - 1,
                         fm.horizontalAdvance(name) + 8, fm.height() + 2);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 120));
        p.drawRoundedRect(QRectF(pill), pill.height() / 2.0, pill.height() / 2.0);
        p.setPen(QColor(255, 255, 255, 235));
        p.drawText(pill, Qt::AlignCenter, name);
    }
    p.restore();

    PluginTheme::PaintCardFrame(p, QRectF(br), RgbToQColor(sample.color), selected, false, palette(), radius);
}

void ActionTimelineWidget::refreshContent(const QRect& view)
{
    const qreal scale = devicePixelRatioF();
    if(!content_dirty_ && content_rect_.contains(view) && content_.devicePixelRatio() == scale)
    {
        return;
    }
    content_dirty_ = false;
    /* What shows, and half as much again to each side for scrolling. */
    content_rect_ = view.adjusted(-view.width() / 2, -view.height() / 2, view.width() / 2, view.height() / 2) & rect();
    content_ = QPixmap(content_rect_.size() * scale);
    content_.setDevicePixelRatio(scale);

    thumb_queue_.clear();
    thumbs_in_use_.clear();
    QPainter p(&content_);
    p.setFont(font());
    p.translate(-content_rect_.topLeft());
    paintTimelineContent(p, content_rect_);
    if(thumbs_.size() > kMaxThumbs)
    {
        thumbs_.removeIf([this](QHash<QString, QImage>::iterator it) { return !thumbs_in_use_.contains(it.key()); });
    }
    scheduleThumbPump(0);
}

void ActionTimelineWidget::paintEvent(QPaintEvent* event)
{
    refreshContent((visibleRegion().boundingRect() | event->rect()) & rect());
    QPainter p(this);
    p.drawPixmap(content_rect_.topLeft(), content_);
    const QColor accent = PluginTheme::Accent(palette());

    /* Place-mode ghost. */
    if(!placing_effect_id_.isEmpty() && isRow(place_row_))
    {
        Action::Clip ghost;
        ghost.effect_id = placing_effect_id_.toStdString();
        ghost.start_ms = place_ms_;
        ghost.end_ms = std::min(duration_ms_, place_ms_ + 1000);
        const QRectF r(clipRect(place_row_, ghost));
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(PluginTheme::WithAlpha(accent, 60));
        p.drawRoundedRect(r, 5, 5);
        PluginTheme::PaintCardFrame(p, r, accent, false, true, palette());
        p.setPen(PluginTheme::WithAlpha(palette().color(QPalette::Text), 230));
        p.drawText(r.adjusted(8, 0, -6, 0), Qt::AlignVCenter | Qt::AlignLeft,
                   p.fontMetrics().elidedText(effectDisplayName(ghost), Qt::ElideRight, std::max(0, (int)r.width() - 14)));
        PluginTheme::PaintGuideLine(p, r.left(), kHeaderHeight, height(), PluginTheme::WithAlpha(accent, 160));
    }
    /* What the dragged edge or playhead stuck to. */
    if(drag_.guide_ms >= 0)
    {
        PluginTheme::PaintGuideLine(p, timeToX(drag_.guide_ms), 0, height(), PluginTheme::WithAlpha(accent, 230));
    }
    if(drag_.op == DragOp::Marquee)
    {
        const QRect box = QRect(drag_.press, drag_.box_to).normalized();
        p.fillRect(box, PluginTheme::WithAlpha(accent, 40));
        p.setPen(QPen(PluginTheme::WithAlpha(accent, 220), 1, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        p.drawRect(box.adjusted(0, 0, -1, -1));
    }

    /* Playhead: a line through the rows and a handle in the ruler. */
    const int px = timeToX(playhead_ms_);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(kPlayheadColor, 2));
    p.drawLine(px, kHeaderHeight - 6, px, height());
    p.setPen(Qt::NoPen);
    p.setBrush(kPlayheadColor);
    QPainterPath handle;
    handle.addRoundedRect(QRectF(px - 5, 2, 10, kHeaderHeight - 10), 2, 2);
    handle.moveTo(px - 5, kHeaderHeight - 9);
    handle.lineTo(px, kHeaderHeight - 3);
    handle.lineTo(px + 5, kHeaderHeight - 9);
    handle.closeSubpath();
    p.drawPath(handle.simplified());
}

/** Eye glyph for the live device view button. */
static void PaintEyeButton(QPainter& p, const QRect& r, const QColor& color)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    const QPointF c = QRectF(r).center();
    const double w = r.width() * 0.42;
    const double h = r.height() * 0.32;
    QPainterPath eye;
    eye.moveTo(c.x() - w, c.y());
    eye.quadTo(c.x(), c.y() - h * 2.0, c.x() + w, c.y());
    eye.quadTo(c.x(), c.y() + h * 2.0, c.x() - w, c.y());
    p.setPen(QPen(color, 1.3));
    p.setBrush(Qt::NoBrush);
    p.drawPath(eye);
    p.setPen(Qt::NoPen);
    p.setBrush(color);
    p.drawEllipse(c, h * 0.95, h * 0.95);
    p.restore();
}

/** "+N" chip in a clip's top-right corner: N other effects overlap it on a folded row. */
static void PaintStackBadge(QPainter& p, const QRect& r, int others)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    QFont f = p.font();
    f.setPixelSize(9);
    f.setBold(true);
    p.setFont(f);
    const QString text = QStringLiteral("+%1").arg(others);
    const int w = QFontMetrics(f).horizontalAdvance(text) + 6;
    const QRectF chip(r.right() - w - 2, r.top() + 2, w, 11);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 170));
    p.drawRoundedRect(chip, 3, 3);
    p.setPen(QColor(255, 255, 255, 230));
    p.drawText(chip, Qt::AlignCenter, text);
    p.restore();
}

void ActionTimelineWidget::PaintMotionKeys(QPainter& p, const QRect& r, const Action::Clip& clip)
{
    if(clip.motion.empty() || r.width() < kMinMotionSize || r.height() < kMinMotionSize)
    {
        return;
    }
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(QColor(20, 20, 20, 200), 1));
    p.setBrush(QColor(255, 255, 255, 235));
    const double s = MotionKeySize(r);
    for(const Action::MotionKey& k : clip.motion)
    {
        const QPointF c = MotionKeyCentre(r, k);
        p.drawPolygon(QPolygonF({c - QPointF(0, s), c + QPointF(s, 0), c + QPointF(0, s), c - QPointF(s, 0)}));
    }
    p.restore();
}

/** Small outlined gutter button (layer fold / mute / solo); filled when on. */
static void PaintLaneButton(QPainter& p, const QRect& r, const QString& label, bool on, const QColor& on_color,
                     const QPalette& pal)
{
    if(r.isEmpty())
    {
        return;
    }
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(on ? on_color : PluginTheme::Line(pal, 120, 120), 1));
    p.setBrush(on ? QBrush(PluginTheme::WithAlpha(on_color, 170)) : QBrush(Qt::NoBrush));
    p.drawRoundedRect(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5), 3, 3);
    QFont f = p.font();
    f.setPointSize(7);
    f.setBold(on);
    p.setFont(f);
    p.setPen(on ? QColor(255, 255, 255) : PluginTheme::WithAlpha(pal.color(QPalette::Text), 210));
    p.drawText(r, Qt::AlignCenter, label);
    p.restore();
}

/** One look at the time grid: which ticks show, and where. */
template<typename Draw>
static void EachMinorTick(int step, int minor, int duration_ms, const Draw& draw)
{
    for(int ms = minor; minor > 0 && ms <= duration_ms; ms += minor)
    {
        if(ms % step != 0)
        {
            draw(ms);
        }
    }
}

int ActionTimelineWidget::minorStepMs(int step) const
{
    const int minor = step % 5 == 0 && step >= 50 ? step / 5 : step / 2;
    return minor * pixels_per_second_ / 1000.0 >= 8.0 ? minor : 0;
}

void ActionTimelineWidget::paintRuler(QPainter& p, int end_x) const
{
    const QPalette pal = palette();
    const QColor text = pal.color(QPalette::Text);
    p.fillRect(kGutterWidth, 0, end_x - kGutterWidth, kHeaderHeight, pal.color(QPalette::Window));

    const int step = rulerStepMs();
    p.setPen(PluginTheme::Line(pal, 90, 90));
    EachMinorTick(step, minorStepMs(step), duration_ms_, [&](int ms) {
        p.drawLine(timeToX(ms), kHeaderHeight - 4, timeToX(ms), kHeaderHeight);
    });
    for(int ms = 0; ms <= duration_ms_; ms += step)
    {
        const int x = timeToX(ms);
        p.setPen(PluginTheme::Line(pal, 150, 150));
        p.drawLine(x, kHeaderHeight - 9, x, kHeaderHeight);
        p.setPen(PluginTheme::WithAlpha(text, 200));
        p.drawText(x + 3, kHeaderHeight - 10, FormatRulerTime(ms, step));
    }
    p.setPen(PluginTheme::WithAlpha(text, 170));
    p.drawText(8, kHeaderHeight - 8, QStringLiteral("Pack scope"));

    /* Markers: a flag, with its name when there is room. */
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    for(size_t i = 0; i < pack_.markers.size(); ++i)
    {
        const Action::Marker& m = pack_.markers[i];
        const int x = timeToX(m.ms);
        p.setPen(Qt::NoPen);
        p.setBrush(kMarkerColor);
        p.drawPolygon(QPolygonF({QPointF(x, kHeaderHeight - 1), QPointF(x - 4.5, kHeaderHeight - 8),
                                 QPointF(x + 4.5, kHeaderHeight - 8)}));
        const int next_x = i + 1 < pack_.markers.size() ? timeToX(pack_.markers[i + 1].ms) : width();
        const int space = next_x - x - 8;
        if(!m.label.empty() && space > 24)
        {
            p.setPen(kMarkerColor);
            p.drawText(QRect(x + 6, 0, space, kHeaderHeight - 10), Qt::AlignLeft | Qt::AlignBottom,
                       p.fontMetrics().elidedText(QString::fromStdString(m.label), Qt::ElideRight, space));
        }
    }
    p.restore();
    p.setPen(PluginTheme::Line(pal, 40, 46));
    p.drawLine(0, kHeaderHeight - 1, end_x, kHeaderHeight - 1);
}

void ActionTimelineWidget::paintRowGrid(QPainter& p, int row, int end_x) const
{
    const QPalette pal = palette();
    const int y = rowTop(row);
    const int h = rowHeightAt(row);
    const int step = rulerStepMs();
    p.setPen(PluginTheme::Line(pal, 16, 14));
    EachMinorTick(step, minorStepMs(step), duration_ms_, [&](int ms) {
        p.drawLine(timeToX(ms), y, timeToX(ms), y + h);
    });
    p.setPen(PluginTheme::Line(pal, 34, 30));
    for(int ms = step; ms <= duration_ms_; ms += step)
    {
        p.drawLine(timeToX(ms), y, timeToX(ms), y + h);
    }
    p.setPen(PluginTheme::Line(pal, 40, 46));
    p.drawLine(0, y + h - 1, end_x, y + h - 1);
    p.setPen(PluginTheme::WithAlpha(kMarkerColor, 70));
    for(const Action::Marker& m : pack_.markers)
    {
        p.drawLine(timeToX(m.ms), y, timeToX(m.ms), y + h);
    }

    const int track_index = trackIndexForRow(row);
    const int lanes = laneCountForTrack(track_index);
    const QRect area(kGutterWidth, y, end_x - kGutterWidth, h);
    if(drag_.op == DragOp::Move && drag_.moved && drag_.dest_row == row)
    {
        p.fillRect(drag_.dest_lane >= 0 ? LaneBand(area.adjusted(0, 3, 0, -3), lanes, drag_.dest_lane) : area,
                   PluginTheme::WithAlpha(PluginTheme::Accent(pal), 34));
    }
    if(lanes <= 1 || laneStackedFold(track_index))
    {
        return;
    }
    /* Layer lanes: thin stripes while folded, one full-height lane each when open. */
    for(int lane = 0; lane < lanes; ++lane)
    {
        const QRect band = LaneBand(area.adjusted(0, 3, 0, -3), lanes, lane);
        if(!Action::TrackLayerAudible(pack_.tracks[(size_t)track_index], lane))
        {
            p.fillRect(band, QColor(0, 0, 0, PluginTheme::IsDark(pal) ? 80 : 28));
        }
        if(lane > 0)
        {
            p.setPen(QPen(PluginTheme::Line(pal, 60, 70), 1, Qt::DotLine));
            p.drawLine(kGutterWidth, band.top() - 1, end_x, band.top() - 1);
        }
    }
}

/** Disclosure chevron: right when collapsed, down when open. */
static void PaintChevron(QPainter& p, const QPointF& c, bool open, const QColor& color)
{
    const QPolygonF shape = open ? QPolygonF({c + QPointF(-4, -2), c + QPointF(0, 2.5), c + QPointF(4, -2)})
                                 : QPolygonF({c + QPointF(-2, -4), c + QPointF(2.5, 0), c + QPointF(-2, 4)});
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(color, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPolyline(shape);
    p.restore();
}

void ActionTimelineWidget::paintRowGutter(QPainter& p, int row) const
{
    const QPalette pal = palette();
    const QColor text = pal.color(QPalette::Text);
    const QColor accent = PluginTheme::Accent(pal);
    const Row& r = visible_rows_[row];
    const int y = rowTop(row);
    const int h = rowHeightAt(row);
    if(selected_row_ == row)
    {
        p.fillRect(0, y, kGutterWidth, h - 1, MixColor(pal.color(QPalette::Window), accent, 0.28));
    }
    if(r.depth == 0 || r.target.kind == Action::TargetKind::SceneZone)
    {
        QColor tag(90, 140, 220);
        if(r.target.room_fx)
        {
            tag = QColor(200, 110, 230);
        }
        else if(r.target.kind == Action::TargetKind::All)
        {
            tag = QColor(220, 160, 60);
        }
        else if(r.target.kind == Action::TargetKind::SceneZone)
        {
            tag = QColor(120, 200, 140);
        }
        p.fillRect(0, y + 2, 3, h - 4, tag);
    }
    if(row == row_reorder_hover_ && row != row_reorder_from_)
    {
        p.fillRect(0, y, kGutterWidth, 2, accent);
    }
    if(r.expandable)
    {
        PaintChevron(p, QRectF(expandRect(row)).center(), r.expanded, PluginTheme::WithAlpha(text, 200));
    }
    int label_right = labelRight(row);
    const QRect eye = eyeRect(row);
    if(!eye.isEmpty())
    {
        label_right = eye.left() - 2;
        PaintEyeButton(p, eye, PluginTheme::WithAlpha(text, 170));
    }
    p.setPen(r.depth == 0 ? text : PluginTheme::WithAlpha(text, 185));
    const int label_left = labelLeft(r);
    const int label_width = std::max(10, label_right - label_left);
    p.drawText(label_left, y, label_width, kRowHeight, Qt::AlignVCenter | Qt::AlignLeft,
               p.fontMetrics().elidedText(r.label, Qt::ElideRight, label_width));

    const int track_index = trackIndexForRow(row);
    const int lanes = laneCountForTrack(track_index);
    if(lanes <= 1)
    {
        return;
    }
    const bool open = lanesOpen(track_index);
    PaintLaneButton(p, laneFoldRect(row), open ? QStringLiteral("Fold") : QStringLiteral("%1 layers").arg(lanes),
                    false, accent, pal);
    const Action::Track& track = pack_.tracks[(size_t)track_index];
    for(int lane = 0; open && lane < lanes; ++lane)
    {
        const Action::TrackLayer layer = lane < (int)track.layers.size() ? track.layers[(size_t)lane] : Action::TrackLayer{};
        const QString name = layer.name.empty() ? QStringLiteral("Layer %1").arg(lane + 1) : QString::fromStdString(layer.name);
        const QRect name_rect = laneNameRect(row, lane);
        p.save();
        QFont font = p.font();
        font.setPointSize(7);
        p.setFont(font);
        p.setPen(PluginTheme::WithAlpha(text, Action::TrackLayerAudible(track, lane) ? 200 : 110));
        p.drawText(name_rect, Qt::AlignVCenter | Qt::AlignRight,
                   p.fontMetrics().elidedText(name, Qt::ElideRight, name_rect.width() - 4));
        p.restore();
        PaintLaneButton(p, laneMuteRect(row, lane), QStringLiteral("M"), layer.muted, QColor(220, 70, 60), pal);
        PaintLaneButton(p, laneSoloRect(row, lane), QStringLiteral("S"), layer.solo, QColor(230, 170, 30), pal);
    }
}

void ActionTimelineWidget::paintRowClips(QPainter& p, int row, const QRect& area)
{
    /* A clip shows on every row it plays on; one being moved or pulled over rows is drawn after. */
    const bool dragged_apart = (drag_.op == DragOp::Move && drag_.moved) || drag_.op == DragOp::ResizeVertical;
    for(const PaintClip& pc : paintClipsForRow(row))
    {
        const QRect r = clipRectOnTrack(row, pc.track, *pc.clip);
        if(!r.intersects(area) || (dragged_apart && pc.track == drag_.track && pc.clip_index == drag_.clip))
        {
            continue;
        }
        const Action::Track& track = pack_.tracks[(size_t)pc.track];
        /* Muted layers (or layers outside a solo) stay visible but faded. */
        p.setOpacity(Action::TrackLayerAudible(track, pc.clip->layer) ? 1.0 : 0.35);
        paintClipVisual(p, r, pc, isClipSelected(pc.track, pc.clip_index));
        PaintMotionKeys(p, r, *pc.clip);
        if(laneStackedFold(pc.track) && r.width() >= 22 && r.height() >= 12)
        {
            /* How many other effects play under or over this one at some point. */
            const int others = (int)std::count_if(track.clips.begin(), track.clips.end(), [&](const Action::Clip& o) {
                return &o != pc.clip && o.start_ms < pc.clip->end_ms && pc.clip->start_ms < o.end_ms;
            });
            if(others > 0)
            {
                PaintStackBadge(p, r, others);
            }
        }
        p.setOpacity(1.0);
    }
}

void ActionTimelineWidget::paintDraggedClip(QPainter& p)
{
    if(drag_.op != DragOp::ResizeVertical && (drag_.op != DragOp::Move || !drag_.moved))
    {
        return;
    }
    const Action::Clip& clip = *clipAt(drag_.track, drag_.clip);
    PaintClip pc;
    pc.clip = &clip;
    pc.track = drag_.track;
    pc.clip_index = drag_.clip;
    if(drag_.op == DragOp::ResizeVertical)
    {
        /* One clip over all the rows it is pulled across. */
        const int from = std::min(drag_.span_from, drag_.span_to);
        const int to = std::max(drag_.span_from, drag_.span_to);
        QRect span = clipRect(from, clip);
        span.setBottom(rowTop(to + 1) - 4);
        pc.led_count = to - from + 1;
        p.setOpacity(0.88);
        paintClipVisual(p, span, pc, true);
        p.setOpacity(1.0);
        return;
    }
    /* A ghost where it came from, and the clip itself under the pointer. */
    Action::Clip origin = clip;
    origin.start_ms = drag_.origin_start;
    origin.end_ms = drag_.origin_end;
    const QRectF home = clipRectOnTrack(drag_.home_row, drag_.track, origin);
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);
    p.setBrush(PluginTheme::WithAlpha(palette().color(QPalette::Text), 18));
    p.drawRoundedRect(home, 5, 5);
    p.restore();
    PluginTheme::PaintCardFrame(p, home, RgbToQColor(clip.color), false, true, palette());

    const int height = kRowHeight - 6;
    const int top = std::clamp(drag_.float_y - drag_.grab_y, kHeaderHeight + 3, rowTop(visible_rows_.size()) - height - 3);
    const QRect live = clipRect(drag_.home_row, clip);
    p.setOpacity(0.92);
    paintClipVisual(p, QRect(live.x(), top, live.width(), height), pc, true);
    p.setOpacity(1.0);
}

void ActionTimelineWidget::paintTimelineContent(QPainter& p, const QRect& area)
{
    const QPalette pal = palette();
    const QColor base = pal.color(QPalette::Base);
    const QColor window = pal.color(QPalette::Window);
    const QColor text = pal.color(QPalette::Text);
    /* Rows alternate base and a slightly darker shade (no light-grey stripes in dark themes).
       Past the pack's end the timeline stops: a flat backdrop, no rows or grid. */
    const QColor black(0, 0, 0);
    const bool dark = PluginTheme::IsDark(pal);
    const QColor other_row = dark ? MixColor(base, black, 0.28) : MixColor(base, text, 0.045);
    const int end_x = std::min(width(), timeToX(duration_ms_));
    p.fillRect(area, dark ? MixColor(window, black, 0.35) : MixColor(window, text, 0.06));
    p.fillRect(0, 0, kGutterWidth, height(), window);

    QFont font = p.font();
    font.setPointSize(8);
    p.setFont(font);
    paintRuler(p, end_x);
    for(int row = 0; row < visible_rows_.size(); ++row)
    {
        const QRect band(0, rowTop(row), width(), rowHeightAt(row));
        if(band.intersects(area))
        {
            p.fillRect(kGutterWidth, band.y(), end_x - kGutterWidth, band.height(), row % 2 == 0 ? base : other_row);
            paintRowGrid(p, row, end_x);
            paintRowGutter(p, row);
            paintRowClips(p, row, area);
        }
    }
    p.setPen(QPen(PluginTheme::Line(pal, 150, 170), 2));
    p.drawLine(end_x - 1, 0, end_x - 1, rowTop(visible_rows_.size()));
    paintDraggedClip(p);
    p.setPen(QPen(PluginTheme::Line(pal, 90, 110), 1));
    p.drawLine(kGutterWidth, 0, kGutterWidth, height());
}
