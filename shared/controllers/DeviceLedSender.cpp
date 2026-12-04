/*---------------------------------------------------------*\
| DeviceLedSender.cpp                                       |
|                                                           |
|   This file is part of the OpenRGB project                |
|   SPDX-License-Identifier: GPL-2.0-or-later               |
\*---------------------------------------------------------*/

#include "DeviceLedSender.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

namespace
{
struct ZoneLayout
{
    std::vector<unsigned int> start;
    std::vector<unsigned int> count;
    unsigned int led_count = 0;
    std::chrono::steady_clock::time_point read_at{};
};

std::mutex g_layout_mu;
std::unordered_map<RGBControllerInterface*, ZoneLayout> g_layouts;

ZoneLayout ReadLayout(RGBControllerInterface* c)
{
    ZoneLayout l;
    const unsigned int zones = c->GetZoneCount();
    l.start.resize(zones);
    l.count.resize(zones);
    for(unsigned int z = 0; z < zones; z++)
    {
        l.start[z] = c->GetZoneStartIndex(z);
        l.count[z] = c->GetZoneLEDsCount(z);
    }
    l.led_count = c->GetLEDCount();
    l.read_at = std::chrono::steady_clock::now();
    return l;
}

void StoreLayout(RGBControllerInterface* c, ZoneLayout&& l)
{
    std::lock_guard<std::mutex> lock(g_layout_mu);
    g_layouts[c] = std::move(l);
}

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
    bool stop = false;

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
        for(;;)
        {
            {
                std::unique_lock<std::mutex> lock(mu);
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
            if(!changed)
            {
                continue;
            }
            controller->UpdateLEDs();
            /* No write of ours is waiting now, so this read does not queue behind one. */
            StoreLayout(controller, ReadLayout(controller));
        }
    }
};

/* Staging for the frame the effect loop is building (window thread only). */
struct Staged
{
    std::vector<unsigned int> leds;
    std::vector<RGBColor> colors;
};

std::mutex g_mu; /* guards g_senders and g_paused */
std::unordered_map<RGBControllerInterface*, std::unique_ptr<Sender>> g_senders;
std::unordered_map<RGBControllerInterface*, Staged> g_staged;
bool g_paused = false;
bool g_shut_down = false; /* plugin unloading: never start a sender again */
std::atomic<bool> g_output_paused{false}; /* readable without g_mu: IsPaused() */

/* Takes the senders out under g_mu; the caller stops and joins them after releasing it, so a
   sender still finishing a slow device write never holds up the window thread's Flush. */
std::unordered_map<RGBControllerInterface*, std::unique_ptr<Sender>> TakeAllLocked()
{
    std::unordered_map<RGBControllerInterface*, std::unique_ptr<Sender>> taken;
    taken.swap(g_senders);
    return taken;
}

void StopAndJoin(std::unordered_map<RGBControllerInterface*, std::unique_ptr<Sender>>& senders)
{
    for(auto& kv : senders)
    {
        {
            std::lock_guard<std::mutex> lock(kv.second->mu);
            kv.second->stop = true;
        }
        kv.second->cv.notify_one();
    }
    for(auto& kv : senders)
    {
        if(kv.second->thread.joinable())
        {
            kv.second->thread.join();
        }
    }
    senders.clear();
    std::lock_guard<std::mutex> lock(g_layout_mu);
    g_layouts.clear();
}

const ZoneLayout* CachedLayoutLocked(RGBControllerInterface* controller, std::unique_lock<std::mutex>& lock)
{
    auto it = g_layouts.find(controller);
    if(it == g_layouts.end() || std::chrono::steady_clock::now() - it->second.read_at > std::chrono::seconds(2))
    {
        /* First use, or a device no sender refreshes: read it here (rarely). */
        lock.unlock();
        ZoneLayout fresh = ReadLayout(controller);
        lock.lock();
        it = g_layouts.insert_or_assign(controller, std::move(fresh)).first;
    }
    return &it->second;
}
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

void Set(RGBControllerInterface* controller, unsigned int led, RGBColor color)
{
    if(!controller)
    {
        return;
    }
    Staged& s = g_staged[controller];
    s.leds.push_back(led);
    s.colors.push_back(color);
}

void Flush(RGBControllerInterface* controller)
{
    auto it = g_staged.find(controller);
    if(!controller || it == g_staged.end() || it->second.leds.empty())
    {
        return;
    }
    Staged& staged = it->second;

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
    for(const auto& kv : g_staged)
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

void Pause()
{
    std::unordered_map<RGBControllerInterface*, std::unique_ptr<Sender>> taken;
    {
        std::lock_guard<std::mutex> lock(g_mu);
        g_paused = true;
        g_output_paused.store(true);
        taken = TakeAllLocked();
    }
    StopAndJoin(taken);
}

void Resume()
{
    std::lock_guard<std::mutex> lock(g_mu);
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
}
}
