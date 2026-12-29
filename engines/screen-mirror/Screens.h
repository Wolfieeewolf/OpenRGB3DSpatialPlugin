// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SCREENS_H
#define SCREENS_H

#include "ScreenCaptureManager.h"
#include "gpu/GpuField.h"

#include <QImage>
#include <chrono>
#include <deque>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

class DisplayPlane3D;
struct GridContext3D;

/** A part of the screen lights may show: 0..1, v up. */
struct CaptureZone
{
    float       u_min = 0.0f;
    float       u_max = 1.0f;
    float       v_min = 0.0f;
    float       v_max = 1.0f;
    bool        enabled = true;
    std::string name = "Zone";
};

/**
 * The screens an effect file shows (`global: screens`): which of the room's display planes, what part of each,
 * and their pictures. Captured by ScreenCaptureManager; what the lights make of them is up to the file.
 */
class Screens
{
public:
    static constexpr std::size_t kMostZones = 64u;

    /** One display that was added, by the name of its display plane. */
    struct Display
    {
        bool  enabled = true;
        float reach = 1.0f;      /* how far its light goes: 1 is the farthest place there is */
        float brightness = 1.0f;
        float wave_sec = 0.0f;   /* how long its picture takes to the farthest place */
        float bar_top = 0.0f;    /* black bars: percent of the picture */
        float bar_bottom = 0.0f;
        float bar_left = 0.0f;
        float bar_right = 0.0f;
        bool  link_vertical = true;
        bool  link_horizontal = true;
        bool  test_picture = false;
        bool  preview = false;   /* the 3D view shows its picture */
        std::vector<CaptureZone> zones = {CaptureZone()};
    };
    std::map<std::string, Display> displays;
    int capture_way = 0; /* CaptureWish::windows_backend */

    /** One display to begin with, and again in a room that has none of the displays added: the main one. */
    void EnsureOne();
    static DisplayPlane3D* PlaneNamed(const std::string& name);
    /** Red, green, blue and yellow corners, to see which light shows what. */
    static const QImage& TestPicture();

    bool ShowsTestPicture(const std::string& name) const;
    bool ShowsPreview(const std::string& name) const;

    /** Once a frame: the newest pictures to `field`, no finer than `finest` pixels. `place`: the effect's box. */
    void Next(GpuField& field, const GridContext3D& grid, const GpuField::Place& place, int finest, unsigned int fps);
    /** For a preview: one screen at the front of a box this long each way, showing `picture`. */
    static void ShowExample(GpuField& field, const QImage& picture, const float (&box)[3]);

    void Save(nlohmann::json& settings) const;
    void Load(const nlohmann::json& settings);

private:
    struct Shown
    {
        std::shared_ptr<const CapturedFrame> frame;
        QImage                               sharp;
        QImage                               soft;
        std::deque<QImage>                   past; /* soft ones, newest first; none without a wave */
        std::chrono::steady_clock::time_point past_taken{};
    };
    void AskCapture(unsigned int fps) const;

    std::map<std::string, Shown>          shown_;
    QImage                                sheet_; /* what u_media is, see field.glsl */
    int                                   finest_ = 0;
    bool                                  changed_ = true; /* the settings */
};

#endif
