// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SCREENCAPTUREMANAGER_H
#define SCREENCAPTUREMANAGER_H

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

/** How often a screen preview in the UI redraws (20 times a second). */
inline constexpr int kScreenPreviewTimerMs = 50;

struct CaptureSourceInfo
{
    std::string id;                 /* "screen_0", ... */
    std::string name;
    int         width = 0;          /* real pixels */
    int         height = 0;
    int         x = 0;
    int         y = 0;
    int         display_number = 0; /* from 1 */
    bool        is_primary = false;
};

/** One picture of a screen: RGBA8, top row first. */
struct CapturedFrame
{
    std::vector<uint8_t> data;
    int                  width = 0;
    int                  height = 0;
    uint64_t             frame_id = 0; /* never the same twice */
    const char*          way = "";     /* how it was captured, when there is a choice: "DXGI" or "GDI" */
};

/** What an effect wants of the captures. */
struct CaptureWish
{
    int width = 0;           /* pictures no bigger than this */
    int height = 0;
    int fps = 0;
    int windows_backend = 0; /* 0 desktop duplication (DXGI) with GDI to fall back on, 1 DXGI only, 2 GDI only */
};

/** Captures screens, one thread each, while an effect that shows them plays. */
class ScreenCaptureManager
{
public:
    static ScreenCaptureManager& Instance();

    /** GUI thread. */
    void RefreshSources();
    std::vector<CaptureSourceInfo> GetAvailableSources() const;

    /** GUI thread. Off: stops every capture and forgets its pictures. */
    void SetCaptureSessionActive(bool active);
    bool IsCaptureSessionActive() const { return capture_session_active.load(); }

    /** Only while the session is active. */
    bool StartCapture(const std::string& source_id);
    bool IsCapturing(const std::string& source_id) const;
    /** A screen nobody asks a picture of rests until somebody does again. */
    std::shared_ptr<CapturedFrame> GetLatestFrame(const std::string& source_id) const;

    /** Between the two, GetLatestFrame() gives everyone the same picture. */
    void BeginRenderTickSnapshot();
    void EndRenderTickSnapshot();

    /** Every playing effect, once per rendered frame. From the next frame on captures are as big and as
     *  fast as any of them wants. */
    void Ask(const CaptureWish& wish);

    /* Wayland: the portal's restore token remembers which monitors the user agreed to share,
       so the dialog only appears once. The saver is called whenever the portal issues a new one. */
    void SetScreenShareRestoreToken(const std::string& token) { screen_share_token = token; }
    void SetScreenShareTokenSaver(std::function<void(const std::string&)> saver) { screen_share_token_saver = std::move(saver); }

private:
    ScreenCaptureManager() = default;
    ~ScreenCaptureManager();

    ScreenCaptureManager(const ScreenCaptureManager&) = delete;
    ScreenCaptureManager& operator=(const ScreenCaptureManager&) = delete;

    void StopAll();
    void StartPlatform();
    void StopPlatform();
    struct Capture;
    void CaptureThread(const CaptureSourceInfo& source, const Capture& capture);
    bool IsResting(const std::string& source_id, const Capture& capture);
    void Publish(const std::string& source_id, const std::shared_ptr<CapturedFrame>& frame);

    std::atomic<bool> capture_session_active{false};
    std::atomic<int>  target_width{480};
    std::atomic<int>  target_height{270};
    std::atomic<int>  target_fps{30};
    std::atomic<int>  windows_capture_backend_mode{0};

    mutable std::mutex                       sources_mutex;
    std::map<std::string, CaptureSourceInfo> sources;

    mutable std::mutex                                    frames_mutex;
    std::map<std::string, std::shared_ptr<CapturedFrame>> latest_frames;
    bool                                                  render_tick_snapshot_active = false;
    std::map<std::string, std::shared_ptr<CapturedFrame>> render_tick_snapshot;
    uint64_t                                              next_frame_id = 1;
    CaptureWish                                           wished; /* so far this rendered frame */

    struct Capture
    {
        std::atomic<bool> running{true};
        mutable std::atomic<std::chrono::steady_clock::time_point> asked{std::chrono::steady_clock::now()};
        std::thread       thread;
    };
    mutable std::mutex             captures_mutex;
    std::map<std::string, Capture> captures;

    std::string                             screen_share_token;
    std::function<void(const std::string&)> screen_share_token_saver;
};

#endif
