// SPDX-License-Identifier: GPL-2.0-or-later

#include "ActionMedia.h"
#include "ActionDetail.h"
#include "ActionMediaGpu.h"

#include <QElapsedTimer>
#include <QFont>
#include <QFontInfo>
#include <QFontMetrics>
#include <QImage>
#include <QImageReader>
#include <QPainter>
#include <QString>

#include <cmath>
#include <unordered_map>
#include <vector>

namespace Action
{
namespace
{
struct MediaFrames
{
    std::vector<QImage> frames;
    std::vector<int> delays_ms;
    int total_ms = 0;
    QElapsedTimer missing; /* since it could not be read; tried again now and then */
};
} // namespace

static std::unordered_map<std::string, MediaFrames> g_image_cache;
static std::unordered_map<std::string, QImage> g_text_cache;

/* The picture for the clip and moment that were asked for last: every LED looks at the same one. */
static QImage g_prepared_frame;
static int g_prepared_ms = -1;
static std::string g_prepared_key;

/* Room lights are few: larger pictures only cost memory, a long GIF gigabytes of it. */
static constexpr int kLongestSide = 1024;
static constexpr int kLongestSideMoving = 256;

static QSize LoadSize(const QImageReader& reader, bool moving)
{
    const int most = moving ? kLongestSideMoving : kLongestSide;
    const QSize size = reader.size();
    return size.width() > most || size.height() > most ? size.scaled(most, most, Qt::KeepAspectRatio) : size;
}

static const MediaFrames& LoadImageOrGif(const std::string& path)
{
    MediaFrames& media = g_image_cache[path];
    if(!media.frames.empty() || (media.missing.isValid() && media.missing.elapsed() < 2000))
    {
        return media;
    }

    QImageReader reader(QString::fromStdString(path));
    reader.setAutoTransform(true);
    const bool moving = reader.supportsAnimation() && reader.imageCount() > 1;
    const QSize size = LoadSize(reader, moving);
    while(true)
    {
        if(size.isValid())
        {
            reader.setScaledSize(size);
        }
        const QImage frame = reader.read();
        if(frame.isNull())
        {
            break;
        }
        const int delay = moving && reader.nextImageDelay() > 0 ? reader.nextImageDelay() : 100;
        media.frames.push_back(frame.convertToFormat(QImage::Format_ARGB32));
        media.delays_ms.push_back(delay);
        media.total_ms += delay;
        if(!moving)
        {
            break;
        }
    }
    if(media.frames.empty())
    {
        media.missing.start();
    }
    return media;
}

static QFont LedMarqueeFont()
{
    QFont font(QStringLiteral("Consolas"));
    if(!QFontInfo(font).exactMatch())
    {
        font = QFont(QStringLiteral("Courier New"));
    }
    if(!QFontInfo(font).exactMatch())
    {
        font = QFont(QStringLiteral("monospace"));
    }
    font.setBold(true);
    font.setStyleStrategy(QFont::NoAntialias);
    font.setPixelSize(12);
    return font;
}

/** All that a clip's picture depends on, but the time. */
static std::string MediaKey(const Clip& clip)
{
    return clip.effect_id == "media_text"
        ? "text|" + std::to_string(clip.color) + (clip.media_scroll ? "|s|" : "|n|") + clip.media_text
        : "img|" + clip.media_path;
}

static QImage RasterizeText(const Clip& clip)
{
    if(clip.media_text.empty())
    {
        return QImage();
    }

    const std::string key = MediaKey(clip);
    const std::unordered_map<std::string, QImage>::const_iterator it = g_text_cache.find(key);
    if(it != g_text_cache.end())
    {
        return it->second;
    }

    const QString text = QString::fromStdString(clip.media_text);
    const QFont font = LedMarqueeFont();
    const QFontMetrics fm(font);
    const int pad = 1;
    const int tw = std::max(4, fm.horizontalAdvance(text) + pad * 2);
    const int th = std::max(4, fm.height() + pad * 2);
    const int gap = clip.media_scroll ? std::max(th, fm.horizontalAdvance(QLatin1Char('M'))) : 0;
    const int canvas_w = tw + gap;
    QImage img(canvas_w, th, QImage::Format_ARGB32);
    img.fill(qRgba(0, 0, 0, 0));
    QPainter p(&img);
    p.setRenderHint(QPainter::TextAntialiasing, false);
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setFont(font);
    p.setPen(QColor(RGBGetRValue(clip.color), RGBGetGValue(clip.color), RGBGetBValue(clip.color)));
    p.drawText(pad, pad + fm.ascent(), text);
    p.end();

    for(int y = 0; y < img.height(); ++y)
    {
        QRgb* line = reinterpret_cast<QRgb*>(img.scanLine(y));
        for(int x = 0; x < img.width(); ++x)
        {
            const int a = qAlpha(line[x]);
            if(a >= 96)
            {
                line[x] = qRgba(qRed(line[x]), qGreen(line[x]), qBlue(line[x]), 255);
            }
            else
            {
                line[x] = qRgba(0, 0, 0, 0);
            }
        }
    }

    if(g_text_cache.size() >= 64) /* a colour or a text that is being edited */
    {
        g_text_cache.clear();
    }
    g_text_cache[key] = img;
    return img;
}

static QImage FrameForTime(const MediaFrames& media, int elapsed_ms)
{
    if(media.frames.empty())
    {
        return QImage();
    }
    int left = elapsed_ms % media.total_ms;
    for(size_t i = 0; i < media.frames.size(); ++i)
    {
        left -= media.delays_ms[i];
        if(left < 0)
        {
            return media.frames[i];
        }
    }
    return media.frames.back();
}

static void ScrollPhase(const Clip& clip, int local_ms, float* du, float* dv)
{
    if(!du || !dv)
    {
        return;
    }
    *du = 0.0f;
    *dv = 0.0f;
    // Continuous anim clock when playing forever/while_active (same as .fx time_ms).
    const int anim_ms = GpuAnimMsOr(local_ms);
    const int elapsed = std::max(0, anim_ms - clip.start_ms);
    const float speed = std::max(0.05f, clip.speed);
    const float period = std::max(50.0f, (float)std::max(1, clip.period_ms) / speed);
    const float phase = (float)elapsed / period;
    switch(clip.direction)
    {
        case Direction::Left:
        case Direction::NegX:
            *du = phase;
            break;
        case Direction::Right:
        case Direction::PosX:
            *du = -phase;
            break;
        case Direction::Up:
        case Direction::PosY:
            *dv = -phase;
            break;
        case Direction::Down:
        case Direction::NegY:
            *dv = phase;
            break;
        case Direction::Forward:
        case Direction::Back:
        case Direction::PosZ:
        case Direction::NegZ:
            *du = phase;
            break;
    }
    if(clip.reverse)
    {
        *du = -*du;
        *dv = -*dv;
    }
}

/** Map device UV → texture UV (marquee uses an aspect-correct scroll window). */
static void MapSampleUv(const Clip& clip,
                        const QImage& img,
                        float u,
                        float v,
                        float uv_aspect,
                        int local_ms,
                        float* out_u,
                        float* out_v)
{
    float su = std::clamp(u, 0.0f, 1.0f);
    float sv = std::clamp(v, 0.0f, 1.0f);

    const bool text_marquee = clip.effect_id == "media_text" && clip.media_scroll;
    if(text_marquee)
    {
        const float img_aspect = (float)img.width() / (float)img.height();
        const float device_aspect = std::max(0.25f, uv_aspect);
        float window = device_aspect / std::max(0.25f, img_aspect);
        window = std::clamp(window, 0.06f, 1.0f);
        su *= window;
    }

    if(clip.media_scroll)
    {
        float du = 0.0f;
        float dv = 0.0f;
        ScrollPhase(clip, local_ms, &du, &dv);
        su = su + du - std::floor(su + du);
        sv = sv + dv - std::floor(sv + dv);
    }

    *out_u = su;
    *out_v = sv;
}

static int UvToX(const QImage& img, float u)
{
    const int w = img.width();
    return std::clamp((int)std::lround(std::clamp(u, 0.0f, 1.0f) * (float)(w - 1)), 0, w - 1);
}

static int UvToY(const QImage& img, float v)
{
    const int h = img.height();
    return std::clamp((int)std::lround((1.0f - std::clamp(v, 0.0f, 1.0f)) * (float)(h - 1)), 0, h - 1);
}

static RGBColor SampleNearestAlpha(const QImage& img, float u, float v, bool* out_lit)
{
    if(out_lit)
    {
        *out_lit = false;
    }
    if(img.isNull() || img.width() < 1 || img.height() < 1)
    {
        return 0;
    }
    const QRgb px = img.pixel(UvToX(img, u), UvToY(img, v));
    if(qAlpha(px) < 16)
    {
        return 0;
    }
    if(out_lit)
    {
        *out_lit = true;
    }
    return ToRGBColor(qRed(px), qGreen(px), qBlue(px));
}

/** Project a whole image column onto one LED (1D strips) — keeps shapes/words readable. */
static RGBColor SampleColumnReduce(const QImage& img, float u, bool* out_lit)
{
    if(out_lit)
    {
        *out_lit = false;
    }
    if(img.isNull() || img.width() < 1 || img.height() < 1)
    {
        return 0;
    }
    const int x = UvToX(img, u);
    int best_score = -1;
    QRgb best = 0;
    for(int y = 0; y < img.height(); ++y)
    {
        const QRgb px = img.pixel(x, y);
        const int a = qAlpha(px);
        if(a < 16)
        {
            continue;
        }
        const int score = a * 3 + qRed(px) + qGreen(px) + qBlue(px);
        if(score > best_score)
        {
            best_score = score;
            best = px;
        }
    }
    if(best_score < 0)
    {
        return 0;
    }
    if(out_lit)
    {
        *out_lit = true;
    }
    return ToRGBColor(qRed(best), qGreen(best), qBlue(best));
}

bool IsMediaEffect(const std::string& effect_id)
{
    return effect_id == "media_image"
        || effect_id == "media_gif"
        || effect_id == "media_text";
}

bool IsMediaClip(const Clip& clip)
{
    return IsMediaEffect(clip.effect_id);
}

void InvalidateMediaCache()
{
    g_image_cache.clear();
    g_text_cache.clear();
    g_prepared_frame = QImage();
    g_prepared_key.clear();
}

bool PrepareMediaForClip(const Clip& clip, int local_ms)
{
    const int anim_ms = GpuAnimMsOr(local_ms);
    const std::string key = MediaKey(clip);
    if(g_prepared_ms != anim_ms || g_prepared_key != key)
    {
        g_prepared_ms = anim_ms;
        g_prepared_key = key;
        g_prepared_frame = clip.effect_id == "media_text"
            ? RasterizeText(clip)
            : FrameForTime(LoadImageOrGif(clip.media_path), std::max(0, anim_ms - clip.start_ms));
    }
    return !g_prepared_frame.isNull();
}

bool EvaluateMediaAtUv(const Clip& clip,
                       int local_ms,
                       float nx,
                       float ny,
                       RGBColor* out_color,
                       float* out_intensity,
                       bool collapse_v,
                       float uv_aspect)
{
    if(local_ms < clip.start_ms || local_ms >= clip.end_ms || clip.end_ms <= clip.start_ms)
    {
        return false;
    }

    float u = std::clamp(nx, 0.0f, 1.0f);
    float v = std::clamp(ny, 0.0f, 1.0f);
    ApplyClipUvTransform(clip, &u, &v);

    RGBColor color = 0;
    bool lit = false;

    const int anim_ms = GpuAnimMsOr(local_ms);
    if(!PrepareMediaForClip(clip, local_ms))
    {
        return false;
    }

    float su = u;
    float sv = v;
    MapSampleUv(clip, g_prepared_frame, u, v, uv_aspect, anim_ms, &su, &sv);

    color = collapse_v ? SampleColumnReduce(g_prepared_frame, su, &lit)
                       : SampleNearestAlpha(g_prepared_frame, su, sv, &lit);
    if(!lit)
    {
        return false;
    }

    float intensity = std::clamp(clip.intensity, 0.0f, 1.0f);
    ModulateClipIntensity(clip, ClipSpanProgress(clip, local_ms), ClipPeriodProgress(clip, local_ms), &intensity);

    if(out_color)
    {
        *out_color = detail::ScaleIntensity(color, intensity);
    }
    if(out_intensity)
    {
        *out_intensity = intensity;
    }
    return true;
}

MediaPlane::MediaPlane(float min_x, float max_x, float min_y, float max_y, float min_z, float max_z)
    : low_{min_x, min_y, min_z}, span_{max_x - min_x, max_y - min_y, max_z - min_z}
{
    flat_ = std::max(1e-5f, std::sqrt(span_[0] * span_[0] + span_[1] * span_[1] + span_[2] * span_[2])) * 0.02f;
    int order[3] = {0, 1, 2}; /* longest first */
    if(span_[order[1]] > span_[order[0]]) { std::swap(order[0], order[1]); }
    if(span_[order[2]] > span_[order[1]]) { std::swap(order[1], order[2]); }
    if(span_[order[1]] > span_[order[0]]) { std::swap(order[0], order[1]); }
    if(order[1] == 0)
    {
        std::swap(order[0], order[1]);
    }
    across_ = order[0];
    up_     = order[1];
}

MediaPoint MediaPlane::At(float x, float y, float z) const
{
    const float p[3] = {x, y, z};
    const auto place = [&](int axis) -> float {
        return span_[axis] > flat_ ? std::clamp((p[axis] - low_[axis]) / span_[axis], 0.0f, 1.0f) : 0.5f;
    };
    MediaPoint at;
    at.column = span_[up_] <= flat_;
    at.u      = place(across_);
    at.v      = place(up_);
    at.aspect = at.column ? 1.0f : std::max(flat_, span_[across_]) / std::max(flat_, span_[up_]);
    return at;
}

MediaPoint MediaPointOnStrip(float axis01)
{
    MediaPoint at;
    at.u      = std::clamp(axis01, 0.0f, 1.0f);
    at.aspect = 8.0f;
    at.column = true;
    return at;
}

bool AskMedia(const Clip& clip, int local_ms, const std::vector<MediaPoint>& points, EffectGpu::Output& output)
{
    if(!PrepareMediaForClip(clip, local_ms))
    {
        return false;
    }
    const int anim_ms = GpuAnimMsOr(local_ms);
    std::vector<MediaPoint> mapped = points;
    for(MediaPoint& at : mapped)
    {
        ApplyClipUvTransform(clip, &at.u, &at.v);
        MapSampleUv(clip, g_prepared_frame, at.u, at.v, at.aspect, anim_ms, &at.u, &at.v);
    }
    return media_gpu::Ask(g_prepared_frame, mapped, output);
}

} // namespace Action
