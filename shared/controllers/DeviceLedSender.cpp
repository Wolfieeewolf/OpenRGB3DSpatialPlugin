/*---------------------------------------------------------*\
| DeviceLedSender.cpp                                       |
|                                                           |
|   This file is part of the OpenRGB project                |
|   SPDX-License-Identifier: GPL-2.0-or-later               |
\*---------------------------------------------------------*/

#include "DeviceLedSender.h"
#include "FlashLimiter.h"
#include "Game/AmbxHapticsOutput.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace
{
struct ZoneLayout
{
    std::vector<unsigned int> start;
    std::vector<unsigned int> count;
    unsigned int led_count = 0;
    bool stale = false; /* OpenRGB reported a zone / device change: read again on next use */
};
} // namespace

static std::mutex g_layout_mu;
static std::unordered_map<RGBControllerInterface*, ZoneLayout> g_layouts;
/* Controllers we registered OpenRGB's update callback on (callback arg = the controller). */
static std::unordered_set<RGBControllerInterface*> g_watched;
static std::function<void()> g_device_list_changed;
static std::atomic<bool> g_leds_changed{false};

static ZoneLayout ReadLayout(RGBControllerInterface* c)
{
    ZoneLayout l;
    const unsigned int zones = c->GetZoneCount();
    l.start.resize(zones);
    l.count.resize(zones);
    for(unsigned int z = 0; z < zones; z++)
    {
        l.start[z] = c->GetZoneStartIndex(z);
        l.count[z] = c->GetLEDsInZone(z);
    }
    l.led_count = c->GetLEDCount();
    return l;
}

/*---------------------------------------------------------*\
| OpenRGB's RGBController update callback (public API). It  |
| runs on whichever thread changed the device; most calls   |
| are UpdateLEDs and return at once. Zone or device changes |
| mark the cached layout stale; hide / unhide refreshes the |
| plugin's device list, as OpenRGB refreshes its own.       |
\*---------------------------------------------------------*/
static void OnControllerUpdate(void* arg, unsigned int reason, void* /*controller*/)
{
    RGBControllerInterface* controller = static_cast<RGBControllerInterface*>(arg);
    switch(reason)
    {
        case RGBCONTROLLER_UPDATE_REASON_UPDATELEDS:
        case RGBCONTROLLER_UPDATE_REASON_UPDATEMODE:
            g_leds_changed.store(true, std::memory_order_relaxed);
            break;
        case RGBCONTROLLER_UPDATE_REASON_SETDEVICESPECIFICCONFIGURATION:
            /* amBX fan / rumble levels arrive this way up to 25 times a second; they never
               change the zones, so don't rebuild the layout for them. */
            if(AmbxHapticsOutput::InOwnWrite())
            {
                break;
            }
            [[fallthrough]];
        case RGBCONTROLLER_UPDATE_REASON_CONFIGUREZONE:
        case RGBCONTROLLER_UPDATE_REASON_CLEARSEGMENTS:
        case RGBCONTROLLER_UPDATE_REASON_ADDSEGMENT:
        case RGBCONTROLLER_UPDATE_REASON_SETDEVICESPECIFICZONECONFIGURATION:
        case RGBCONTROLLER_UPDATE_REASON_CONFIGUREDEVICE:
        case RGBCONTROLLER_UPDATE_REASON_DEVICE_CHANGED:
        {
            std::lock_guard<std::mutex> lock(g_layout_mu);
            std::unordered_map<RGBControllerInterface *, ZoneLayout>::iterator it = g_layouts.find(controller);
            if(it != g_layouts.end())
            {
                it->second.stale = true;
            }
            break;
        }
        case RGBCONTROLLER_UPDATE_REASON_HIDDEN:
        case RGBCONTROLLER_UPDATE_REASON_UNHIDDEN:
        {
            std::function<void()> notify;
            {
                std::lock_guard<std::mutex> lock(g_layout_mu);
                notify = g_device_list_changed;
            }
            if(notify)
            {
                notify();
            }
            break;
        }
        default:
            break;
    }
}

/* Register the callback once per controller; outside g_layout_mu (OpenRGB takes its own lock). */
static void Watch(RGBControllerInterface* controller)
{
    {
        std::lock_guard<std::mutex> lock(g_layout_mu);
        if(!g_watched.insert(controller).second)
        {
            return;
        }
    }
    controller->RegisterUpdateCallback(OnControllerUpdate, controller);
}

/* Before OpenRGB may free controllers: drop every registration (called with g_mu held or not,
   never with g_layout_mu held). */
static void UnwatchAll()
{
    std::unordered_set<RGBControllerInterface*> watched;
    {
        std::lock_guard<std::mutex> lock(g_layout_mu);
        watched.swap(g_watched);
        g_layouts.clear();
    }
    for(RGBControllerInterface* controller : watched)
    {
        controller->UnregisterUpdateCallback(controller);
    }
}

/* The shortest time between two updates of a device, for devices that break when updated flat out.
   Zero = as fast as the device takes them.
   Logitech G560: its light chip restarts the whole speaker, sound included, when one write to its
   lamps fails, and constant updates make that happen: 25 a second within about a minute, 20 a
   second not in an hour. 56 ms is about 18 a second. */
static std::chrono::milliseconds ShortestUpdateInterval(RGBControllerInterface* controller)
{
    if(controller->GetName().find("G560") != std::string::npos)
    {
        return std::chrono::milliseconds(56);
    }
    return std::chrono::milliseconds(0);
}

namespace
{
/* RGBController::SetColor takes the device's lock, which its own update thread holds for the whole
   hardware write. Called from the effect loop, one slow device stalled every frame. Here each
   device gets a thread that waits on its own device only. */
struct Sender
{
    RGBControllerInterface* controller = nullptr;
    std::thread thread;
    std::mutex mu;
    std::condition_variable cv;
    std::vector<RGBColor> pending;
    std::vector<unsigned char> pending_set;
    std::vector<unsigned int> pending_list;
    bool has_frame = false;
    std::atomic<bool> stop{false}; /* set under mu; read without it between two device calls */

    void Run()
    {
        std::vector<unsigned int> list;
        std::vector<RGBColor> colors;
        /* What this device last got from us. Unchanged LEDs are not written again, and a device
           with no change is not updated at all (each update also repaints OpenRGB's own device
           page and costs a hardware write). Everything is sent again once a second in case
           something else changed the device meanwhile. */
        std::vector<RGBColor> sent;
        std::vector<unsigned char> sent_valid;
        std::chrono::steady_clock::time_point last_full{};
        const std::chrono::milliseconds interval = ShortestUpdateInterval(controller);
        std::chrono::steady_clock::time_point next_update{};
        for(;;)
        {
            {
                std::unique_lock<std::mutex> lock(mu);
                /* Wait before taking the frame, so the newest colours go out. */
                cv.wait_until(lock, next_update, [this] { return stop.load(); });
                cv.wait(lock, [this] { return stop || has_frame; });
                if(stop)
                {
                    return;
                }
                list.swap(pending_list);
                pending_list.clear();
                colors.resize(pending.size());
                for(unsigned int led : list)
                {
                    colors[led] = pending[led];
                    pending_set[led] = 0;
                }
                has_frame = false;
            }
            const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
            const bool full = now - last_full >= std::chrono::seconds(1);
            if(sent.size() < colors.size())
            {
                sent.resize(colors.size(), 0);
                sent_valid.resize(colors.size(), 0);
            }
            bool changed = false;
            for(unsigned int led : list)
            {
                if(stop)
                {
                    return; /* maybe unplugged: no further call that waits for it */
                }
                if(!full && sent_valid[led] && sent[led] == colors[led])
                {
                    continue;
                }
                controller->SetColor(led, colors[led]);
                sent[led] = colors[led];
                sent_valid[led] = 1;
                changed = true;
            }
            if(full)
            {
                last_full = now;
            }
            if(!changed || stop)
            {
                continue;
            }
            next_update = std::chrono::steady_clock::now() + interval;
            controller->UpdateLEDs();
        }
    }
};

/* Staging for the frame the effect loop is building (window thread only). */
struct Staged
{
    std::vector<unsigned int> leds;
    std::vector<RGBColor> colors;
    FlashLimiter limiter;
};
} // namespace

static std::mutex g_mu; /* guards g_senders and g_paused */
static std::unordered_map<RGBControllerInterface*, std::unique_ptr<Sender>> g_senders;
static std::unordered_map<RGBControllerInterface*, Staged> g_staged;
static bool g_paused = false;
static bool g_shut_down = false; /* plugin unloading: no senders until Start() */
static std::atomic<bool> g_output_paused{false}; /* readable without g_mu: IsPaused() */

/* Takes the senders out under g_mu; the caller stops and joins them after releasing it, so a
   sender still finishing a slow device write never holds up the window thread's Flush. */
static std::unordered_map<RGBControllerInterface*, std::unique_ptr<Sender>> TakeAllLocked()
{
    std::unordered_map<RGBControllerInterface*, std::unique_ptr<Sender>> taken;
    taken.swap(g_senders);
    return taken;
}

static void StopAndJoin(std::unordered_map<RGBControllerInterface*, std::unique_ptr<Sender>>& senders)
{
    for(std::pair<RGBControllerInterface* const, std::unique_ptr<Sender>>& kv : senders)
    {
        {
            std::lock_guard<std::mutex> lock(kv.second->mu);
            kv.second->stop = true;
        }
        kv.second->cv.notify_one();
    }
    for(std::pair<RGBControllerInterface* const, std::unique_ptr<Sender>>& kv : senders)
    {
        if(kv.second->thread.joinable())
        {
            kv.second->thread.join();
        }
    }
    senders.clear();
}

/* The cached layout: read on first use, and again only after OpenRGB reports a zone or device
   change through its update callback (no timed re-reads, no reads after every write). */
static const ZoneLayout* CachedLayoutLocked(RGBControllerInterface* controller, std::unique_lock<std::mutex>& lock)
{
    std::unordered_map<RGBControllerInterface *, ZoneLayout>::iterator it = g_layouts.find(controller);
    if(it == g_layouts.end() || it->second.stale)
    {
        const bool first = (it == g_layouts.end());
        lock.unlock();
        if(first)
        {
            Watch(controller);
        }
        ZoneLayout fresh = ReadLayout(controller);
        lock.lock();
        it = g_layouts.insert_or_assign(controller, std::move(fresh)).first;
    }
    return &it->second;
}

namespace DeviceLedSender
{
bool GlobalLedIndex(RGBControllerInterface* controller, unsigned int zone, unsigned int led, unsigned int* out)
{
    if(!controller || !out || g_output_paused.load())
    {
        return false;
    }
    std::unique_lock<std::mutex> lock(g_layout_mu);
    const ZoneLayout& l = *CachedLayoutLocked(controller, lock);
    if(zone >= l.start.size() || led >= l.count[zone])
    {
        return false;
    }
    *out = l.start[zone] + led;
    return *out < l.led_count;
}

bool ZoneRange(RGBControllerInterface* controller, unsigned int zone, unsigned int* start, unsigned int* count)
{
    if(!controller || !start || !count || g_output_paused.load())
    {
        return false;
    }
    std::unique_lock<std::mutex> lock(g_layout_mu);
    const ZoneLayout& l = *CachedLayoutLocked(controller, lock);
    if(zone >= l.start.size())
    {
        return false;
    }
    *start = l.start[zone];
    *count = l.count[zone];
    return *start + *count <= l.led_count;
}

bool IsPaused()
{
    return g_output_paused.load();
}

RGBColor Set(RGBControllerInterface* controller, unsigned int led, RGBColor color)
{
    if(!controller)
    {
        return color;
    }
    const std::chrono::steady_clock::duration now = std::chrono::steady_clock::now().time_since_epoch();
    Staged& s = g_staged[controller];
    const RGBColor shown =
        s.limiter.Limit(led, color, std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
    s.leds.push_back(led);
    s.colors.push_back(shown);
    return shown;
}

void Flush(RGBControllerInterface* controller)
{
    std::unordered_map<RGBControllerInterface *, Staged>::iterator it = g_staged.find(controller);
    if(!controller || it == g_staged.end() || it->second.leds.empty())
    {
        return;
    }
    Staged& staged = it->second;
    staged.limiter.NextFrame();

    std::lock_guard<std::mutex> lock(g_mu);
    if(g_paused || g_shut_down)
    {
        staged.leds.clear();
        staged.colors.clear();
        return;
    }
    std::unique_ptr<Sender>& slot = g_senders[controller];
    if(!slot)
    {
        slot = std::make_unique<Sender>();
        slot->controller = controller;
        Sender* raw = slot.get();
        slot->thread = std::thread([raw] { raw->Run(); });
    }
    Sender& sender = *slot;
    {
        std::lock_guard<std::mutex> slock(sender.mu);
        for(size_t i = 0; i < staged.leds.size(); i++)
        {
            const unsigned int led = staged.leds[i];
            if(led >= sender.pending.size())
            {
                sender.pending.resize((size_t)led + 1u, 0);
                sender.pending_set.resize((size_t)led + 1u, 0);
            }
            sender.pending[led] = staged.colors[i];
            if(!sender.pending_set[led])
            {
                sender.pending_set[led] = 1;
                sender.pending_list.push_back(led);
            }
        }
        sender.has_frame = true;
    }
    sender.cv.notify_one();
    staged.leds.clear();
    staged.colors.clear();
}

void FlushRemaining()
{
    std::vector<RGBControllerInterface*> left;
    for(const std::pair<RGBControllerInterface* const, Staged>& kv : g_staged)
    {
        if(!kv.second.leds.empty())
        {
            left.push_back(kv.first);
        }
    }
    for(RGBControllerInterface* c : left)
    {
        Flush(c);
    }
}

void Pause(const std::function<void()>& before_wait)
{
    std::unordered_map<RGBControllerInterface*, std::unique_ptr<Sender>> taken;
    {
        std::lock_guard<std::mutex> lock(g_mu);
        g_paused = true;
        g_output_paused.store(true);
        taken = TakeAllLocked();
    }
    UnwatchAll(); /* OpenRGB may free the controllers after this returns */
    if(before_wait)
    {
        before_wait();
    }
    StopAndJoin(taken);
}

void Resume()
{
    std::lock_guard<std::mutex> lock(g_mu);
    g_paused = false;
    g_output_paused.store(false);
}

void Start()
{
    std::lock_guard<std::mutex> lock(g_mu);
    g_shut_down = false;
    g_paused = false;
    g_output_paused.store(false);
}

void Shutdown()
{
    std::unordered_map<RGBControllerInterface*, std::unique_ptr<Sender>> taken;
    {
        std::lock_guard<std::mutex> lock(g_mu);
        g_shut_down = true;
        taken = TakeAllLocked();
    }
    StopAndJoin(taken);
    UnwatchAll();
}

bool TakeLedsChanged()
{
    return g_leds_changed.exchange(false, std::memory_order_relaxed);
}

void SetDeviceListChangedHandler(std::function<void()> handler)
{
    std::lock_guard<std::mutex> lock(g_layout_mu);
    g_device_list_changed = std::move(handler);
}
}
