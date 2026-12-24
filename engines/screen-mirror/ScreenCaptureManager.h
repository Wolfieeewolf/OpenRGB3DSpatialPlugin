// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SCREENCAPTUREMANAGER_H
#define SCREENCAPTUREMANAGER_H

#include <memory>
#include <string>
#include <vector>
#include <map>
#include <mutex>
#include <atomic>
#include <thread>
#include <cstdint>
#include <functional>

/** How often a screen preview in the UI redraws (20 times a second). */
inline constexpr int kScreenPreviewTimerMs = 50;

struct CaptureSourceInfo
{
    std::string     id;
    std::string     name;
    int             width = 0;
    int             height = 0;
    int             x = 0;
    int             y = 0;
    int             display_number = 0;
    bool            is_primary = false;
    bool            is_available = false;
};

struct CapturedFrame
{
    std::vector<uint8_t>    data;
    int                     width;
    int                     height;
    uint64_t                frame_id;
    uint64_t                timestamp_ms;
    bool                    valid;

    CapturedFrame()
        : width(0), height(0), frame_id(0), timestamp_ms(0), valid(false)
    {}
};

class ScreenCaptureManager
{
public:
    static ScreenCaptureManager& Instance();
    bool Initialize();
    void Shutdown();
    bool IsInitialized() const { return initialized; }
    void RefreshSources();
    std::vector<CaptureSourceInfo> GetAvailableSources() const;
    bool StartCapture(const std::string& source_id);
    bool IsCapturing(const std::string& source_id) const;
    std::shared_ptr<CapturedFrame> GetLatestFrame(const std::string& source_id) const;

    void BeginRenderTickSnapshot();
    void EndRenderTickSnapshot();
    void SetDownscaleResolution(int width, int height);
    void SetTargetFPS(int fps);
    void SetWindowsCaptureBackendMode(int mode);
    void SetCaptureSessionActive(bool active);
    bool IsCaptureSessionActive() const { return capture_session_active.load(); }

    /* Wayland: the portal's restore token remembers which monitors the user agreed to share,
       so the dialog only appears once. The saver is called whenever the portal issues a new one. */
    void SetScreenShareRestoreToken(const std::string& token) { screen_share_token = token; }
    void SetScreenShareTokenSaver(std::function<void(const std::string&)> saver) { screen_share_token_saver = std::move(saver); }

private:
    ScreenCaptureManager();
    ~ScreenCaptureManager();

    ScreenCaptureManager(const ScreenCaptureManager&) = delete;
    ScreenCaptureManager& operator=(const ScreenCaptureManager&) = delete;

    bool InitializePlatform();
    void ShutdownPlatform();
    void EnumerateSourcesPlatform();
    bool StartCapturePlatform(const std::string& source_id);
    void StopCapturePlatform(const std::string& source_id);
    void CaptureThreadFunction(const std::string& source_id);
    std::atomic<bool>                       initialized;
    std::atomic<bool>                       capture_session_active;
    std::atomic<int>                        target_width;
    std::atomic<int>                        target_height;
    std::atomic<int>                        target_fps;
    std::atomic<int>                        windows_capture_backend_mode;

    mutable std::mutex                      sources_mutex;
    std::map<std::string, CaptureSourceInfo> sources;

    mutable std::mutex                      frames_mutex;
    std::map<std::string, std::shared_ptr<CapturedFrame>> latest_frames;
    mutable bool                            render_tick_snapshot_active;
    mutable std::map<std::string, std::shared_ptr<CapturedFrame>> render_tick_snapshot;

    mutable std::mutex                      threads_mutex;
    std::map<std::string, std::thread>      capture_threads;
    std::map<std::string, std::atomic<bool>> capture_active;

    std::string                             screen_share_token;
    std::function<void(const std::string&)> screen_share_token_saver;
};

#endif
