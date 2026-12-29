// SPDX-License-Identifier: GPL-2.0-or-later

#include "Presses.h"
#include "ReactiveInputManager.h"

#include <algorithm>
#include <cmath>

bool Presses::ListensTo(ReactiveSourceKind kind) const
{
    switch(kind)
    {
        case ReactiveSourceKind::Keyboard: return keyboard;
        case ReactiveSourceKind::Mouse:    return mouse;
        case ReactiveSourceKind::Gamepad:  return gamepad;
    }
    return false;
}

void Presses::Forget()
{
    list_.clear();
    pushed_ = 0.0f;
    busy_   = 0.0f;
}

void Presses::Add(const Vector3D& place, float device, float gap, std::uint64_t held, float room)
{
    if((int)list_.size() >= kMost)
    {
        /* A key that is held stays. */
        const std::vector<Press>::iterator let_go = std::find_if(list_.begin(), list_.end(), [](const Press& press) {
            return press.held == 0u;
        });
        list_.erase(let_go == list_.end() ? list_.begin() : let_go);
    }
    Press press;
    press.place  = place;
    press.device = device > 1.0e-4f ? device : std::max(0.10f * room, 8.0f * gap);
    press.gap    = gap > 1.0e-5f ? gap : std::max(0.07f * press.device, 0.008f * room);
    press.number = count_++;
    press.held   = held;
    list_.push_back(press);
    pushed_ = std::min(1.0f, pushed_ + 0.3f);
}

void Presses::Next(float time, float pace, float room, std::uint64_t frame)
{
    /* The longest any look shows one. */
    constexpr float kMostAge   = 6.0f;
    constexpr float kMostLetGo = 12.0f;

    ReactiveInputManager* const input = ReactiveInputManager::instance();
    if(!input->isRunning() || time + 0.25f < last_time_)
    {
        Forget();
        last_time_ = time;
        if(!input->isRunning())
        {
            return;
        }
    }
    const float dt = std::clamp(time - last_time_, 0.0f, 0.25f);
    last_time_ = time;

    for(Press& press : list_)
    {
        press.age += dt * pace;
        press.since += dt;
        press.let_go += press.held != 0u ? 0.0f : dt;
    }
    list_.erase(std::remove_if(list_.begin(), list_.end(),
                               [](const Press& press) { return press.age > kMostAge && press.let_go > kMostLetGo; }),
                list_.end());
    pushed_ = std::max(0.0f, pushed_ * std::exp(-dt / 1.5f) - 0.01f * dt); /* all the way to dark */
    busy_ += (pushed_ - busy_) * (1.0f - std::exp(-dt / 0.25f));
    turn_ += ((float)count_ - turn_) * (1.0f - std::exp(-dt / 0.5f));

    /* One frame can ask more than once: for the lights, and for the room grid. */
    if(frame == last_frame_)
    {
        return;
    }
    last_frame_ = frame;

    std::vector<ReactiveOriginEvent> edges;
    input->CopyOriginEdgesForFrame(frame, edges);
    for(const ReactiveOriginEvent& edge : edges)
    {
        if(ListensTo(edge.kind) && edge.down == (starts != WhenLetGo))
        {
            Add(edge.room_position, edge.device_spread, edge.led_spacing, edge.down ? edge.source_key : 0u, room);
        }
    }

    std::vector<ReactiveHeldOrigin> held;
    input->CopyHeldOrigins(held);
    for(Press& press : list_)
    {
        const bool still = std::any_of(held.begin(), held.end(), [&press](const ReactiveHeldOrigin& key) {
            return key.source_key == press.held;
        });
        press.held = still ? press.held : 0u;
    }
    if(starts != WhileHeld)
    {
        return;
    }
    const float interval = 10.0f / (float)std::clamp(repeats_deci_hz, kMinRepeatDeciHz, kMaxRepeatDeciHz);
    for(const ReactiveHeldOrigin& key : held)
    {
        const std::vector<Press>::iterator last = std::find_if(list_.begin(), list_.end(), [&key](const Press& press) {
            return press.held == key.source_key;
        });
        if(!ListensTo(key.kind) || (last != list_.end() && last->since < interval))
        {
            continue;
        }
        if(last != list_.end())
        {
            last->held = 0u; /* the new one takes over */
        }
        Add(key.room_position, key.device_spread, key.led_spacing, key.source_key, room);
    }
}

void Presses::Save(nlohmann::json& settings) const
{
    settings["listen_keyboard"]     = keyboard;
    settings["listen_mouse"]        = mouse;
    settings["listen_gamepad"]      = gamepad;
    settings["press_starts"]        = starts;
    settings["repeat_rate_deci_hz"] = repeats_deci_hz;
}

void Presses::Load(const nlohmann::json& settings)
{
    keyboard = settings.value("listen_keyboard", keyboard);
    mouse    = settings.value("listen_mouse", mouse);
    gamepad  = settings.value("listen_gamepad", gamepad);
    starts   = std::clamp(settings.value("press_starts", starts), (int)WhenPressed, (int)WhileHeld);
    repeats_deci_hz = std::clamp(settings.value("repeat_rate_deci_hz", repeats_deci_hz), kMinRepeatDeciHz, kMaxRepeatDeciHz);
}
