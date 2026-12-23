// SPDX-License-Identifier: GPL-2.0-or-later

#include "ScreenMirror.h"
#include "ScreenCaptureManager.h"
#include "ScreenCaptureDownscale.h"
#include "DisplayPlane3D.h"
#include "DisplayPlaneManager.h"
#include "Geometry3DUtils.h"
#include "GridSpaceUtils.h"
#include "ScreenMirrorCalibrationPattern.h"
#include "ScreenMirror_Internal.h"
#include "GpuRoomGridOverlay.h"

#include <chrono>
#include <cmath>
#include <cstring>
#include <cstdint>
#include <algorithm>
#include <deque>
#include <unordered_map>
#include <unordered_set>
#include <vector>

/** The calibration pattern, as if a screen showed it. */
static std::shared_ptr<const CapturedFrame> CalibrationFrame()
{
    static std::shared_ptr<const CapturedFrame> pattern;
    if(!pattern)
    {
        const std::shared_ptr<CapturedFrame> frame = std::make_shared<CapturedFrame>();
        ScreenMirrorFillCalibrationPatternBuffer(frame->data);
        frame->width  = kScreenMirrorCalibrationPatternW;
        frame->height = kScreenMirrorCalibrationPatternH;
        frame->valid  = true;
        pattern = frame;
    }
    return pattern;
}

    static void EnsureDefaultZones(ScreenMirror::MonitorSettings& mon)
    {
        if(mon.capture_zones.empty())
        {
            mon.capture_zones.push_back(ScreenMirror::CaptureZone(0.0f, 1.0f, 0.0f, 1.0f));
        }
        bool has_enabled = false;
        for(size_t i = 0; i < mon.capture_zones.size(); ++i)
        {
            if(mon.capture_zones[i].enabled)
            {
                has_enabled = true;
                break;
            }
        }
        if(!has_enabled && !mon.capture_zones.empty())
        {
            mon.capture_zones[0].enabled = true;
        }
    }

void ScreenMirror::RefreshFrameCacheForRenderSequence(const GridContext3D& grid)
{
    const uint64_t now_ms = (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    bool need_frame_cache_refresh = false;
    if(grid.render_sequence != 0)
    {
        if(grid.render_sequence != frame_cache_last_render_seq_)
        {
            need_frame_cache_refresh = true;
            frame_cache_last_render_seq_ = grid.render_sequence;
        }
    }
    else
    {
        const uint64_t cache_max_age_ms = 8;
        if(frame_cache_refresh_ms_ == 0 || (now_ms - frame_cache_refresh_ms_) >= cache_max_age_ms)
        {
            need_frame_cache_refresh = true;
        }
    }

    if(!need_frame_cache_refresh)
    {
        return;
    }

    ScreenCaptureManager& capture_mgr = ScreenCaptureManager::Instance();
    if(!capture_mgr.IsCaptureSessionActive())
    {
        return;
    }

    frame_cache_planes_ = DisplayPlaneManager::instance()->GetDisplayPlanes();
    std::unordered_set<std::string> seen_capture_ids;
    if(!capture_mgr.IsInitialized())
    {
        capture_mgr.Initialize();
    }
    /* Capture as often as the effect updates (its FPS setting, at least 60), not a fixed 240. */
    capture_mgr.SetTargetFPS((int)std::max(60u, GetTargetFPS()));
    int cap_w = 320;
    int cap_h = 180;
    ScreenMirrorQualityToSize(ScreenMirrorClampQuality(capture_quality), cap_w, cap_h);
    capture_mgr.SetDownscaleResolution(cap_w, cap_h);
    for(size_t i = 0; i < frame_cache_planes_.size(); i++)
    {
        DisplayPlane3D* plane = frame_cache_planes_[i];
        if(!plane)
        {
            continue;
        }
        std::string capture_id = plane->GetCaptureSourceId();
        if(capture_id.empty())
        {
            continue;
        }
        /* A monitor switched off in this effect is not sampled: do not capture it for this
           effect either (a capture thread, a GPU copy and a read-back per frame). The 3D view's
           screen preview starts its own capture when it wants one. */
        {
            std::map<std::string, MonitorSettings>::const_iterator settings_it = monitor_settings.find(plane->GetName());
            const bool monitor_enabled = (settings_it == monitor_settings.end())
                ? DefaultMonitorEnabledForPlane(plane)
                : (settings_it->second.group_box ? settings_it->second.group_box->isChecked() : settings_it->second.enabled);
            if(!monitor_enabled)
            {
                continue;
            }
        }
        seen_capture_ids.insert(capture_id);
        if(!capture_mgr.IsCapturing(capture_id))
        {
            capture_mgr.StartCapture(capture_id);
        }
        std::shared_ptr<CapturedFrame> frame = capture_mgr.GetLatestFrame(capture_id);
        if(frame && frame->valid && !frame->data.empty())
        {
            frame_cache_[capture_id] = frame;
        }
    }
    for(std::unordered_map<std::string, std::shared_ptr<CapturedFrame>>::iterator it = frame_cache_.begin();
        it != frame_cache_.end(); )
    {
        if(seen_capture_ids.find(it->first) == seen_capture_ids.end())
        {
            it = frame_cache_.erase(it);
        }
        else
        {
            ++it;
        }
    }
    frame_cache_refresh_ms_ = now_ms;
}

void ScreenMirror::PrepareGpuFields(std::uint64_t, float, const GridContext3D& grid)
{
    RefreshFrameCacheForRenderSequence(grid);
    smooth_ms_ = 0.0f;
    sample_tick_.clear();
    tick_scale_mm_ = SafeGridScaleMm(grid.grid_scale_mm);

    const float span_x = std::max(grid.max_x - grid.min_x, 1e-4f);
    const float span_y = std::max(grid.max_y - grid.min_y, 1e-4f);
    const float span_z = std::max(grid.max_z - grid.min_z, 1e-4f);

    std::vector<DisplayPlane3D*> planes = frame_cache_planes_;
    if(planes.empty())
    {
        planes = DisplayPlaneManager::instance()->GetDisplayPlanes();
    }

    for(size_t plane_index = 0; plane_index < planes.size(); ++plane_index)
    {
        DisplayPlane3D* plane = planes[plane_index];
        if(!plane)
        {
            continue;
        }
        std::string plane_name = plane->GetName();
        std::map<std::string, MonitorSettings>::iterator settings_it = monitor_settings.find(plane_name);
        if(settings_it == monitor_settings.end())
        {
            settings_it = monitor_settings.emplace(plane_name, MonitorSettings()).first;
            settings_it->second.enabled = DefaultMonitorEnabledForPlane(plane);
        }
        MonitorSettings& mon_settings = settings_it->second;
        EnsureDefaultZones(mon_settings);

        bool monitor_enabled = mon_settings.group_box ? mon_settings.group_box->isChecked() : mon_settings.enabled;
        if(!monitor_enabled)
        {
            continue;
        }

        SampleMonitor sm;
        sm.plane = plane;
        sm.settings = &mon_settings;
        sm.calibration = mon_settings.show_calibration_pattern;
        sm.wave_speed = 0.0f;

        // Ambilight Reach / wave always radiate from this display plane's centre.
        sm.falloff_origin = plane->GetTransform().position;

        const float span_mm_x = span_x * tick_scale_mm_;
        const float span_mm_y = span_y * tick_scale_mm_;
        const float span_mm_z = span_z * tick_scale_mm_;
        const float fux = (sm.falloff_origin.x - grid.min_x) / span_x;
        const float fuy = (sm.falloff_origin.y - grid.min_y) / span_y;
        const float fuz = (sm.falloff_origin.z - grid.min_z) / span_z;
        sm.max_distance_mm = RoomCornerMaxDistanceMm(span_mm_x, span_mm_y, span_mm_z, fux, fuy, fuz);

        const std::string capture_id = plane->GetCaptureSourceId();
        /* Reach / falloff / wave timing use the same knobs for calibration and
           live capture so users can tune against the pattern. */
        sm.wave_speed = ResolveWaveSpeedMmPerMs(mon_settings.wave_time_to_edge_sec,
                                                 mon_settings.propagation_speed_mm_per_ms,
                                                 sm.max_distance_mm);
        if(sm.calibration)
        {
            sm.latest = CalibrationFrame();
        }
        else
        {
            if(capture_id.empty())
            {
                continue;
            }
            std::unordered_map<std::string, std::shared_ptr<CapturedFrame>>::iterator cache_it =
                frame_cache_.find(capture_id);
            if(cache_it != frame_cache_.end())
            {
                sm.latest = cache_it->second;
            }
        }

        smooth_ms_ = std::max(smooth_ms_, mon_settings.smoothing_time_ms);
        sample_tick_.push_back(sm);
    }
}

static bool Drawable(const std::shared_ptr<const CapturedFrame>& frame)
{
    return frame && frame->valid && frame->width > 0 && frame->height > 0
        && frame->data.size() >= (size_t)frame->width * (size_t)frame->height * 4u;
}

/** Everything about one screen for the shader, but where its picture is. */
static GpuRoomGridOverlayLayer::ScreenPlane PlaneFor(DisplayPlane3D& plane, const ScreenMirror::MonitorSettings& s,
                                                     float max_distance_mm, float scale_mm)
{
    GpuRoomGridOverlayLayer::ScreenPlane p;
    const Transform3D& tr = plane.GetTransform();
    p.pos[0] = tr.position.x;
    p.pos[1] = tr.position.y;
    p.pos[2] = tr.position.z;
    /* The columns of the rotation: where the axes go with no offset and no scale. */
    Transform3D rot_only = tr;
    rot_only.position = Vector3D{0.0f, 0.0f, 0.0f};
    rot_only.scale = Vector3D{1.0f, 1.0f, 1.0f};
    const Vector3D ex = Geometry3D::TransformDisplayPlaneWorldToLocal(Vector3D{1, 0, 0}, rot_only);
    const Vector3D ey = Geometry3D::TransformDisplayPlaneWorldToLocal(Vector3D{0, 1, 0}, rot_only);
    const Vector3D ez = Geometry3D::TransformDisplayPlaneWorldToLocal(Vector3D{0, 0, 1}, rot_only);
    const float rot[9] = {ex.x, ey.x, ez.x,
                          ex.y, ey.y, ez.y,
                          ex.z, ey.z, ez.z};
    std::copy(rot, rot + 9, p.rot);
    p.inv_scale[0] = (std::fabs(tr.scale.x) > 1e-8f) ? 1.0f / tr.scale.x : 1.0f;
    p.inv_scale[1] = (std::fabs(tr.scale.y) > 1e-8f) ? 1.0f / tr.scale.y : 1.0f;
    p.inv_scale[2] = (std::fabs(tr.scale.z) > 1e-8f) ? 1.0f / tr.scale.z : 1.0f;
    p.half_w = 0.5f * std::max(MMToGridUnits(plane.GetWidthMM(), scale_mm), 1e-4f);
    p.half_h = 0.5f * std::max(MMToGridUnits(plane.GetHeightMM(), scale_mm), 1e-4f);

    for(const CaptureZone& z : s.capture_zones)
    {
        if(!z.enabled || p.zone_count >= GpuRoomGridOverlayLayer::kMaxScreenZones)
        {
            continue;
        }
        float* const zone = p.zones[p.zone_count++];
        zone[0] = z.u_min;
        zone[1] = z.u_max;
        zone[2] = z.v_min;
        zone[3] = z.v_max;
    }
    p.crop[0] = std::clamp(s.black_bar_left_percent, 0.0f, 49.0f) / 100.0f;
    p.crop[1] = 1.0f - std::clamp(s.black_bar_right_percent, 0.0f, 49.0f) / 100.0f;
    p.crop[2] = std::clamp(s.black_bar_bottom_percent, 0.0f, 49.0f) / 100.0f;
    p.crop[3] = 1.0f - std::clamp(s.black_bar_top_percent, 0.0f, 49.0f) / 100.0f;
    p.max_mm = max_distance_mm;
    p.coverage = s.scale;
    p.softness = s.edge_softness;
    p.curve = s.falloff_curve_exponent;
    p.inverted = s.scale_inverted;
    p.brightness = s.brightness_multiplier;
    p.threshold = s.brightness_threshold;
    p.white_rolloff = s.white_rolloff;
    p.white_rolloff_max = kWhiteRolloffStoredMax;
    p.vibrance = s.vibrance;
    p.gain[0] = s.led_output_gain_r;
    p.gain[1] = s.led_output_gain_g;
    p.gain[2] = s.led_output_gain_b;
    return p;
}

/** The frame made smaller, `width` x `height`, into rows `stride` pixels long: the nearest pixel at each
 *  target pixel's centre. */
static void Shrink(const CapturedFrame& frame, int width, int height, int stride, unsigned char* to)
{
    std::vector<int> from_x((size_t)width);
    for(int x = 0; x < width; ++x)
    {
        from_x[(size_t)x] = (int)((2 * (qint64)x + 1) * frame.width / (2 * width));
    }
    for(int y = 0; y < height; ++y)
    {
        const int from_y = (int)((2 * (qint64)y + 1) * frame.height / (2 * height));
        const unsigned char* const row = frame.data.data() + (size_t)from_y * (size_t)frame.width * 4u;
        unsigned char* out = to + (size_t)y * (size_t)stride * 4u;
        for(int x = 0; x < width; ++x, out += 4)
        {
            std::memcpy(out, row + (size_t)from_x[(size_t)x] * 4u, 4);
        }
    }
}

/** The captured picture for the shader. Usually the very same memory. */
static EffectGpu::InputRef PictureOf(const std::shared_ptr<const CapturedFrame>& frame)
{
    struct Picture : EffectGpu::Input
    {
        std::shared_ptr<const CapturedFrame> frame; /* `pixels` is its memory */
    };
    constexpr int kMaxW = 1920; /* finer than lights can show, and quick to send */
    constexpr int kMaxH = 1080;
    const std::shared_ptr<Picture> picture = std::make_shared<Picture>();
    picture->width  = std::min(frame->width, kMaxW);
    picture->height = std::min(frame->height, kMaxH);
    const qsizetype size = (qsizetype)picture->width * picture->height * 4;
    if(picture->width == frame->width && picture->height == frame->height)
    {
        picture->frame  = frame;
        picture->pixels = QByteArray::fromRawData(reinterpret_cast<const char*>(frame->data.data()), size);
    }
    else
    {
        picture->pixels = QByteArray(size, Qt::Uninitialized);
        Shrink(*frame, picture->width, picture->height, picture->width,
               reinterpret_cast<unsigned char*>(picture->pixels.data()));
    }
    return picture;
}

ScreenMirror::ScreenAtLights& ScreenMirror::AtLights(const SampleMonitor& monitor, bool canvas)
{
    const std::pair<std::string, bool> key(monitor.plane->GetName(), canvas);
    std::map<std::pair<std::string, bool>, ScreenAtLights>::iterator found = screens_at_lights_.find(key);
    if(found == screens_at_lights_.end())
    {
        found = screens_at_lights_.emplace(key, ScreenAtLights()).first;
        found->second.slot = (int)screens_at_lights_.size() - 1;
    }
    return found->second;
}

void ScreenMirror::AskLights(const LightSet& set, float /*time*/, const GridContext3D& grid, bool canvas)
{
    for(const SampleMonitor& monitor : sample_tick_)
    {
        ScreenAtLights& screen = AtLights(monitor, canvas);
        if(screen.points != set.points)
        {
            screen.points = set.points;
            screen.seen.clear();
        }
        if(!Drawable(monitor.latest))
        {
            continue;
        }
        if(screen.frame != monitor.latest)
        {
            screen.frame   = monitor.latest;
            screen.picture = PictureOf(monitor.latest);
        }
        GpuRoomGridOverlayLayer layer;
        layer.kind = GpuRoomGridOverlayLayer::KindScreenMirror;
        FillOverlayVolumeFrame(layer, grid);
        layer.brightness     = 1.0f; /* PostProcessColorGrid sees to it */
        layer.grid_scale_mm  = tick_scale_mm_;
        layer.lights_picture = screen.picture;
        layer.screen_planes.push_back(PlaneFor(*monitor.plane, *monitor.settings, monitor.max_distance_mm, tick_scale_mm_));
        layer.screen_planes[0].frame_w = screen.picture->width;
        layer.screen_planes[0].frame_h = screen.picture->height;
        AskLayerAtLights(layer, set, {}, screen.slot);
    }
}

std::vector<RGBColor> ScreenMirror::TakeLights(const LightSet& set, bool canvas)
{
    const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    const std::size_t count = set.lights.size();
    std::vector<float> rgbw(count * 4u, 0.0f); /* every screen's colours times how much it counts, and the sum of that */
    for(const SampleMonitor& monitor : sample_tick_)
    {
        ScreenAtLights& screen = AtLights(monitor, canvas);
        const QByteArray colors = TakeLayerAtLights(screen.slot);
        if(!colors.isEmpty())
        {
            /* Drawn again when the picture is the same: the settings may not be. */
            if(screen.seen.empty() || screen.seen.back().frame_id != screen.frame->frame_id)
            {
                screen.seen.push_back({now, screen.frame->frame_id, colors});
            }
            else
            {
                screen.seen.back().colors = colors;
            }
        }
        if(screen.seen.empty() || screen.seen.back().colors.size() != (qsizetype)count * 4)
        {
            continue;
        }

        const bool wave = monitor.wave_speed >= 0.1f && !monitor.calibration;
        std::chrono::steady_clock::time_point oldest_needed = now;
        for(std::size_t i = 0; i < count; ++i)
        {
            const Seen* seen = &screen.seen.back();
            if(wave)
            {
                /* The picture travels out from the screen: this light shows what was on when it left. */
                const float dx = set.points[i * 3u] - monitor.falloff_origin.x;
                const float dy = set.points[i * 3u + 1u] - monitor.falloff_origin.y;
                const float dz = set.points[i * 3u + 2u] - monitor.falloff_origin.z;
                const float distance_mm = GridUnitsToMM(std::sqrt(dx * dx + dy * dy + dz * dz), tick_scale_mm_);
                const std::chrono::steady_clock::time_point left =
                    now - std::chrono::milliseconds((long long)(distance_mm / monitor.wave_speed));
                oldest_needed = std::min(oldest_needed, left);
                std::deque<Seen>::const_iterator after = std::upper_bound(
                    screen.seen.cbegin(), screen.seen.cend(), left,
                    [](std::chrono::steady_clock::time_point t, const Seen& entry) { return t < entry.at; });
                seen = after == screen.seen.cbegin() ? &screen.seen.front() : &*std::prev(after);
            }
            const uchar* const from = reinterpret_cast<const uchar*>(seen->colors.constData()) + i * 4u;
            const float weight = (float)from[3] / 255.0f;
            for(std::size_t c = 0; c < 3; ++c)
            {
                rgbw[i * 4u + c] += (float)from[c] * weight;
            }
            rgbw[i * 4u + 3u] += weight;
        }
        while(screen.seen.size() > 1 && screen.seen[1].at <= oldest_needed)
        {
            screen.seen.pop_front();
        }
    }

    Smooth& smooth = smooth_[canvas ? 1 : 0];
    const float passed_ms = std::max(1.0f, std::chrono::duration<float, std::milli>(now - smooth.at).count());
    const bool fresh = smooth_ms_ <= 0.1f || smooth.rgb.size() != count * 3u;
    const float step = fresh ? 1.0f : passed_ms / (smooth_ms_ + passed_ms);
    smooth.rgb.resize(count * 3u);
    smooth.at = now;
    std::vector<RGBColor> colors(count);
    for(std::size_t i = 0; i < count; ++i)
    {
        float* const shown = &smooth.rgb[i * 3u];
        const float weight = rgbw[i * 4u + 3u];
        for(std::size_t c = 0; c < 3; ++c)
        {
            const float target = weight > 0.01f ? rgbw[i * 4u + c] / weight : 0.0f;
            shown[c] = fresh ? target : shown[c] + step * (target - shown[c]);
        }
        colors[i] = ToRGBColor((int)std::lround(shown[0]), (int)std::lround(shown[1]), (int)std::lround(shown[2]));
    }
    return colors;
}

bool ScreenMirror::TryFillGpuRoomGridOverlayLayer(GpuRoomGridOverlayLayer& out,
                                                  const GridContext3D& grid,
                                                  float /*time_sec*/)
{
    if(!OverlayLayerAbiOk(out))
    {
        return false; /* caller built against another layout — skip, never overwrite */
    }
    /* Smaller frames than the lights get: plenty for the room grid's points. */
    constexpr int kOverlayMaxW = 640;
    constexpr int kOverlayMaxH = 360;

    out = GpuRoomGridOverlayLayer{};
    out.kind = GpuRoomGridOverlayLayer::KindScreenMirror;
    FillOverlayVolumeFrame(out, grid);
    out.grid_scale_mm = tick_scale_mm_;
    std::vector<const CapturedFrame*> frames;
    for(const SampleMonitor& monitor : sample_tick_)
    {
        if(!Drawable(monitor.latest) || (int)frames.size() >= GpuRoomGridOverlayLayer::kMaxScreenPlanes)
        {
            continue;
        }
        GpuRoomGridOverlayLayer::ScreenPlane plane =
            PlaneFor(*monitor.plane, *monitor.settings, monitor.max_distance_mm, tick_scale_mm_);
        plane.frame_w = std::min(monitor.latest->width, kOverlayMaxW);
        plane.frame_h = std::min(monitor.latest->height, kOverlayMaxH);
        plane.row0 = out.tex_h;
        out.tex_w = std::max(out.tex_w, plane.frame_w);
        out.tex_h += plane.frame_h;
        out.screen_planes.push_back(plane);
        frames.push_back(monitor.latest.get());
    }
    if(frames.empty())
    {
        return false;
    }
    out.atlas_rgba.resize((size_t)out.tex_w * (size_t)out.tex_h * 4u);
    for(size_t i = 0; i < frames.size(); ++i)
    {
        const GpuRoomGridOverlayLayer::ScreenPlane& plane = out.screen_planes[i];
        Shrink(*frames[i], plane.frame_w, plane.frame_h, out.tex_w,
               out.atlas_rgba.data() + (size_t)plane.row0 * (size_t)out.tex_w * 4u);
    }
    return true;
}
