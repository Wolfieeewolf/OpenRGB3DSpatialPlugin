// SPDX-License-Identifier: GPL-2.0-or-later

#include "Screens.h"
#include "DisplayPlane3D.h"
#include "DisplayPlaneManager.h"
#include "Geometry3DUtils.h"
#include "GridSpaceUtils.h"
#include "SpatialEffect3D.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <tuple>
#include <utility>

/* The sheet of pictures, as field.glsl reads it. A row for each screen: its picture, and then small ones in
   four rows of twelve, the first of now and the others of the past. */
static constexpr int kSharpEdge = GpuField::kScreenEdge;
static constexpr int kSoftEdge  = GpuField::kScreenSoftEdge;
static constexpr int kCells     = 12;
static constexpr int kPast      = kCells * (kSharpEdge / kSoftEdge) - 1;

static bool IsPrimarySource(const std::string& source_id)
{
    const std::vector<CaptureSourceInfo> sources = ScreenCaptureManager::Instance().GetAvailableSources();
    return std::any_of(sources.begin(), sources.end(), [&source_id](const CaptureSourceInfo& source) {
        return source.id == source_id && source.is_primary;
    });
}

DisplayPlane3D* Screens::PlaneNamed(const std::string& name)
{
    for(DisplayPlane3D* plane : DisplayPlaneManager::instance()->GetDisplayPlanes())
    {
        if(plane && plane->GetName() == name)
        {
            return plane;
        }
    }
    return nullptr;
}

void Screens::EnsureOne()
{
    DisplayPlane3D* main_display = nullptr;
    for(DisplayPlane3D* plane : DisplayPlaneManager::instance()->GetDisplayPlanes())
    {
        if(!plane)
        {
            continue;
        }
        if(displays.count(plane->GetName()) != 0)
        {
            return;
        }
        if(!main_display || (!IsPrimarySource(main_display->GetCaptureSourceId()) && IsPrimarySource(plane->GetCaptureSourceId())))
        {
            main_display = plane;
        }
    }
    if(main_display)
    {
        displays.emplace(main_display->GetName(), Display());
    }
}

const QImage& Screens::TestPicture()
{
    static QImage picture;
    if(picture.isNull())
    {
        constexpr int kEdge = 256;
        static const QColor kCorners[2][2] = {{QColor(230, 55, 55), QColor(55, 230, 70)},
                                              {QColor(240, 220, 45), QColor(60, 90, 240)}};
        picture = QImage(kEdge, kEdge, QImage::Format_RGBA8888);
        for(int y = 0; y < kEdge; ++y)
        {
            for(int x = 0; x < kEdge; ++x)
            {
                /* Darker towards the corners, so the brightness sliders have something to work on, and a dark
                   cross and rim. */
                const float u = std::fabs(2.0f * ((float)x + 0.5f) / kEdge - 1.0f);
                const float v = std::fabs(2.0f * ((float)y + 0.5f) / kEdge - 1.0f);
                const float t = std::clamp((std::hypot(u, v) - 0.18f) / 1.05f, 0.0f, 1.0f);
                const bool line = std::min(u, v) < 0.012f || std::max(u, v) > 0.98f;
                const float light = (1.0f - 0.62f * t * t * (3.0f - 2.0f * t)) * (line ? 0.2f : 1.0f);
                const QColor& corner = kCorners[y * 2 / kEdge][x * 2 / kEdge];
                picture.setPixel(x, y, qRgb((int)(light * corner.red()), (int)(light * corner.green()), (int)(light * corner.blue())));
            }
        }
    }
    return picture;
}

bool Screens::ShowsTestPicture(const std::string& name) const
{
    const std::map<std::string, Display>::const_iterator it = displays.find(name);
    return it != displays.end() && it->second.enabled && it->second.test_picture;
}

bool Screens::ShowsPreview(const std::string& name) const
{
    const std::map<std::string, Display>::const_iterator it = displays.find(name);
    return it != displays.end() && it->second.enabled && it->second.preview;
}

/** What of the picture is left without the black bars: 0..1, v up. */
static CaptureZone WithoutBars(const Screens::Display& display)
{
    CaptureZone part;
    part.u_min = display.bar_left / 100.0f;
    part.u_max = 1.0f - display.bar_right / 100.0f;
    part.v_min = display.bar_bottom / 100.0f;
    part.v_max = 1.0f - display.bar_top / 100.0f;
    return part;
}

/** Black and see-through outside the zones. */
static void KeepZones(QImage& picture, const CaptureZone& part, const std::vector<CaptureZone>& zones)
{
    const float du = (part.u_max - part.u_min) / (float)picture.width();
    const float dv = (part.v_max - part.v_min) / (float)picture.height();
    if(std::any_of(zones.begin(), zones.end(), [&part](const CaptureZone& zone) {
           return zone.enabled && zone.u_min <= part.u_min && zone.u_max >= part.u_max && zone.v_min <= part.v_min
                  && zone.v_max >= part.v_max;
       }))
    {
        return;
    }
    const auto inside = [](float at, float low, float high, float step) {
        return std::clamp((at - low) / step + 0.5f, 0.0f, 1.0f) * std::clamp((high - at) / step + 0.5f, 0.0f, 1.0f);
    };
    for(int y = 0; y < picture.height(); ++y)
    {
        uchar* pixel = picture.scanLine(y);
        const float v = part.v_max - ((float)y + 0.5f) * dv;
        for(int x = 0; x < picture.width(); ++x, pixel += 4)
        {
            const float u = part.u_min + ((float)x + 0.5f) * du;
            float shown = 0.0f;
            for(const CaptureZone& zone : zones)
            {
                if(zone.enabled)
                {
                    shown = std::max(shown, inside(u, zone.u_min, zone.u_max, du) * inside(v, zone.v_min, zone.v_max, dv));
                }
            }
            for(int c = 0; c < 4; ++c)
            {
                pixel[c] = (uchar)std::lround((float)pixel[c] * shown);
            }
        }
    }
}

/** No longer than `edge` either way; its own size when that is smaller. */
static QImage Fit(const QImage& picture, int edge)
{
    if(std::max(picture.width(), picture.height()) <= edge)
    {
        return picture.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
    }
    const QSize size = picture.size().scaled(edge, edge, Qt::KeepAspectRatio).expandedTo(QSize(2, 2));
    return picture.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGBA8888_Premultiplied);
}

/** The part of a picture that counts, `finest` pixels at most. */
static QImage SharpOf(const QImage& whole, const Screens::Display& display, int finest)
{
    const CaptureZone part = WithoutBars(display);
    const int left   = (int)std::lround(part.u_min * (float)whole.width());
    const int top    = (int)std::lround((1.0f - part.v_max) * (float)whole.height());
    const int width  = std::max(1, (int)std::lround((part.u_max - part.u_min) * (float)whole.width()));
    const int height = std::max(1, (int)std::lround((part.v_max - part.v_min) * (float)whole.height()));
    const QImage shown(whole.constScanLine(top) + left * 4, std::min(width, whole.width() - left),
                       std::min(height, whole.height() - top), whole.bytesPerLine(), QImage::Format_RGBX8888);
    QImage sharp = Fit(shown, finest);
    KeepZones(sharp, part, display.zones);
    return sharp;
}

static void Paste(QImage& sheet, const QImage& picture, int x, int y)
{
    for(int row = 0; row < picture.height(); ++row)
    {
        std::memcpy(sheet.scanLine(y + row) + x * 4, picture.constScanLine(row), (std::size_t)picture.width() * 4u);
    }
}

/** From the effect's box to the middle of the picture on a display plane, in metres (GpuField::Screen). */
static GpuField::Screen ScreenFor(const DisplayPlane3D& plane, const Screens::Display& display, const GpuField::Place& place,
                                  float scale_mm)
{
    const CaptureZone part = WithoutBars(display);
    Transform3D placed     = plane.GetTransform();
    const float metre      = SafeGridScaleMm(scale_mm) / 1000.0f;
    const float width      = plane.GetWidthMM() / 1000.0f * std::fabs(placed.scale.x);
    const float height     = plane.GetHeightMM() / 1000.0f * std::fabs(placed.scale.y);
    placed.scale           = Vector3D{1.0f, 1.0f, 1.0f};

    /* The box's own axes in the room: the inverse of `place`. */
    const float (&r)[3][4] = place.rows;
    const auto cross = [&r](int a, int b) {
        return Vector3D{r[a][1] * r[b][2] - r[a][2] * r[b][1], r[a][2] * r[b][0] - r[a][0] * r[b][2],
                        r[a][0] * r[b][1] - r[a][1] * r[b][0]};
    };
    const Vector3D axes[3] = {cross(1, 2), cross(2, 0), cross(0, 1)};
    const float size       = r[0][0] * axes[0].x + r[0][1] * axes[0].y + r[0][2] * axes[0].z;
    const auto at = [&](float x, float y, float z) {
        const float from[3] = {(x - r[0][3]) / size, (y - r[1][3]) / size, (z - r[2][3]) / size};
        const Vector3D world{axes[0].x * from[0] + axes[1].x * from[1] + axes[2].x * from[2],
                             axes[0].y * from[0] + axes[1].y * from[1] + axes[2].y * from[2],
                             axes[0].z * from[0] + axes[1].z * from[1] + axes[2].z * from[2]};
        const Vector3D local = Geometry3D::TransformDisplayPlaneWorldToLocal(world, placed);
        return Vector3D{local.x * metre - (0.5f * (part.u_min + part.u_max) - 0.5f) * width,
                        local.y * metre - (0.5f * (part.v_min + part.v_max) - 0.5f) * height, local.z * metre};
    };
    const Vector3D zero = at(0.0f, 0.0f, 0.0f);
    const Vector3D ends[3] = {at(1.0f, 0.0f, 0.0f), at(0.0f, 1.0f, 0.0f), at(0.0f, 0.0f, 1.0f)};
    GpuField::Screen screen;
    for(int i = 0; i < 3; ++i)
    {
        screen.place.rows[0][i] = ends[i].x - zero.x;
        screen.place.rows[1][i] = ends[i].y - zero.y;
        screen.place.rows[2][i] = ends[i].z - zero.z;
    }
    screen.place.rows[0][3] = zero.x;
    screen.place.rows[1][3] = zero.y;
    screen.place.rows[2][3] = zero.z;
    screen.half[0]    = std::max(0.5f * width * (part.u_max - part.u_min), 1e-3f);
    screen.half[1]    = std::max(0.5f * height * (part.v_max - part.v_min), 1e-3f);
    screen.reach      = display.reach;
    screen.brightness = display.brightness;
    return screen;
}

static void SetPixels(GpuField::Screen& screen, const QImage& sharp, const QImage& soft)
{
    screen.pixels[0] = (float)sharp.width();
    screen.pixels[1] = (float)sharp.height();
    screen.pixels[2] = (float)soft.width();
    screen.pixels[3] = (float)soft.height();
}

static QImage EmptySheet(int screens, bool past)
{
    QImage sheet(kSharpEdge + (past ? kCells : 1) * kSoftEdge, kSharpEdge * screens, QImage::Format_RGBA8888);
    sheet.fill(Qt::transparent);
    return sheet;
}

void Screens::AskCapture(unsigned int fps) const
{
    /* More than the lights can show; the 3D view gets a nicer picture. */
    const bool preview = std::any_of(displays.begin(), displays.end(), [](const std::pair<const std::string, Display>& display) {
        return display.second.enabled && display.second.preview;
    });
    CaptureWish wish;
    wish.width           = preview ? 960 : 640;
    wish.height          = preview ? 540 : 360;
    wish.fps             = (int)std::max(60u, fps); /* as often as the effect updates */
    wish.windows_backend = capture_way;
    ScreenCaptureManager::Instance().Ask(wish);
}

void Screens::Next(GpuField& field, const GridContext3D& grid, const GpuField::Place& place, int finest,
                   unsigned int fps)
{
    EnsureOne();
    ScreenCaptureManager& captures = ScreenCaptureManager::Instance();
    const bool capturing = captures.IsCaptureSessionActive();
    if(capturing)
    {
        AskCapture(fps);
    }
    const bool settings_changed = std::exchange(changed_, false) || std::exchange(finest_, finest) != finest;
    bool sheet_changed = settings_changed;

    const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();

    std::map<std::string, Shown> shown;
    std::vector<GpuField::Screen> list;
    std::vector<const Shown*> pictures;
    for(DisplayPlane3D* plane : DisplayPlaneManager::instance()->GetDisplayPlanes())
    {
        const std::map<std::string, Display>::const_iterator it = plane ? displays.find(plane->GetName()) : displays.end();
        if(it == displays.end() || !it->second.enabled || (int)list.size() >= GpuField::kMaxScreens)
        {
            continue;
        }
        const Display& display = it->second;
        Shown& screen = shown[it->first];
        const std::map<std::string, Shown>::iterator known = shown_.find(it->first);
        if(known != shown_.end())
        {
            screen = std::move(known->second);
        }
        const std::string source = plane->GetCaptureSourceId();
        std::shared_ptr<const CapturedFrame> frame;
        if(capturing && !display.test_picture && !source.empty())
        {
            if(!captures.IsCapturing(source))
            {
                captures.StartCapture(source);
            }
            frame = captures.GetLatestFrame(source);
        }
        if(!display.test_picture && source.empty())
        {
            screen = Shown();
        }
        else if(display.test_picture ? settings_changed || screen.sharp.isNull()
                                     : (frame && frame != screen.frame) || (settings_changed && screen.frame))
        {
            screen.frame = display.test_picture ? nullptr : frame ? frame : screen.frame;
            const QImage whole = screen.frame ? QImage(screen.frame->data.data(), screen.frame->width, screen.frame->height,
                                                       screen.frame->width * 4, QImage::Format_RGBX8888)
                                              : TestPicture();
            screen.sharp  = SharpOf(whole, display, finest);
            screen.soft   = Fit(screen.sharp, kSoftEdge);
            sheet_changed = true;
        }
        if(screen.sharp.isNull())
        {
            continue;
        }
        /* How far apart the pictures of the past are, and whether it is time for one more. */
        const float step = display.wave_sec / (float)(kPast - 2);
        float since      = std::chrono::duration<float>(now - screen.past_taken).count();
        if(display.wave_sec <= 0.0f)
        {
            screen.past.clear();
        }
        else if(screen.past.empty() || screen.past.front().size() != screen.soft.size() || since > display.wave_sec)
        {
            screen.past.assign(kPast, screen.soft);
            screen.past_taken = now;
            since = 0.0f;
            sheet_changed = true;
        }
        else if(since >= step)
        {
            /* As many as fit in the time gone by: the wave is as fast on a slow computer. */
            const int due = (int)(since / step);
            screen.past.insert(screen.past.begin(), (std::size_t)due, screen.soft);
            screen.past.resize(kPast);
            screen.past_taken += std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<float>(step * (float)due));
            since -= step * (float)due;
            sheet_changed = true;
        }
        list.push_back(ScreenFor(*plane, display, place, grid.grid_scale_mm));
        SetPixels(list.back(), screen.sharp, screen.soft);
        list.back().wave[0] = display.wave_sec;
        list.back().wave[1] = step;
        list.back().wave[2] = since;
        pictures.push_back(&screen);
    }

    if(sheet_changed || sheet_.height() != kSharpEdge * (int)std::max<std::size_t>(1u, list.size()))
    {
        const bool waves = std::any_of(pictures.begin(), pictures.end(), [](const Shown* screen) { return !screen->past.empty(); });
        sheet_ = EmptySheet((int)std::max<std::size_t>(1u, list.size()), waves);
        for(int i = 0; i < (int)pictures.size(); ++i)
        {
            Paste(sheet_, pictures[(std::size_t)i]->sharp, 0, i * kSharpEdge);
            Paste(sheet_, pictures[(std::size_t)i]->soft, kSharpEdge, i * kSharpEdge);
            const std::deque<QImage>& past = pictures[(std::size_t)i]->past;
            for(int cell = 1; cell <= (int)past.size(); ++cell)
            {
                Paste(sheet_, past[(std::size_t)cell - 1u], kSharpEdge + cell % kCells * kSoftEdge,
                      i * kSharpEdge + cell / kCells * kSoftEdge);
            }
        }
    }
    field.SetMedia(sheet_, false);
    field.SetScreens(list);
    shown_ = std::move(shown);
}

void Screens::ShowExample(GpuField& field, const QImage& picture, const float (&box)[3])
{
    GpuField::Screen screen;
    const float middle[3] = {0.5f, 0.45f, 0.0f};
    for(int axis = 0; axis < 3; ++axis)
    {
        screen.place.rows[axis][axis] = box[axis];
        screen.place.rows[axis][3]    = -middle[axis] * box[axis];
    }
    screen.half[0] = 0.25f * box[0];
    screen.half[1] = screen.half[0] * (float)picture.height() / (float)std::max(1, picture.width());
    const QImage sharp = Fit(picture, kSharpEdge);
    const QImage soft  = Fit(picture, kSoftEdge);
    SetPixels(screen, sharp, soft);
    QImage sheet = EmptySheet(1, false);
    Paste(sheet, sharp, 0, 0);
    Paste(sheet, soft, kSharpEdge, 0);
    field.SetMedia(sheet, false);
    field.SetScreens({screen});
}

/** A number of a display as it is saved: from low to high. */
struct SavedNumber
{
    const char* key;
    float Screens::Display::* value;
    float low;
    float high;
};
static constexpr SavedNumber kNumbers[] = {
    {"scale",                    &Screens::Display::reach,      0.0f, 1.0f},
    {"brightness_multiplier",    &Screens::Display::brightness, 0.0f, 1.0f},
    {"wave_time_to_edge_sec",    &Screens::Display::wave_sec,   0.0f, 10.0f},
    {"black_bar_top_percent",    &Screens::Display::bar_top,    0.0f, 49.0f},
    {"black_bar_bottom_percent", &Screens::Display::bar_bottom, 0.0f, 49.0f},
    {"black_bar_left_percent",   &Screens::Display::bar_left,   0.0f, 49.0f},
    {"black_bar_right_percent",  &Screens::Display::bar_right,  0.0f, 49.0f},
};
struct SavedSwitch
{
    const char* key;
    bool Screens::Display::* value;
};
static constexpr SavedSwitch kSwitches[] = {
    {"enabled",                   &Screens::Display::enabled},
    {"black_bar_link_vertical",   &Screens::Display::link_vertical},
    {"black_bar_link_horizontal", &Screens::Display::link_horizontal},
    {"show_calibration_pattern",  &Screens::Display::test_picture},
    {"show_screen_preview",       &Screens::Display::preview},
};

void Screens::Save(nlohmann::json& settings) const
{
    settings["capture_backend_mode"] = capture_way;
    nlohmann::json all = nlohmann::json::object();
    for(const std::pair<const std::string, Display>& display : displays)
    {
        nlohmann::json& saved = all[display.first];
        for(const SavedNumber& number : kNumbers)
        {
            saved[number.key] = display.second.*number.value;
        }
        for(const SavedSwitch& on : kSwitches)
        {
            saved[on.key] = display.second.*on.value;
        }
        for(const CaptureZone& zone : display.second.zones)
        {
            saved["capture_zones"].push_back({{"u_min", zone.u_min}, {"u_max", zone.u_max}, {"v_min", zone.v_min},
                                              {"v_max", zone.v_max}, {"enabled", zone.enabled}, {"name", zone.name}});
        }
    }
    settings["monitor_settings"] = all;
}

void Screens::Load(const nlohmann::json& settings)
{
    constexpr std::size_t kLongestName = 128u;
    changed_ = true;
    capture_way = std::clamp(settings.value("capture_backend_mode", capture_way), 0, 2);
    if(!settings.contains("monitor_settings"))
    {
        return;
    }
    displays.clear();
    const nlohmann::json& all = settings["monitor_settings"];
    for(nlohmann::json::const_iterator it = all.begin(); it != all.end(); ++it)
    {
        const nlohmann::json& saved = it.value();
        Display& display = displays[it.key()];
        for(const SavedNumber& number : kNumbers)
        {
            display.*number.value = std::clamp(saved.value(number.key, display.*number.value), number.low, number.high);
        }
        for(const SavedSwitch& on : kSwitches)
        {
            display.*on.value = saved.value(on.key, display.*on.value);
        }
        std::vector<CaptureZone> zones;
        for(const nlohmann::json& saved_zone : saved.value("capture_zones", nlohmann::json::array()))
        {
            if(zones.size() >= kMostZones)
            {
                break;
            }
            const auto edge = [&saved_zone](const char* key, float usual) {
                return std::clamp(saved_zone.value(key, usual), 0.0f, 1.0f);
            };
            CaptureZone zone;
            std::tie(zone.u_min, zone.u_max) = std::minmax({edge("u_min", 0.0f), edge("u_max", 1.0f)});
            std::tie(zone.v_min, zone.v_max) = std::minmax({edge("v_min", 0.0f), edge("v_max", 1.0f)});
            zone.enabled = saved_zone.value("enabled", true);
            zone.name    = saved_zone.value("name", zone.name).substr(0, kLongestName);
            zones.push_back(zone);
        }
        if(std::any_of(zones.begin(), zones.end(), [](const CaptureZone& zone) { return zone.enabled; }))
        {
            display.zones = zones;
        }
    }
}
