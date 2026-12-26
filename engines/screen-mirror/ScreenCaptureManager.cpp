// SPDX-License-Identifier: GPL-2.0-or-later

#include "ScreenCaptureManager.h"
#include "PluginLog.h"
#include "ScreenCaptureSize.h"
#ifdef _WIN32
#include "ScreenGrabWindows.h"
#else
#include "WaylandScreenCast.h"

#include <QImage>
#include <QMetaObject>
#include <QObject>
#endif

#include <QGuiApplication>
#include <QScreen>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <set>

using Clock = std::chrono::steady_clock;

/** How often a resting capture looks whether it is wanted again. */
constexpr std::chrono::milliseconds kRest(50);

ScreenCaptureManager& ScreenCaptureManager::Instance()
{
    static ScreenCaptureManager instance;
    return instance;
}

ScreenCaptureManager::~ScreenCaptureManager()
{
    StopAll();
}

void ScreenCaptureManager::RefreshSources()
{
    std::map<std::string, CaptureSourceInfo> found;
    const QList<QScreen*> screens = QGuiApplication::screens();
    for(int i = 0; i < screens.size(); ++i)
    {
        const QScreen* const screen = screens[i];
        const QRect area = screen->geometry(); /* its corner in real pixels on Windows, its size never */
        CaptureSourceInfo info;
        info.id             = "screen_" + std::to_string(i);
        info.name           = screen->name().toStdString();
        info.width          = qRound(area.width() * screen->devicePixelRatio());
        info.height         = qRound(area.height() * screen->devicePixelRatio());
        info.x              = area.x();
        info.y              = area.y();
        info.display_number = i + 1;
        info.is_primary     = screen == QGuiApplication::primaryScreen();
        found[info.id] = info;
    }
    std::lock_guard<std::mutex> lock(sources_mutex);
    sources.swap(found);
}

std::vector<CaptureSourceInfo> ScreenCaptureManager::GetAvailableSources() const
{
    std::lock_guard<std::mutex> lock(sources_mutex);
    std::vector<CaptureSourceInfo> result;
    for(const std::pair<const std::string, CaptureSourceInfo>& source : sources)
    {
        result.push_back(source.second);
    }
    return result;
}

void ScreenCaptureManager::SetCaptureSessionActive(bool active)
{
    if(capture_session_active.exchange(active) == active)
    {
        return;
    }
    if(active)
    {
        StartPlatform();
        RefreshSources();
    }
    else
    {
        StopAll();
    }
}

void ScreenCaptureManager::StopAll()
{
    std::map<std::string, Capture> stopping;
    {
        std::lock_guard<std::mutex> lock(captures_mutex);
        stopping.swap(captures);
    }
    for(std::pair<const std::string, Capture>& capture : stopping)
    {
        capture.second.running.store(false);
    }
    for(std::pair<const std::string, Capture>& capture : stopping)
    {
        capture.second.thread.join();
    }
    StopPlatform();

    std::lock_guard<std::mutex> lock(frames_mutex);
    latest_frames.clear();
    render_tick_snapshot.clear();
    render_tick_snapshot_active = false;
}

bool ScreenCaptureManager::StartCapture(const std::string& source_id)
{
    if(!capture_session_active.load())
    {
        return false;
    }
    CaptureSourceInfo source;
    {
        std::lock_guard<std::mutex> lock(sources_mutex);
        const std::map<std::string, CaptureSourceInfo>::const_iterator found = sources.find(source_id);
        if(found == sources.end())
        {
            static std::set<std::string> warned; /* asked for again every frame */
            if(warned.insert(source_id).second)
            {
                LOG_WARNING("[ScreenCapture] There is no screen '%s' (%d screens)", source_id.c_str(), (int)sources.size());
            }
            return false;
        }
        source = found->second;
    }

    std::lock_guard<std::mutex> lock(captures_mutex);
    if(!captures.count(source_id))
    {
        Capture& capture = captures[source_id];
        capture.thread = std::thread([this, source, &capture]() { CaptureThread(source, capture); });
    }
    return true;
}

bool ScreenCaptureManager::IsCapturing(const std::string& source_id) const
{
    std::lock_guard<std::mutex> lock(captures_mutex);
    return captures.count(source_id) != 0;
}

void ScreenCaptureManager::Publish(const std::string& source_id, const std::shared_ptr<CapturedFrame>& frame)
{
    std::lock_guard<std::mutex> lock(frames_mutex);
    frame->frame_id = next_frame_id++;
    latest_frames[source_id] = frame;
}

/** Nobody wanted a picture lately. Its last one is forgotten, so an old one never shows up later. */
bool ScreenCaptureManager::IsResting(const std::string& source_id, const Capture& capture)
{
    constexpr std::chrono::seconds kPatience(2);
    if(Clock::now() - capture.asked.load() < kPatience)
    {
        return false;
    }
    std::lock_guard<std::mutex> lock(frames_mutex);
    latest_frames.erase(source_id);
    return true;
}

std::shared_ptr<CapturedFrame> ScreenCaptureManager::GetLatestFrame(const std::string& source_id) const
{
    {
        std::lock_guard<std::mutex> lock(captures_mutex);
        const std::map<std::string, Capture>::const_iterator capture = captures.find(source_id);
        if(capture != captures.end())
        {
            capture->second.asked.store(Clock::now());
        }
    }
    std::lock_guard<std::mutex> lock(frames_mutex);
    for(const std::map<std::string, std::shared_ptr<CapturedFrame>>* frames : {&render_tick_snapshot, &latest_frames})
    {
        if(frames == &render_tick_snapshot && !render_tick_snapshot_active)
        {
            continue;
        }
        const std::map<std::string, std::shared_ptr<CapturedFrame>>::const_iterator found = frames->find(source_id);
        if(found != frames->end())
        {
            return found->second;
        }
    }
    return nullptr;
}

void ScreenCaptureManager::BeginRenderTickSnapshot()
{
    std::lock_guard<std::mutex> lock(frames_mutex);
    render_tick_snapshot = latest_frames;
    render_tick_snapshot_active = true;
    if(wished.width > 0)
    {
        target_width.store(wished.width);
        target_height.store(wished.height);
        target_fps.store(std::clamp(wished.fps, 1, 360));
        windows_capture_backend_mode.store(wished.windows_backend);
        wished = CaptureWish();
    }
}

void ScreenCaptureManager::EndRenderTickSnapshot()
{
    std::lock_guard<std::mutex> lock(frames_mutex);
    render_tick_snapshot_active = false;
    render_tick_snapshot.clear();
}

void ScreenCaptureManager::Ask(const CaptureWish& wish)
{
    std::lock_guard<std::mutex> lock(frames_mutex);
    wished.width           = std::max(wished.width, wish.width);
    wished.height          = std::max(wished.height, wish.height);
    wished.fps             = std::max(wished.fps, wish.fps);
    wished.windows_backend = wish.windows_backend; /* there can only be one: the last layer's */
}

#ifdef _WIN32

void ScreenCaptureManager::StartPlatform()
{
}

void ScreenCaptureManager::StopPlatform()
{
}

void ScreenCaptureManager::CaptureThread(const CaptureSourceInfo& source, const Capture& capture)
{
    /* Duplication that gives no first picture for this long won't. */
    constexpr std::chrono::milliseconds kFirstFrame(1500);
    /* With GDI to fall back on, stay there a while: changing over and back flickers. */
    constexpr std::chrono::milliseconds kRetryAuto(5000);
    constexpr std::chrono::milliseconds kRetryDxgiOnly(1000);
    constexpr int kAuto = 0;
    constexpr int kDxgiOnly = 1;
    constexpr int kGdiOnly = 2;

    ScreenGrabWindows screen;
    int asked_mode   = -1;
    int asked_width  = 0;
    int asked_height = 0;
    Clock::time_point opened;
    Clock::time_point next_open; /* not before this */
    bool warned = false;
    while(capture.running.load())
    {
        const Clock::time_point start = Clock::now();
        const int mode   = windows_capture_backend_mode.load();
        const int width  = target_width.load();
        const int height = target_height.load();
        if(IsResting(source.id, capture))
        {
            screen.Close();
            std::this_thread::sleep_for(kRest);
            continue;
        }
        if(mode != asked_mode || width != asked_width || height != asked_height)
        {
            /* Duplication only gives a picture when the screen changes, and one when it is opened. */
            asked_mode   = mode;
            asked_width  = width;
            asked_height = height;
            next_open    = start;
            warned       = false;
            screen.Close();
        }
        RECT area{};
        const HMONITOR monitor = ScreenGrabWindows::MonitorAt(source.x, source.y, area);
        const std::shared_ptr<CapturedFrame> frame = std::make_shared<CapturedFrame>();
        bool got_frame = false;

        if(mode == kGdiOnly || !monitor)
        {
            screen.Close();
        }
        else if(!screen.IsOpen() && start >= next_open)
        {
            opened    = start;
            next_open = start + (mode == kDxgiOnly ? kRetryDxgiOnly : kRetryAuto);
            screen.Open(monitor);
        }
        if(screen.IsOpen())
        {
            const ScreenGrabWindows::Result result = screen.Grab(width, height, *frame);
            got_frame = result == ScreenGrabWindows::Result::Frame;
            frame->way = "DXGI";
            if(result == ScreenGrabWindows::Result::Unchanged && !screen.HasFrame() && start - opened >= kFirstFrame)
            {
                screen.Close();
            }
            if(!screen.IsOpen())
            {
                next_open = start + (mode == kDxgiOnly ? kRetryDxgiOnly : kRetryAuto);
            }
        }
        if(!screen.IsOpen() && monitor && mode != kDxgiOnly)
        {
            got_frame = ScreenGrabWindows::GrabGdi(area, width, height, *frame);
            frame->way = "GDI";
        }

        if(got_frame)
        {
            Publish(source.id, frame);
        }
        if(screen.IsOpen())
        {
            warned = false;
        }
        else if(mode != kGdiOnly && !warned)
        {
            warned = true;
            LOG_WARNING("[ScreenCapture] '%s' can't be captured by DXGI now%s", source.id.c_str(),
                        mode == kAuto && got_frame ? "; using GDI" : "");
        }
        std::this_thread::sleep_until(start + std::chrono::milliseconds(1000 / target_fps.load()));
    }
}

#else

/* Receives grab requests on the GUI thread. Deleting it drops requests still queued, so none
   can run after the capture threads stop or the plugin unloads. */
static QObject* g_grab_context = nullptr;

#if defined(Q_OS_LINUX) && defined(SPATIAL_HAVE_PIPEWIRE)
/* Created and deleted with the capture session, on the GUI thread; capture threads are joined
   before it goes away. */
static WaylandScreenCast* g_screen_cast = nullptr;
#endif

void ScreenCaptureManager::StartPlatform()
{
    g_grab_context = new QObject();
#if defined(Q_OS_LINUX) && defined(SPATIAL_HAVE_PIPEWIRE)
    if(WaylandScreenCast::IsUsable())
    {
        g_screen_cast = new WaylandScreenCast();
        g_screen_cast->SetRestoreToken(QString::fromStdString(screen_share_token));
        g_screen_cast->SetTokenSaver([this](const QString& token) {
            screen_share_token = token.toStdString();
            if(screen_share_token_saver)
            {
                screen_share_token_saver(screen_share_token);
            }
        });
    }
#endif
}

void ScreenCaptureManager::StopPlatform()
{
#if defined(Q_OS_LINUX) && defined(SPATIAL_HAVE_PIPEWIRE)
    delete g_screen_cast;
    g_screen_cast = nullptr;
#endif
    delete g_grab_context;
    g_grab_context = nullptr;
}

namespace
{
struct GrabRequest
{
    std::mutex              mutex;
    std::condition_variable ready;
    QImage                  image;
    bool                    done = false;
};
} // namespace

/* QScreen::grabWindow and QPixmap belong to the GUI thread. Waits in short steps so a stop
   request (which joins this thread from the GUI thread) can never deadlock. Null: no picture. */
static QImage GrabScreenFromWorker(int screen_index, const std::atomic<bool>& running)
{
    const std::shared_ptr<GrabRequest> request = std::make_shared<GrabRequest>();
    QMetaObject::invokeMethod(g_grab_context, [request, screen_index]() {
        const QList<QScreen*> screens = QGuiApplication::screens();
        /* All of this one screen: grabWindow counts from its own corner. */
        const QImage grabbed = screen_index < screens.size() ? screens[screen_index]->grabWindow(0).toImage() : QImage();
        std::lock_guard<std::mutex> lock(request->mutex);
        request->image = grabbed;
        request->done  = true;
        request->ready.notify_one();
    }, Qt::QueuedConnection);

    std::unique_lock<std::mutex> lock(request->mutex);
    while(!request->done && running.load())
    {
        request->ready.wait_for(lock, std::chrono::milliseconds(20));
    }
    return request->image;
}

static void WaitUntilStopped(const std::atomic<bool>& running)
{
    while(running.load())
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}

void ScreenCaptureManager::CaptureThread(const CaptureSourceInfo& source, const Capture& capture)
{
    const int screen_index = source.display_number - 1;
    const bool wayland = QGuiApplication::platformName().startsWith(QLatin1String("wayland"));
#if defined(Q_OS_LINUX) && defined(SPATIAL_HAVE_PIPEWIRE)
    WaylandScreenCast* const screen_cast = g_screen_cast;
    uint64_t cast_serial = 0;
    int asked_width  = 0;
    int asked_height = 0;
#else
    constexpr std::nullptr_t screen_cast = nullptr;
#endif
    if(wayland && !screen_cast)
    {
        /* Wayland has no direct screen grab: frames come from the ScreenCast portal over PipeWire. */
        LOG_WARNING("[ScreenCapture] Wayland screen capture needs PipeWire and xdg-desktop-portal; "
                    "Screen Mirror stays dark.");
        WaitUntilStopped(capture.running);
        return;
    }

    bool warned = false;
    while(capture.running.load())
    {
        if(IsResting(source.id, capture))
        {
            std::this_thread::sleep_for(kRest);
            continue;
        }
        const Clock::time_point start = Clock::now();
        const int fps = target_fps.load();
        int width  = target_width.load();
        int height = target_height.load();
        QImage image;
#if defined(Q_OS_LINUX) && defined(SPATIAL_HAVE_PIPEWIRE)
        if(screen_cast)
        {
            /* Twice the working size, so making it smaller below still averages. */
            screen_cast->SetFrameLimits(width * 2, height * 2, fps);
            screen_cast->RequestSession();
            if(screen_cast->HasFailed())
            {
                WaitUntilStopped(capture.running);
                return;
            }
            if(width != asked_width || height != asked_height)
            {
                asked_width  = width;
                asked_height = height;
                cast_serial  = 0; /* the picture it has once more, in the new size */
            }
            /* Compositors only send a frame when the screen changes; the last one stays shown. */
            if(!screen_cast->TakeFrame(screen_index, cast_serial, image))
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(std::max(5, 500 / fps)));
                continue;
            }
        }
        else
#endif
        {
            image = GrabScreenFromWorker(screen_index, capture.running);
        }
        if(image.isNull())
        {
            if(!warned && capture.running.load())
            {
                LOG_WARNING("[ScreenCapture] No picture of screen %d (macOS needs Screen Recording permission)",
                            source.display_number);
                warned = true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            continue;
        }
        warned = false;

        ClampWorkingCaptureSize(image.width(), image.height(), width, height);
        if(image.width() != width || image.height() != height)
        {
            image = image.scaled(width, height, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        }
        image = image.convertToFormat(QImage::Format_RGBA8888);
        const std::shared_ptr<CapturedFrame> frame = std::make_shared<CapturedFrame>();
        frame->width  = image.width();
        frame->height = image.height();
        frame->data.assign(image.constBits(), image.constBits() + image.sizeInBytes()); /* 4 bytes a pixel: no padding */
        Publish(source.id, frame);
        std::this_thread::sleep_until(start + std::chrono::milliseconds(1000 / fps));
    }
}

#endif
