// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef PRESSES_H
#define PRESSES_H

#include "ReactiveInputTypes.h"

#include <cstdint>
#include <nlohmann/json.hpp>
#include <vector>

/**
 * The key, mouse and gamepad presses an effect file shows (`global: presses`): where each one was and how
 * long ago, never which key. Where they come from: ReactiveInputManager.
 */
class Presses
{
public:
    static constexpr int kMost = 32; /* as many as field.glsl holds */
    static constexpr int kMinRepeatDeciHz = 1;
    static constexpr int kMaxRepeatDeciHz = 30; /* no light may flash more than 3 times a second */

    enum Starts
    {
        WhenPressed = 0,
        WhenLetGo,
        WhileHeld /* when pressed, and again and again until let go */
    };

    struct Press
    {
        Vector3D      place{};
        float         age    = 0.0f; /* in the effect's own pace, see Next */
        float         since  = 0.0f; /* real seconds */
        float         let_go = 0.0f; /* real seconds since it was let go; 0 while held */
        float         gap    = 0.0f; /* between the lights of its device */
        float         device = 0.0f; /* how big that device is */
        std::uint32_t number = 0u;
        std::uint64_t held   = 0u;   /* which one, only while it is held */
    };

    bool keyboard = true;
    bool mouse    = true;
    bool gamepad  = true;
    int  starts   = WhenPressed;
    int  repeats_deci_hz = 20;

    bool ListensTo(ReactiveSourceKind kind) const;
    /** Once a frame. pace: effect seconds in a real one. room: how long the room is, corner to corner. */
    void Next(float time, float pace, float room, std::uint64_t frame);
    /** Newest last. */
    const std::vector<Press>& List() const { return list_; }
    /** 0..1: how much is going on. */
    float Busy() const { return busy_; }
    /** The newest one's number, without jumps. */
    float Turn() const { return turn_; }

    void Save(nlohmann::json& settings) const;
    void Load(const nlohmann::json& settings);

private:
    void Forget();
    void Add(const Vector3D& place, float device, float gap, std::uint64_t held, float room);

    std::vector<Press> list_;
    std::uint32_t      count_ = 0u;
    std::uint64_t      last_frame_ = 0u;
    float              last_time_  = 0.0f;
    float              pushed_ = 0.0f; /* what busy_ follows */
    float              busy_   = 0.0f;
    float              turn_   = 0.0f;
};

#endif
