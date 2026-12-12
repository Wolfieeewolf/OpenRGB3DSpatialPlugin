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
#include "SpatialOffscreenGlPool.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <algorithm>
#include <deque>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <vector>

const uint8_t* GetCalibrationPatternBuffer(int& out_w, int& out_h)
{
    static std::vector<uint8_t> buffer;
    static std::once_flag init_once;
    std::call_once(init_once, []() { ScreenMirrorFillCalibrationPatternBuffer(buffer); });
    out_w = kScreenMirrorCalibrationPatternW;
    out_h = kScreenMirrorCalibrationPatternH;
    return buffer.data();
}

    static void GradeRgb(float& r, float& g, float& b,
                  float brightness,
                  float threshold,
                  float white_rolloff,
                  float vibrance,
                  float gain_r,
                  float gain_g,
                  float gain_b)
    {
        if(threshold > 0.0f)
        {
            float thr = std::min(255.0f, threshold);
            float luminance = 0.299f * r + 0.587f * g + 0.114f * b;
            float peak = std::max(r, std::max(g, b));
            float level = std::max(luminance, peak);
            if(level <= thr)
            {
                float t = (thr <= 0.0f) ? 1.0f : std::max(0.0f, level / thr);
                t = t * t;
                r *= t;
                g *= t;
                b *= t;
            }
        }

        float lum = 0.299f * r + 0.587f * g + 0.114f * b;
        float max_rgb = std::max(r, std::max(g, b));
        float min_rgb = std::min(r, std::min(g, b));
        float sat = (max_rgb > 0.001f) ? ((max_rgb - min_rgb) / max_rgb) : 0.0f;
        const float wr_full = std::clamp(white_rolloff, 0.0f, kWhiteRolloffStoredMax);
        const float wr_sub = std::min(1.0f, wr_full);
        if(lum > 242.0f && sat < 0.20f)
        {
            float t = std::clamp((lum - 242.0f) / 13.0f, 0.0f, 1.0f);
            t *= (1.0f - wr_sub);
            float gray = lum;
            r = (1.0f - t) * r + t * gray;
            g = (1.0f - t) * g + t * gray;
            b = (1.0f - t) * b + t * gray;
        }
        if(wr_sub > 0.0f)
        {
            float wmin = std::min(r, std::min(g, b));
            float sub = wr_sub * wmin;
            r -= sub;
            g -= sub;
            b -= sub;
        }
        const float ultra01 = std::clamp((wr_full - 1.0f) / (kWhiteRolloffStoredMax - 1.0f), 0.0f, 1.0f);
        if(ultra01 > 0.0f)
        {
            float gray = (r + g + b) / 3.0f;
            const float boost = 1.0f + ultra01 * 0.95f;
            r = gray + (r - gray) * boost;
            g = gray + (g - gray) * boost;
            b = gray + (b - gray) * boost;
            r = std::clamp(r, 0.0f, 255.0f);
            g = std::clamp(g, 0.0f, 255.0f);
            b = std::clamp(b, 0.0f, 255.0f);
        }

        r *= brightness;
        g *= brightness;
        b *= brightness;

        float vib = std::max(0.0f, std::min(2.0f, vibrance));
        if(std::fabs(vib - 1.0f) > 0.001f)
        {
            float gray = (r + g + b) / 3.0f;
            r = gray + (r - gray) * vib;
            g = gray + (g - gray) * vib;
            b = gray + (b - gray) * vib;
            r = std::max(0.0f, std::min(255.0f, r));
            g = std::max(0.0f, std::min(255.0f, g));
            b = std::max(0.0f, std::min(255.0f, b));
        }

        r = std::clamp(r * gain_r, 0.0f, 255.0f);
        g = std::clamp(g * gain_g, 0.0f, 255.0f);
        b = std::clamp(b * gain_b, 0.0f, 255.0f);
    }

    static void SampleNearestRgba(const uint8_t* data, int w, int h, float u, float v,
                           float& r, float& g, float& b)
    {
        r = 0.0f;
        g = 0.0f;
        b = 0.0f;
        if(!data || w <= 0 || h <= 0)
        {
            return;
        }
        v = 1.0f - v;
        u = std::clamp(u, 0.0f, 1.0f);
        v = std::clamp(v, 0.0f, 1.0f);
        const int ix = std::clamp((int)(u * (float)(w - 1) + 0.5f), 0, w - 1);
        const int iy = std::clamp((int)(v * (float)(h - 1) + 0.5f), 0, h - 1);
        const uint8_t* p = data + ((size_t)iy * (size_t)w + (size_t)ix) * 4u;
        r = (float)p[0];
        g = (float)p[1];
        b = (float)p[2];
    }

    static float FalloffWeight(float dist_mm, float max_mm, float coverage, float softness, float curve, bool inverted)
    {
        coverage = std::max(coverage, 0.0f);
        if(coverage <= 0.0001f || max_mm <= 0.0f)
        {
            return 0.0f;
        }
        const float curve_clamped = std::clamp(curve, 0.25f, 4.0f);
        if(inverted)
        {
            // Bright near Reach origin (display plane centre), dark past Reach.
            // Softness grows a flat core; curve shapes the fade.
            const float range = std::max(max_mm * coverage, 10.0f);
            if(dist_mm >= range)
            {
                return 0.0f;
            }
            float nd = std::clamp(dist_mm / range, 0.0f, 1.0f);
            nd = powf(nd, curve_clamped);
            const float plateau = std::clamp(softness / 100.0f, 0.0f, 0.95f);
            if(nd <= plateau)
            {
                return 1.0f;
            }
            float t = std::clamp((nd - plateau) / std::max(1.0f - plateau, 1e-4f), 0.0f, 1.0f);
            t = t * t * (3.0f - 2.0f * t);
            return 1.0f - t;
        }
        if(coverage >= 0.999f)
        {
            return 1.0f;
        }
        float nd = std::clamp(dist_mm / std::max(max_mm, 1.0f), 0.0f, 1.0f);
        nd = powf(nd, curve_clamped);
        float boundary = std::max(0.0f, 1.0f - coverage);
        if(boundary <= 0.0005f)
        {
            return 1.0f;
        }
        float feather_band = std::clamp(softness / 100.0f, 0.0f, 0.95f) * 0.5f;
        float fade_start = std::max(0.0f, boundary - feather_band);
        float t = std::clamp((nd - fade_start) / std::max(boundary - fade_start, 1e-5f), 0.0f, 1.0f);
        t = t * t * (3.0f - 2.0f * t);
        return t;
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

    /* True if screen UV lands in any enabled zone (OR of rectangles).
       Do not use a bounding-box union — left+right strips would fill the middle. */
    static bool UvInEnabledCaptureZones(float u, float v, const ScreenMirror::MonitorSettings& mon)
    {
        bool any_enabled = false;
        for(size_t i = 0; i < mon.capture_zones.size(); ++i)
        {
            const CaptureZone& z = mon.capture_zones[i];
            if(!z.enabled)
            {
                continue;
            }
            any_enabled = true;
            if(u >= z.u_min && u <= z.u_max && v >= z.v_min && v <= z.v_max)
            {
                return true;
            }
        }
        return !any_enabled;
    }

    static std::shared_ptr<CapturedFrame> ClosestFrameAtOrBefore(
        const std::deque<std::shared_ptr<CapturedFrame>>& dq,
        uint64_t target_ms)
    {
        std::shared_ptr<CapturedFrame> best;
        uint64_t best_delta = std::numeric_limits<uint64_t>::max();
        for(size_t i = 0; i < dq.size(); ++i)
        {
            const std::shared_ptr<CapturedFrame>& fr = dq[i];
            if(!fr || !fr->valid)
            {
                continue;
            }
            if(fr->timestamp_ms > target_ms)
            {
                continue;
            }
            uint64_t delta = target_ms - fr->timestamp_ms;
            if(delta < best_delta)
            {
                best_delta = delta;
                best = fr;
            }
        }
        if(best)
        {
            return best;
        }
        return dq.empty() ? std::shared_ptr<CapturedFrame>() : dq.front();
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
            AddFrameToHistory(capture_id, frame);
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
        sm.cal_rgba = nullptr;
        sm.cal_w = 0;
        sm.cal_h = 0;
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
            sm.cal_rgba = GetCalibrationPatternBuffer(sm.cal_w, sm.cal_h);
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

RGBColor ScreenMirror::CalculateColorGrid(float x, float y, float z, float time, const GridContext3D& grid)
{
    (void)time;
    if(EffectGridSampleOutsideVolume(x, y, z, grid))
    {
        return ToRGBColor(0, 0, 0);
    }
    if(sample_tick_.empty())
    {
        return ToRGBColor(0, 0, 0);
    }

    const Vector3D led{x, y, z};
    float acc_r = 0.0f;
    float acc_g = 0.0f;
    float acc_b = 0.0f;
    float acc_w = 0.0f;

    for(size_t i = 0; i < sample_tick_.size(); ++i)
    {
        SampleMonitor& sm = sample_tick_[i];
        if(!sm.plane || !sm.settings)
        {
            continue;
        }
        const MonitorSettings& s = *sm.settings;
        Geometry3D::PlaneProjection proj = Geometry3D::SpatialMapToScreen(led, *sm.plane, tick_scale_mm_);
        if(!proj.is_valid)
        {
            continue;
        }
        float u = proj.u;
        float v = proj.v;
        if(!UvInEnabledCaptureZones(u, v, s))
        {
            continue;
        }

        /* Spatial v=1 is screen top (flipped on sample). Per-side crop: clamp into
           the active content rect (nearest content edge). Convex SpatialMapToScreen
           already chose the sample UV. */
        const float top_c = std::clamp(s.black_bar_top_percent, 0.0f, 49.0f) / 100.0f;
        const float bottom_c = std::clamp(s.black_bar_bottom_percent, 0.0f, 49.0f) / 100.0f;
        const float left_c = std::clamp(s.black_bar_left_percent, 0.0f, 49.0f) / 100.0f;
        const float right_c = std::clamp(s.black_bar_right_percent, 0.0f, 49.0f) / 100.0f;
        u = std::clamp(u, left_c, 1.0f - right_c);
        v = std::clamp(v, bottom_c, 1.0f - top_c);

        Vector3D d{
            led.x - sm.falloff_origin.x,
            led.y - sm.falloff_origin.y,
            led.z - sm.falloff_origin.z
        };
        float dist_mm = GridUnitsToMM(std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z), tick_scale_mm_);
        float weight = FalloffWeight(dist_mm, sm.max_distance_mm, s.scale, s.edge_softness,
                                      s.falloff_curve_exponent, s.scale_inverted);
        if(weight <= 0.01f)
        {
            continue;
        }

        const uint8_t* rgba = nullptr;
        int fw = 0;
        int fh = 0;
        if(sm.calibration && sm.cal_rgba)
        {
            rgba = sm.cal_rgba;
            fw = sm.cal_w;
            fh = sm.cal_h;
        }
        else
        {
            std::shared_ptr<CapturedFrame> fr = sm.latest;
            if(sm.wave_speed >= 0.1f)
            {
                const std::string capture_id = sm.plane->GetCaptureSourceId();
                std::unordered_map<std::string, FrameHistory>::iterator hist_it = capture_history.find(capture_id);
                if(hist_it != capture_history.end() && !hist_it->second.frames.empty())
                {
                    const float delay_ms = dist_mm / std::max(sm.wave_speed, 0.1f);
                    uint64_t newest = hist_it->second.frames.back()->timestamp_ms;
                    uint64_t target = newest;
                    if(delay_ms > 0.0f && newest > (uint64_t)delay_ms)
                    {
                        target = newest - (uint64_t)delay_ms;
                    }
                    fr = ClosestFrameAtOrBefore(hist_it->second.frames, target);
                }
            }
            if(fr && fr->valid && !fr->data.empty())
            {
                rgba = fr->data.data();
                fw = fr->width;
                fh = fr->height;
            }
        }
        if(!rgba || fw <= 0 || fh <= 0)
        {
            continue;
        }

        float r = 0.0f;
        float g = 0.0f;
        float b = 0.0f;
        SampleNearestRgba(rgba, fw, fh, u, v, r, g, b);
        GradeRgb(r, g, b,
                 s.brightness_multiplier,
                 s.brightness_threshold,
                 s.white_rolloff,
                 s.vibrance,
                 s.led_output_gain_r,
                 s.led_output_gain_g,
                 s.led_output_gain_b);
        acc_r += weight * r;
        acc_g += weight * g;
        acc_b += weight * b;
        acc_w += weight;
    }

    if(acc_w <= 0.01f)
    {
        return ToRGBColor(0, 0, 0);
    }
    float total_r = acc_r / acc_w;
    float total_g = acc_g / acc_w;
    float total_b = acc_b / acc_w;

    if(smooth_ms_ > 0.1f)
    {
        LEDKey key = MakeLEDKey(x, y, z);
        LEDState& state = led_states[key];

        static const std::chrono::steady_clock::time_point smooth_clock_start = std::chrono::steady_clock::now();
        std::chrono::steady_clock::time_point now_tp = std::chrono::steady_clock::now();
        uint64_t tick_ms = (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
                                 now_tp - smooth_clock_start)
                                 .count();

        if(state.smooth_last_tick_ms == 0)
        {
            state.r = total_r;
            state.g = total_g;
            state.b = total_b;
            state.smooth_last_tick_ms = tick_ms;
        }
        else
        {
            uint64_t dt_ms_u64 = (tick_ms > state.smooth_last_tick_ms) ? (tick_ms - state.smooth_last_tick_ms) : 0;
            if(dt_ms_u64 == 0)
            {
                dt_ms_u64 = 1;
            }
            float dt = (float)dt_ms_u64;
            float tau = smooth_ms_;
            float alpha = dt / (tau + dt);
            state.r += alpha * (total_r - state.r);
            state.g += alpha * (total_g - state.g);
            state.b += alpha * (total_b - state.b);
            state.smooth_last_tick_ms = tick_ms;
            total_r = state.r;
            total_g = state.g;
            total_b = state.b;
        }
    }
    else
    {
        led_states.erase(MakeLEDKey(x, y, z));
    }

    return ToRGBColor((uint8_t)std::clamp((int)std::lround(total_r), 0, 255),
                      (uint8_t)std::clamp((int)std::lround(total_g), 0, 255),
                      (uint8_t)std::clamp((int)std::lround(total_b), 0, 255));
}

void ScreenMirror::AddFrameToHistory(const std::string& capture_id, const std::shared_ptr<CapturedFrame>& frame)
{
    if(capture_id.empty() || !frame || !frame->valid)
    {
        return;
    }

    FrameHistory& history = capture_history[capture_id];
    if(!history.frames.empty() && history.frames.back()->frame_id == frame->frame_id)
    {
        return;
    }

    history.frames.push_back(frame);

    uint64_t retention_ms = (uint64_t)GetHistoryRetentionMs();
    uint64_t cutoff = (frame->timestamp_ms > retention_ms) ? frame->timestamp_ms - retention_ms : 0;

    while(history.frames.size() > 1 && history.frames.front()->timestamp_ms < cutoff)
    {
        history.frames.pop_front();
    }

    const size_t max_frames = 180;
    if(history.frames.size() > max_frames)
    {
        history.frames.pop_front();
    }
}

float ScreenMirror::GetHistoryRetentionMs() const
{
    float max_retention = 600.0f;

    for(std::map<std::string, MonitorSettings>::const_iterator it = monitor_settings.begin();
        it != monitor_settings.end();
        ++it)
    {
        const MonitorSettings& mon_settings = it->second;
        if(!mon_settings.enabled)
        {
            continue;
        }

        float monitor_retention = std::max(mon_settings.wave_decay_ms * 3.0f, mon_settings.smoothing_time_ms * 3.0f);
        float speed = ResolveWaveSpeedMmPerMs(mon_settings.wave_time_to_edge_sec,
                                             mon_settings.propagation_speed_mm_per_ms,
                                             kWaveHistoryDistanceMm);
        if(speed >= 0.1f)
        {
            monitor_retention = std::max(monitor_retention,
                                         WaveHistorySpanMs(speed, kWaveHistoryDistanceMm, mon_settings.wave_decay_ms));
        }
        max_retention = std::max(max_retention, monitor_retention);
    }

    return std::max(max_retention, 600.0f);
}

ScreenMirror::LEDKey ScreenMirror::MakeLEDKey(float x, float y, float z) const
{
    const float quantize_scale = 1000.0f;
    LEDKey key;
    key.x = (int)std::lround(x * quantize_scale);
    key.y = (int)std::lround(y * quantize_scale);
    key.z = (int)std::lround(z * quantize_scale);
    return key;
}

bool ScreenMirror::TryFillGpuRoomGridOverlayLayer(GpuRoomGridOverlayLayer& out,
                                                  const GridContext3D& grid,
                                                  float /*time_sec*/)
{
    if(!OverlayLayerAbiOk(out))
    {
        return false; /* caller built against another layout — skip, never overwrite */
    }
    /* GPU overlay mirrors CalculateColorGrid per plane. Frames are downsampled (nearest,
       stride) for the preview lattice — denser than LED path needs, still cheap vs capture. */
    constexpr int kOverlayMaxW = 640;
    constexpr int kOverlayMaxH = 360;

    out = GpuRoomGridOverlayLayer{};
    out.kind = GpuRoomGridOverlayLayer::KindScreenMirror;
    FillOverlayVolumeFrame(out, grid);
    out.sample_room = false;
    out.grid_scale_mm = tick_scale_mm_;

    struct Src
    {
        const uint8_t* rgba;
        int w;
        int h;
        int ow;
        int oh;
    };
    std::vector<Src> srcs;
    int tex_w = 1;
    int tex_h = 0;
    for(const SampleMonitor& sm : sample_tick_)
    {
        if((int)out.screen_planes.size() >= GpuRoomGridOverlayLayer::kMaxScreenPlanes)
        {
            break;
        }
        if(!sm.plane || !sm.settings)
        {
            continue;
        }
        const uint8_t* rgba = nullptr;
        int fw = 0;
        int fh = 0;
        if(sm.calibration && sm.cal_rgba)
        {
            rgba = sm.cal_rgba;
            fw = sm.cal_w;
            fh = sm.cal_h;
        }
        else if(sm.latest && sm.latest->valid && !sm.latest->data.empty())
        {
            rgba = sm.latest->data.data();
            fw = sm.latest->width;
            fh = sm.latest->height;
        }
        if(!rgba || fw <= 0 || fh <= 0)
        {
            continue;
        }
        const MonitorSettings& s = *sm.settings;
        const int ow = std::min(fw, kOverlayMaxW);
        const int oh = std::min(fh, kOverlayMaxH);

        GpuRoomGridOverlayLayer::ScreenPlane p;
        p.frame_w = ow;
        p.frame_h = oh;
        p.row0 = tex_h;
        const Transform3D& tr = sm.plane->GetTransform();
        p.pos[0] = tr.position.x;
        p.pos[1] = tr.position.y;
        p.pos[2] = tr.position.z;
        /* Rotation columns from the LED-path transform itself (position 0, scale 1). */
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
        p.half_w = 0.5f * std::max(MMToGridUnits(sm.plane->GetWidthMM(), tick_scale_mm_), 1e-4f);
        p.half_h = 0.5f * std::max(MMToGridUnits(sm.plane->GetHeightMM(), tick_scale_mm_), 1e-4f);

        for(const CaptureZone& z : s.capture_zones)
        {
            if(!z.enabled || p.zone_count >= GpuRoomGridOverlayLayer::kMaxScreenZones)
            {
                continue;
            }
            p.zones[p.zone_count][0] = z.u_min;
            p.zones[p.zone_count][1] = z.u_max;
            p.zones[p.zone_count][2] = z.v_min;
            p.zones[p.zone_count][3] = z.v_max;
            ++p.zone_count;
        }
        p.crop[0] = std::clamp(s.black_bar_left_percent, 0.0f, 49.0f) / 100.0f;
        p.crop[1] = 1.0f - std::clamp(s.black_bar_right_percent, 0.0f, 49.0f) / 100.0f;
        p.crop[2] = std::clamp(s.black_bar_bottom_percent, 0.0f, 49.0f) / 100.0f;
        p.crop[3] = 1.0f - std::clamp(s.black_bar_top_percent, 0.0f, 49.0f) / 100.0f;
        p.max_mm = sm.max_distance_mm;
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
        out.screen_planes.push_back(p);
        srcs.push_back(Src{rgba, fw, fh, ow, oh});
        tex_w = std::max(tex_w, ow);
        tex_h += oh;
    }
    if(out.screen_planes.empty() || tex_h <= 0)
    {
        return false;
    }

    out.tex_w = tex_w;
    out.tex_h = tex_h;

    /* GPU NEAREST scale into durable handoff. Pool warm → fail closed (no CPU dual). */
    if(SpatialOffscreenGlPool::hostContextReady())
    {
        SpatialOffscreenGlPool::Session gl;
        if(!gl)
        {
            return false;
        }
        overlay_handoff_.releaseDeferred();
        if(!overlay_handoff_.beginCompositeRgba8(tex_w, tex_h))
        {
            return false;
        }
        for(size_t pi = 0; pi < srcs.size(); ++pi)
        {
            const Src& s = srcs[pi];
            const int row0 = out.screen_planes[pi].row0;
            if(!overlay_handoff_.compositePlaneRgba8(s.rgba, s.w, s.h, 0, row0, s.ow, s.oh))
            {
                return false;
            }
        }
        if(overlay_handoff_.empty())
        {
            return false;
        }
        out.pool_src_tex = overlay_handoff_.textureId();
        out.pool_src_w = tex_w;
        out.pool_src_h = tex_h;
        out.pool_src_flip_y = false;
        out.atlas_rgba.clear();
        return true;
    }

    /* Pool cold (viewport GL not up yet) — CPU pack is the only path. */
    out.atlas_rgba.assign((size_t)tex_w * (size_t)tex_h * 4u, 0);
    for(size_t pi = 0; pi < srcs.size(); ++pi)
    {
        const Src& s = srcs[pi];
        const int row0 = out.screen_planes[pi].row0;
        for(int y = 0; y < s.oh; ++y)
        {
            const int sy = (s.oh <= 1) ? 0 : (int)std::lround((float)y * (float)(s.h - 1) / (float)(s.oh - 1));
            for(int x = 0; x < s.ow; ++x)
            {
                const int sx = (s.ow <= 1) ? 0 : (int)std::lround((float)x * (float)(s.w - 1) / (float)(s.ow - 1));
                const uint8_t* src = s.rgba + ((size_t)sy * (size_t)s.w + (size_t)sx) * 4u;
                uint8_t* dst = out.atlas_rgba.data() + ((size_t)(row0 + y) * (size_t)tex_w + (size_t)x) * 4u;
                dst[0] = src[0];
                dst[1] = src[1];
                dst[2] = src[2];
                dst[3] = 255;
            }
        }
    }
    return true;
}
