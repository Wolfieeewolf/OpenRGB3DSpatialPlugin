// SPDX-License-Identifier: GPL-2.0-only
// Philips amBX runtime proxy (ambxrt.dll) → GW01 DeviceGrid UDP + capture log.
//
// ABI from official amBX SDK headers (IamBX / amBX_Types).
// Games LoadLibrary("ambxrt.dll") and call amBXCreateInterface; we return a
// fake IamBX that captures setCol → amBX's 3×3×3 cube (compass × height)
// as a 9×3 Keyboard DeviceGrid (three stacked 3×3 floor plans: Top/Mid/Bot).

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "../../common/gw_udp_emit.h"
#include "../../common/gw_sdk_client.h"
#include "../../common/gw_capture_log.h"
#include "../cube/ambx_cube.h"
#include "../cube/ambx_waveform.h"
#include "../player/ambx_bn.h"
#include "../player/ambx_hh.h"
#include "../player/ambx_player.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <thread>
#include <vector>

using amBX_RESULT = int;
using amBX_u32 = std::uint32_t;
using amBX_bool = unsigned char;

constexpr amBX_RESULT amBX_OK = 0;
constexpr amBX_RESULT amBX_BAD_ARGS = 5;
constexpr amBX_RESULT amBX_OUT_OF_MEMORY = 7;

using AmbxCube::kLocEverywhere;
using AmbxCube::kLocNorth;
using AmbxCube::kLocNorthEast;
using AmbxCube::kLocEast;
using AmbxCube::kLocSouthEast;
using AmbxCube::kLocSouth;
using AmbxCube::kLocSouthWest;
using AmbxCube::kLocWest;
using AmbxCube::kLocNorthWest;
using AmbxCube::kLocCenter;
using AmbxCube::kHeightAny;
using AmbxCube::kHeightEvery;
using AmbxCube::kHeightTop;
using AmbxCube::kHeightMiddle;
using AmbxCube::kHeightBottom;
using AmbxCube::kCompassRows;
using AmbxCube::kCompassCols;
using AmbxCube::kHeightLayers;
using AmbxCube::kGridRows;
using AmbxCube::kGridCols;
using AmbxCube::kGridCells;

struct Light;
struct Fan;
struct Rumble;
struct EventObj;
struct MovieObj;
struct Engine;

#pragma pack(push, 4)

struct IamBX_LightVtbl
{
    amBX_RESULT(__cdecl* release)(Light* self);
    amBX_RESULT(__cdecl* setCol)(Light* self, float r, float g, float b);
    amBX_RESULT(__cdecl* getCol)(Light* self, float* r, float* g, float* b);
    amBX_RESULT(__cdecl* setFadeTime)(Light* self, std::int64_t fade_ms); /* amBX_time */
    amBX_RESULT(__cdecl* getFadeTime)(Light* self, std::int64_t* fade_ms);
    amBX_RESULT(__cdecl* getLocation)(Light* self, amBX_u32* loc);
    amBX_RESULT(__cdecl* setEnabled)(Light* self, amBX_bool enabled);
    amBX_RESULT(__cdecl* getEnabled)(Light* self, int* state); /* amBX_state */
    amBX_RESULT(__cdecl* setUpdateProperties)(Light* self, std::int64_t interval_ms, float delta);
    amBX_RESULT(__cdecl* getUpdateProperties)(Light* self, std::int64_t* interval_ms, float* delta);
};

struct IamBX_FanVtbl
{
    amBX_RESULT(__cdecl* release)(Fan* self);
    amBX_RESULT(__cdecl* setIntensity)(Fan* self, float intensity);
    amBX_RESULT(__cdecl* getIntensity)(Fan* self, float* intensity);
    amBX_RESULT(__cdecl* getLocation)(Fan* self, amBX_u32* loc);
    amBX_RESULT(__cdecl* getEnabled)(Fan* self, int* state); /* amBX_state */
    amBX_RESULT(__cdecl* setEnabled)(Fan* self, amBX_bool enabled);
    amBX_RESULT(__cdecl* setUpdateProperties)(Fan* self, std::int64_t interval_ms, float delta);
    amBX_RESULT(__cdecl* getUpdateProperties)(Fan* self, std::int64_t* interval_ms, float* delta);
};

struct IamBX_RumbleVtbl
{
    amBX_RESULT(__cdecl* release)(Rumble* self);
    amBX_RESULT(__cdecl* setRumble)(Rumble* self, const char* name, float speed, float intensity);
    amBX_RESULT(__cdecl* getRumble)(Rumble* self, int max_len, char* name, int* length, float* speed, float* intensity);
    amBX_RESULT(__cdecl* getLocation)(Rumble* self, amBX_u32* loc);
    amBX_RESULT(__cdecl* getEnabled)(Rumble* self, int* state);
    amBX_RESULT(__cdecl* setEnabled)(Rumble* self, amBX_bool enabled);
    amBX_RESULT(__cdecl* setUpdateProperties)(Rumble* self, std::int64_t interval_ms, float speed_delta, float intensity_delta);
    amBX_RESULT(__cdecl* getUpdateProperties)(Rumble* self, std::int64_t* interval_ms, float* speed_delta, float* intensity_delta);
};

struct IamBX_EventVtbl
{
    amBX_RESULT(__cdecl* play)(EventObj* self);
    amBX_RESULT(__cdecl* stop)(EventObj* self);
    amBX_RESULT(__cdecl* release)(EventObj* self);
};

struct IamBX_MovieVtbl
{
    amBX_RESULT(__cdecl* release)(MovieObj* self);
    amBX_RESULT(__cdecl* setFrozen)(MovieObj* self, amBX_bool frozen);
    amBX_RESULT(__cdecl* getFrozen)(MovieObj* self, amBX_bool* frozen);
    amBX_RESULT(__cdecl* setSuspended)(MovieObj* self, amBX_bool suspended);
    amBX_RESULT(__cdecl* getSuspended)(MovieObj* self, amBX_bool* suspended);
    amBX_RESULT(__cdecl* seek)(MovieObj* self, float seconds);
};

struct IamBX_Vtbl
{
    amBX_RESULT(__cdecl* release)(Engine* self);
    amBX_RESULT(__cdecl* createLight)(Engine* self, amBX_u32 loc, amBX_u32 height, Light** out);
    amBX_RESULT(__cdecl* createFan)(Engine* self, amBX_u32 loc, amBX_u32 height, Fan** out);
    amBX_RESULT(__cdecl* createRumble)(Engine* self, amBX_u32 loc, amBX_u32 height, Rumble** out);
    amBX_RESULT(__cdecl* createMovie)(Engine* self, const unsigned char* data, int size, MovieObj** out);
    amBX_RESULT(__cdecl* createEvent)(Engine* self, const unsigned char* data, int size, EventObj** out);
    amBX_RESULT(__cdecl* setAllEnabled)(Engine* self, amBX_bool enabled);
    amBX_RESULT(__cdecl* update)(Engine* self, int max_wait_ms);
    amBX_RESULT(__cdecl* getVersionInfo)(Engine* self, int* maj, int* min, int* rev, int* build);
    amBX_RESULT(__cdecl* runThread)(Engine* self, int thread_type, int thread_id);
    amBX_RESULT(__cdecl* stopThread)(Engine* self, int thread_id);
};

#pragma pack(pop)

struct Light
{
    IamBX_LightVtbl vtbl;
    Engine* engine = nullptr;
    amBX_u32 location = 0;
    amBX_u32 height = 0;
    float r = 0;
    float g = 0;
    float b = 0;
    std::int64_t fade_ms = 0; /* amBX_time */
    int enabled_state = 0;    /* ENABLED */
    std::int64_t update_interval_ms = 100;
    float update_delta = 0.02f;
};

struct Fan
{
    IamBX_FanVtbl vtbl;
    Engine* engine = nullptr;
    amBX_u32 location = 0;
    float intensity = 0;
    int enabled_state = 0; /* amBX_EnabledStates::ENABLED */
};

struct Rumble
{
    IamBX_RumbleVtbl vtbl;
    Engine* engine = nullptr;
    amBX_u32 location = 0;
    float speed = 0;
    float intensity = 0;
    char name[64]{};
    int enabled_state = 0;
};

struct EventObj
{
    IamBX_EventVtbl vtbl;
    Engine* engine = nullptr;
    int data_size = 0;
    std::string data;        /* copy of the amBX file (the SDK copies it too) */
    bool markup = false;     /* text markup we can play; false = binary .amBX_bn */
    std::vector<std::string> played_experiences;
    std::vector<std::string> played_media;
};

struct MovieObj
{
    IamBX_MovieVtbl vtbl;
    Engine* engine = nullptr;
    int data_size = 0;
    amBX_bool frozen = 0;
    amBX_bool suspended = 1; /* SDK: a new movie starts suspended until seek + unsuspend */
    std::string data;
    bool markup = false;
    std::unique_ptr<AmbxPlayer::Player> player;
    double movie_time = 0.0;   /* seconds into the movie at `clock_mark` */
    double clock_mark = 0.0;   /* engine clock when movie_time was last pinned */
};

struct Engine
{
    IamBX_Vtbl vtbl;
    std::mutex mutex;
    std::vector<Light*> lights;
    std::vector<Fan*> fans;
    std::vector<Rumble*> rumbles;
    std::vector<EventObj*> events;
    std::vector<MovieObj*> movies;
    amBX_bool all_enabled = 1;
    bool dirty = false;

    /* Pre-authored playback: one scene for all events, one player per movie. */
    AmbxPlayer::Player event_player;
    std::chrono::steady_clock::time_point clock0 = std::chrono::steady_clock::now();
    bool player_was_lit = false;
    std::thread render_thread;
    std::atomic<bool> render_stop{false};

    double Now() const
    {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - clock0).count();
    }
};

namespace
{

std::mutex g_engines_mutex;
std::vector<Engine*> g_engines;

using AmbxCube::Clamp01;
using AmbxCube::ToColorRef;
using AmbxCube::LocHeightToCubeCells;

/** Movie playhead in seconds (advances only while neither suspended nor frozen). */
static double MovieTimeLocked(const MovieObj* m, double now)
{
    if(m->suspended || m->frozen)
        return m->movie_time;
    return m->movie_time + (now - m->clock_mark);
}

/** Render events + movies into one compass frame. True when anything is lit. */
static bool RenderPlayersLocked(Engine* eng, AmbxPlayer::Frame& out)
{
    const double now = eng->Now();
    eng->event_player.Render(now, out);
    for(MovieObj* m : eng->movies)
    {
        if(!m || !m->player)
            continue;
        AmbxPlayer::Frame mf;
        m->player->Render(MovieTimeLocked(m, now), mf);
        AmbxPlayer::MergeFrame(out, mf);
    }
    for(int i = 0; i < AmbxPlayer::kLightCells; ++i)
        if(out.light_set[i])
            return true;
    return false;
}

static bool HasPlayersLocked(const Engine* eng)
{
    if(!eng->event_player.Empty())
        return true;
    for(const MovieObj* m : eng->movies)
        if(m && m->player && !m->player->Empty())
            return true;
    return false;
}

static void EmitGridLocked(Engine* eng)
{
    std::uint32_t grid[kGridCells]{};
    bool from_player[kGridCells]{};

    /* Pre-authored scene first (per height; markup without heights paints all three). */
    AmbxPlayer::Frame scene;
    const bool lit = RenderPlayersLocked(eng, scene);
    int scene_rank[kGridCells];
    for(int i = 0; i < kGridCells; ++i)
        scene_rank[i] = -1;
    if(lit && eng->all_enabled)
    {
        for(int idx = 0; idx < AmbxPlayer::kLightCells; ++idx)
        {
            if(!scene.light_set[idx])
                continue;
            grid[idx] = ToColorRef(scene.light[idx].r, scene.light[idx].g, scene.light[idx].b);
            from_player[idx] = true;
            scene_rank[idx] = scene.light_rank[idx];
        }
    }
    eng->player_was_lit = lit;

    float wsum[kGridCells]{};
    float rsum[kGridCells]{};
    float gsum[kGridCells]{};
    float bsum[kGridCells]{};

    for(Light* light : eng->lights)
    {
        if(!light || light->enabled_state != 0 || !eng->all_enabled)
            continue;
        int cells[kGridCells];
        int n = 0;
        LocHeightToCubeCells(light->location, light->height, cells, &n);
        for(int i = 0; i < n; ++i)
        {
            const int c = cells[i];
            wsum[c] += 1.f;
            rsum[c] += light->r;
            gsum[c] += light->g;
            bsum[c] += light->b;
        }
    }

    for(int i = 0; i < kGridCells; ++i)
    {
        if(wsum[i] <= 0.f)
            continue;
        /* Direct lights beat normal/medium scene objects. Equal rank: light wins so
           Test Tool live edits while an event is playing still show through. */
        if(from_player[i] && scene_rank[i] > AmbxPlayer::DirectLightRank())
            continue;
        grid[i] = ToColorRef(rsum[i] / wsum[i], gsum[i] / wsum[i], bsum[i] / wsum[i]);
    }

    AmbxCube::EmitGrid(grid);

    /* Merge live IamBX_Fan / IamBX_Rumble into the scene frame, then one EmitFrameAux. */
    for(Fan* f : eng->fans)
    {
        if(!f || f->enabled_state != 0 || !eng->all_enabled)
            continue;
        int cells[9];
        int n = 0;
        AmbxCube::LocationToCompassCells(f->location, cells, &n);
        for(int i = 0; i < n; ++i)
        {
            const int c = cells[i];
            const float v = Clamp01(f->intensity);
            if(!scene.fan_set[c] || v >= scene.fan[c])
            {
                scene.fan[c] = v;
                scene.fan_set[c] = true;
            }
        }
    }
    for(Rumble* r : eng->rumbles)
    {
        if(!r || r->enabled_state != 0 || !eng->all_enabled)
            continue;
        int cells[9];
        int n = 0;
        AmbxCube::LocationToCompassCells(r->location, cells, &n);
        for(int i = 0; i < n; ++i)
        {
            const int c = cells[i];
            const float v = Clamp01(r->intensity);
            if(!scene.rumble_set[c] || v >= scene.rumble[c].intensity)
            {
                scene.rumble[c].intensity = v;
                scene.rumble[c].speed = Clamp01(r->speed);
                scene.rumble[c].waveform = r->name;
                scene.rumble_set[c] = true;
            }
        }
    }
    AmbxCube::EmitFrameAux(scene);
}

/** Detach a child object from its engine's list so Engine_Release won't free it twice. */
template <typename T>
static void DetachFromEngine(T* self, std::vector<T*> Engine::*list)
{
    if(self && self->engine)
    {
        std::lock_guard<std::mutex> lock(self->engine->mutex);
        auto& v = self->engine->*list;
        v.erase(std::remove(v.begin(), v.end(), self), v.end());
    }
}

/* ---- Light ---- */

static amBX_RESULT __cdecl Light_Release(Light* self)
{
    if(!self)
        return amBX_BAD_ARGS;
    if(self->engine)
    {
        std::lock_guard<std::mutex> lock(self->engine->mutex);
        auto& v = self->engine->lights;
        v.erase(std::remove(v.begin(), v.end(), self), v.end());
        self->engine->dirty = true;
    }
    delete self;
    return amBX_OK;
}

static amBX_RESULT __cdecl Light_SetCol(Light* self, float r, float g, float b)
{
    if(!self)
        return amBX_BAD_ARGS;
    Engine* eng = self->engine;
    self->r = Clamp01(r);
    self->g = Clamp01(g);
    self->b = Clamp01(b);
    if(eng)
    {
        std::lock_guard<std::mutex> lock(eng->mutex);
        eng->dirty = true;
        /* Push immediately — Test Tool batches setCol then update, but live
           scrubbing (patched) may setCol without a following update(). */
        EmitGridLocked(eng);
        eng->dirty = false;
    }
    char detail[96];
    std::snprintf(detail, sizeof(detail), "loc=0x%X rgb=%.2f,%.2f,%.2f", self->location, self->r, self->g, self->b);
    GwCapture::LogApi("Light.setCol", detail);
    return amBX_OK;
}

static amBX_RESULT __cdecl Light_GetCol(Light* self, float* r, float* g, float* b)
{
    if(!self || !r || !g || !b)
        return amBX_BAD_ARGS;
    *r = self->r;
    *g = self->g;
    *b = self->b;
    return amBX_OK;
}

static amBX_RESULT __cdecl Light_SetFadeTime(Light* self, std::int64_t fade_ms)
{
    if(!self)
        return amBX_BAD_ARGS;
    self->fade_ms = fade_ms;
    return amBX_OK;
}

static amBX_RESULT __cdecl Light_GetFadeTime(Light* self, std::int64_t* fade_ms)
{
    if(!self || !fade_ms)
        return amBX_BAD_ARGS;
    *fade_ms = self->fade_ms;
    return amBX_OK;
}

static amBX_RESULT __cdecl Light_GetLocation(Light* self, amBX_u32* loc)
{
    if(!self || !loc)
        return amBX_BAD_ARGS;
    *loc = self->location;
    return amBX_OK;
}

static amBX_RESULT __cdecl Light_SetEnabled(Light* self, amBX_bool enabled)
{
    if(!self)
        return amBX_BAD_ARGS;
    self->enabled_state = enabled ? 0 : 1; /* ENABLED / DISABLED */
    if(self->engine)
    {
        std::lock_guard<std::mutex> lock(self->engine->mutex);
        self->engine->dirty = true;
    }
    return amBX_OK;
}

static amBX_RESULT __cdecl Light_GetEnabled(Light* self, int* state)
{
    if(!self || !state)
        return amBX_BAD_ARGS;
    *state = self->enabled_state;
    return amBX_OK;
}

static amBX_RESULT __cdecl Light_SetUpdateProperties(Light* self, std::int64_t interval_ms, float delta)
{
    if(!self)
        return amBX_BAD_ARGS;
    self->update_interval_ms = interval_ms;
    self->update_delta = delta;
    return amBX_OK;
}

static amBX_RESULT __cdecl Light_GetUpdateProperties(Light* self, std::int64_t* interval_ms, float* delta)
{
    if(!self || !interval_ms || !delta)
        return amBX_BAD_ARGS;
    *interval_ms = self->update_interval_ms;
    *delta = self->update_delta;
    return amBX_OK;
}

static const IamBX_LightVtbl kLightVtbl = {
    Light_Release,
    Light_SetCol,
    Light_GetCol,
    Light_SetFadeTime,
    Light_GetFadeTime,
    Light_GetLocation,
    Light_SetEnabled,
    Light_GetEnabled,
    Light_SetUpdateProperties,
    Light_GetUpdateProperties,
};

/* ---- Fan / Rumble stubs ---- */

static amBX_RESULT __cdecl Fan_Release(Fan* self)
{
    if(!self)
        return amBX_BAD_ARGS;
    DetachFromEngine(self, &Engine::fans);
    delete self;
    return amBX_OK;
}
static amBX_RESULT __cdecl Fan_SetIntensity(Fan* self, float intensity)
{
    if(!self)
        return amBX_BAD_ARGS;
    self->intensity = Clamp01(intensity);
    if(self->engine)
        self->engine->dirty = true;
    char detail[48];
    std::snprintf(detail, sizeof(detail), "i=%.3f loc=0x%X", self->intensity, self->location);
    GwCapture::LogApi("Fan.setIntensity", detail);
    return amBX_OK;
}
static amBX_RESULT __cdecl Fan_GetIntensity(Fan* self, float* intensity)
{
    if(!self || !intensity)
        return amBX_BAD_ARGS;
    *intensity = self->intensity;
    return amBX_OK;
}
static amBX_RESULT __cdecl Fan_GetLocation(Fan* self, amBX_u32* loc)
{
    if(!self || !loc)
        return amBX_BAD_ARGS;
    *loc = self->location;
    return amBX_OK;
}
static amBX_RESULT __cdecl Fan_GetEnabled(Fan* self, int* state)
{
    if(!self || !state)
        return amBX_BAD_ARGS;
    *state = self->enabled_state;
    return amBX_OK;
}
static amBX_RESULT __cdecl Fan_SetEnabled(Fan* self, amBX_bool enabled)
{
    if(!self)
        return amBX_BAD_ARGS;
    self->enabled_state = enabled ? 0 : 1;
    if(self->engine)
        self->engine->dirty = true;
    return amBX_OK;
}
static amBX_RESULT __cdecl Fan_SetUpdateProperties(Fan*, std::int64_t, float)
{
    return amBX_OK;
}
static amBX_RESULT __cdecl Fan_GetUpdateProperties(Fan*, std::int64_t* interval, float* delta)
{
    if(interval)
        *interval = 10;
    if(delta)
        *delta = 0.01f;
    return amBX_OK;
}

static const IamBX_FanVtbl kFanVtbl = {
    Fan_Release,
    Fan_SetIntensity,
    Fan_GetIntensity,
    Fan_GetLocation,
    Fan_GetEnabled,
    Fan_SetEnabled,
    Fan_SetUpdateProperties,
    Fan_GetUpdateProperties,
};

static amBX_RESULT __cdecl Rumble_Release(Rumble* self)
{
    if(!self)
        return amBX_BAD_ARGS;
    DetachFromEngine(self, &Engine::rumbles);
    delete self;
    return amBX_OK;
}
static amBX_RESULT __cdecl Rumble_SetRumble(Rumble* self, const char* name, float speed, float intensity)
{
    if(!self)
        return amBX_BAD_ARGS;
    if(name)
    {
        std::strncpy(self->name, name, sizeof(self->name) - 1);
        self->name[sizeof(self->name) - 1] = 0;
    }
    self->speed = speed;
    self->intensity = Clamp01(intensity);
    if(self->engine)
        self->engine->dirty = true;
    GwCapture::LogApi("Rumble.setRumble", self->name);
    return amBX_OK;
}
static amBX_RESULT __cdecl Rumble_GetRumble(Rumble* self, int max_len, char* name, int* length, float* speed, float* intensity)
{
    if(!self)
        return amBX_BAD_ARGS;
    const int n = (int)std::strlen(self->name);
    if(length)
        *length = n;
    if(name && max_len > 0)
    {
        std::strncpy(name, self->name, (size_t)max_len - 1);
        name[max_len - 1] = 0;
    }
    if(speed)
        *speed = self->speed;
    if(intensity)
        *intensity = self->intensity;
    return amBX_OK;
}
static amBX_RESULT __cdecl Rumble_GetLocation(Rumble* self, amBX_u32* loc)
{
    if(!self || !loc)
        return amBX_BAD_ARGS;
    *loc = self->location;
    return amBX_OK;
}
static amBX_RESULT __cdecl Rumble_GetEnabled(Rumble* self, int* state)
{
    if(!self || !state)
        return amBX_BAD_ARGS;
    *state = self->enabled_state;
    return amBX_OK;
}
static amBX_RESULT __cdecl Rumble_SetEnabled(Rumble* self, amBX_bool enabled)
{
    if(!self)
        return amBX_BAD_ARGS;
    self->enabled_state = enabled ? 0 : 1; /* ENABLED / DISABLED */
    if(self->engine)
        self->engine->dirty = true;
    return amBX_OK;
}
static amBX_RESULT __cdecl Rumble_SetUpdateProperties(Rumble*, std::int64_t, float, float)
{
    return amBX_OK;
}
static amBX_RESULT __cdecl Rumble_GetUpdateProperties(Rumble*, std::int64_t* interval, float* speed_delta, float* intensity_delta)
{
    if(interval)
        *interval = 10;
    if(speed_delta)
        *speed_delta = 0.01f;
    if(intensity_delta)
        *intensity_delta = 0.01f;
    return amBX_OK;
}

static const IamBX_RumbleVtbl kRumbleVtbl = {
    Rumble_Release,
    Rumble_SetRumble,
    Rumble_GetRumble,
    Rumble_GetLocation,
    Rumble_GetEnabled,
    Rumble_SetEnabled,
    Rumble_SetUpdateProperties,
    Rumble_GetUpdateProperties,
};

/* ---- Event / Movie ---- */

static void LogSubmit(const char* api, const AmbxPlayer::SubmitResult& r)
{
    char detail[200];
    std::snprintf(detail,
                  sizeof(detail),
                  "%s objects=%d states=%d retracts=%d exp=%s%s%s",
                  r.ok ? "ok" : "rejected",
                  r.objects,
                  r.states,
                  r.retracts,
                  r.experiences.empty() ? "-" : r.experiences.front().c_str(),
                  r.error.empty() ? "" : " err=",
                  r.error.c_str());
    GwCapture::LogApi(api, detail);
}

static void StartRenderThread(Engine* eng);

static amBX_RESULT __cdecl Event_Play(EventObj* self)
{
    if(!self || !self->engine)
        return amBX_BAD_ARGS;
    Engine* eng = self->engine;
    if(!self->markup)
    {
        char detail[64];
        std::snprintf(detail, sizeof(detail), "size=%d binary (not played)", self->data_size);
        GwCapture::LogApi("Event.Play", detail);
        return amBX_OK;
    }
    AmbxPlayer::SubmitResult r;
    {
        std::lock_guard<std::mutex> lock(eng->mutex);
        r = eng->event_player.Submit(self->data.data(), self->data.size(), eng->Now());
        self->played_experiences = r.experiences;
        self->played_media = r.media;
        eng->dirty = true;
    }
    LogSubmit("Event.Play", r);
    StartRenderThread(eng);
    return amBX_OK;
}
static amBX_RESULT __cdecl Event_Stop(EventObj* self)
{
    if(!self || !self->engine)
        return amBX_BAD_ARGS;
    {
        std::lock_guard<std::mutex> lock(self->engine->mutex);
        /* Stop the experiences this event started; keep its media for the next play. */
        self->engine->event_player.Retract(self->played_experiences, {});
        self->played_experiences.clear();
        self->engine->dirty = true;
    }
    GwCapture::LogApi("Event.Stop", "");
    return amBX_OK;
}
static amBX_RESULT __cdecl Event_Release(EventObj* self)
{
    if(!self)
        return amBX_BAD_ARGS;
    DetachFromEngine(self, &Engine::events);
    delete self;
    return amBX_OK;
}

static const IamBX_EventVtbl kEventVtbl = {Event_Play, Event_Stop, Event_Release};

/** Rebuild a movie's scene at playhead `t` (the timeline cannot run backwards). */
static void MovieRestartLocked(MovieObj* m, double t, double now)
{
    if(!m->player)
        return;
    m->player->Clear();
    m->player->Submit(m->data.data(), m->data.size(), 0.0);
    m->movie_time = t < 0.0 ? 0.0 : t;
    m->clock_mark = now;
}

/** Pin the playhead before a state change so time keeps adding up correctly. */
static void MoviePinLocked(MovieObj* m, double now)
{
    m->movie_time = MovieTimeLocked(m, now);
    m->clock_mark = now;
}

static amBX_RESULT __cdecl Movie_Release(MovieObj* self)
{
    if(!self)
        return amBX_BAD_ARGS;
    DetachFromEngine(self, &Engine::movies);
    delete self;
    return amBX_OK;
}
static amBX_RESULT __cdecl Movie_SetFrozen(MovieObj* self, amBX_bool frozen)
{
    if(!self || !self->engine)
        return amBX_BAD_ARGS;
    std::lock_guard<std::mutex> lock(self->engine->mutex);
    MoviePinLocked(self, self->engine->Now());
    self->frozen = frozen ? 1 : 0;
    self->engine->dirty = true;
    return amBX_OK;
}
static amBX_RESULT __cdecl Movie_GetFrozen(MovieObj* self, amBX_bool* frozen)
{
    if(!self || !frozen)
        return amBX_BAD_ARGS;
    *frozen = self->frozen;
    return amBX_OK;
}
static amBX_RESULT __cdecl Movie_SetSuspended(MovieObj* self, amBX_bool suspended)
{
    if(!self || !self->engine)
        return amBX_BAD_ARGS;
    {
        std::lock_guard<std::mutex> lock(self->engine->mutex);
        MoviePinLocked(self, self->engine->Now());
        self->suspended = suspended ? 1 : 0;
        self->engine->dirty = true;
    }
    char detail[32];
    std::snprintf(detail, sizeof(detail), "suspended=%u", (unsigned)self->suspended);
    GwCapture::LogApi("Movie.setSuspended", detail);
    if(!suspended)
        StartRenderThread(self->engine);
    return amBX_OK;
}
static amBX_RESULT __cdecl Movie_GetSuspended(MovieObj* self, amBX_bool* suspended)
{
    if(!self || !suspended)
        return amBX_BAD_ARGS;
    *suspended = self->suspended;
    return amBX_OK;
}
static amBX_RESULT __cdecl Movie_Seek(MovieObj* self, float seconds)
{
    if(!self || !self->engine)
        return amBX_BAD_ARGS;
    {
        std::lock_guard<std::mutex> lock(self->engine->mutex);
        const double now = self->engine->Now();
        const double cur = MovieTimeLocked(self, now);
        if(seconds + 1e-3 < cur || !self->player)
            MovieRestartLocked(self, seconds, now);
        else
        {
            /* Forward seek: jump the playhead; objects already over get skipped. */
            self->movie_time = seconds;
            self->clock_mark = now;
        }
        self->engine->dirty = true;
    }
    char detail[48];
    std::snprintf(detail, sizeof(detail), "t=%.2f", seconds);
    GwCapture::LogApi("Movie.Seek", detail);
    return amBX_OK;
}

static const IamBX_MovieVtbl kMovieVtbl = {
    Movie_Release,
    Movie_SetFrozen,
    Movie_GetFrozen,
    Movie_SetSuspended,
    Movie_GetSuspended,
    Movie_Seek,
};

/* ---- Engine ---- */

/** Threaded mode / Test Tool: push the cube ~30 fps without waiting for update().
 *  Covers events/movies AND live IamBX_Light.setCol (dirty lights) so colour
 *  tweaks while "Play" is running show up immediately. */
static void RenderThreadMain(Engine* eng)
{
    while(!eng->render_stop.load())
    {
        {
            std::lock_guard<std::mutex> lock(eng->mutex);
            if(eng->dirty || HasPlayersLocked(eng) || eng->player_was_lit || !eng->lights.empty())
            {
                EmitGridLocked(eng);
                eng->dirty = false;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(33));
    }
}

static void StartRenderThread(Engine* eng)
{
    std::lock_guard<std::mutex> lock(eng->mutex);
    if(eng->render_thread.joinable())
        return;
    eng->render_stop = false;
    eng->render_thread = std::thread(RenderThreadMain, eng);
}

static amBX_RESULT __cdecl Engine_Release(Engine* self)
{
    if(!self)
        return amBX_BAD_ARGS;
    self->render_stop = true;
    if(self->render_thread.joinable())
        self->render_thread.join();
    {
        std::lock_guard<std::mutex> lock(self->mutex);
        for(Light* l : self->lights)
        {
            if(l)
            {
                l->engine = nullptr;
                delete l;
            }
        }
        self->lights.clear();
        for(Fan* f : self->fans)
            delete f;
        self->fans.clear();
        for(Rumble* r : self->rumbles)
            delete r;
        self->rumbles.clear();
        for(EventObj* e : self->events)
            delete e;
        self->events.clear();
        for(MovieObj* m : self->movies)
            delete m;
        self->movies.clear();
    }
    {
        std::lock_guard<std::mutex> lock(g_engines_mutex);
        g_engines.erase(std::remove(g_engines.begin(), g_engines.end(), self), g_engines.end());
    }
    GwUdp::ClearDevices();
    GwSdk::EndSession("ambxrt");
    GwCapture::LogApi("IamBX.release", "");
    GwCapture::EndSession();
    delete self;
    return amBX_OK;
}

static amBX_RESULT __cdecl Engine_CreateLight(Engine* self, amBX_u32 loc, amBX_u32 height, Light** out)
{
    if(!self || !out)
        return amBX_BAD_ARGS;
    Light* light = new (std::nothrow) Light();
    if(!light)
        return amBX_OUT_OF_MEMORY;
    light->vtbl = kLightVtbl;
    light->engine = self;
    light->location = loc;
    light->height = height;
    {
        std::lock_guard<std::mutex> lock(self->mutex);
        self->lights.push_back(light);
        self->dirty = true;
    }
    *out = light;
    StartRenderThread(self);
    char detail[64];
    std::snprintf(detail, sizeof(detail), "loc=0x%X height=%u", loc, height);
    GwCapture::LogApi("createLight", detail);
    return amBX_OK;
}

static amBX_RESULT __cdecl Engine_CreateFan(Engine* self, amBX_u32 loc, amBX_u32 /*height*/, Fan** out)
{
    if(!self || !out)
        return amBX_BAD_ARGS;
    Fan* fan = new (std::nothrow) Fan();
    if(!fan)
        return amBX_OUT_OF_MEMORY;
    fan->vtbl = kFanVtbl;
    fan->engine = self;
    fan->location = loc;
    {
        std::lock_guard<std::mutex> lock(self->mutex);
        self->fans.push_back(fan);
    }
    *out = fan;
    GwCapture::LogApi("createFan", "");
    return amBX_OK;
}

static amBX_RESULT __cdecl Engine_CreateRumble(Engine* self, amBX_u32 loc, amBX_u32 /*height*/, Rumble** out)
{
    if(!self || !out)
        return amBX_BAD_ARGS;
    Rumble* rumble = new (std::nothrow) Rumble();
    if(!rumble)
        return amBX_OUT_OF_MEMORY;
    rumble->vtbl = kRumbleVtbl;
    rumble->engine = self;
    rumble->location = loc;
    {
        std::lock_guard<std::mutex> lock(self->mutex);
        self->rumbles.push_back(rumble);
    }
    *out = rumble;
    GwCapture::LogApi("createRumble", "");
    return amBX_OK;
}

static amBX_RESULT __cdecl Engine_CreateMovie(Engine* self, const unsigned char* data, int size, MovieObj** out)
{
    if(!self || !out || (size > 0 && !data))
        return amBX_BAD_ARGS;
    MovieObj* movie = new (std::nothrow) MovieObj();
    if(!movie)
        return amBX_OUT_OF_MEMORY;
    movie->vtbl = kMovieVtbl;
    movie->engine = self;
    movie->data_size = size;
    if(size > 0)
    {
        if(AmbxBn::LooksLikeBn(data, (std::size_t)size))
        {
            std::string decoded;
            if(AmbxBn::DecodeToMarkup(data, (std::size_t)size, decoded))
            {
                movie->data = std::move(decoded);
                movie->markup = true;
            }
            else
            {
                movie->data.assign((const char*)data, (std::size_t)size);
                movie->markup = false;
            }
        }
        else
        {
            std::string decoded;
            if(AmbxHh::TryDecodeToMarkup(data, (std::size_t)size, decoded))
            {
                movie->data = std::move(decoded);
                movie->markup = true;
            }
            else
            {
                movie->data.assign((const char*)data, (std::size_t)size);
                movie->markup = AmbxPlayer::LooksLikeMarkup(data, (std::size_t)size);
            }
        }
        movie->data_size = (int)movie->data.size();
    }
    AmbxPlayer::SubmitResult r;
    {
        std::lock_guard<std::mutex> lock(self->mutex);
        if(movie->markup)
        {
            movie->player = std::make_unique<AmbxPlayer::Player>();
            movie->player->SetFallbackMedia(&self->event_player);
            r = movie->player->Submit(movie->data.data(), movie->data.size(), 0.0);
            movie->clock_mark = self->Now();
        }
        self->movies.push_back(movie);
    }
    *out = movie;
    if(movie->markup)
        LogSubmit("createMovie", r);
    else
    {
        char detail[48];
        std::snprintf(detail, sizeof(detail), "size=%d binary (not played)", size);
        GwCapture::LogApi("createMovie", detail);
    }
    return amBX_OK;
}

static amBX_RESULT __cdecl Engine_CreateEvent(Engine* self, const unsigned char* data, int size, EventObj** out)
{
    if(!self || !out || (size > 0 && !data))
        return amBX_BAD_ARGS;
    EventObj* ev = new (std::nothrow) EventObj();
    if(!ev)
        return amBX_OUT_OF_MEMORY;
    ev->vtbl = kEventVtbl;
    ev->engine = self;
    ev->data_size = size;
    if(size > 0)
    {
        if(AmbxBn::LooksLikeBn(data, (std::size_t)size))
        {
            std::string decoded;
            if(AmbxBn::DecodeToMarkup(data, (std::size_t)size, decoded))
            {
                ev->data = std::move(decoded);
                ev->markup = true;
            }
            else
            {
                ev->data.assign((const char*)data, (std::size_t)size);
                ev->markup = false;
            }
        }
        else
        {
            std::string decoded;
            if(AmbxHh::TryDecodeToMarkup(data, (std::size_t)size, decoded))
            {
                ev->data = std::move(decoded);
                ev->markup = true;
            }
            else
            {
                ev->data.assign((const char*)data, (std::size_t)size);
                ev->markup = AmbxPlayer::LooksLikeMarkup(data, (std::size_t)size);
            }
        }
        ev->data_size = (int)ev->data.size();
    }
    {
        std::lock_guard<std::mutex> lock(self->mutex);
        self->events.push_back(ev);
    }
    *out = ev;
    char detail[48];
    std::snprintf(detail, sizeof(detail), "size=%d %s", size, ev->markup ? "markup" : "binary");
    GwCapture::LogApi("createEvent", detail);
    return amBX_OK;
}

static amBX_RESULT __cdecl Engine_SetAllEnabled(Engine* self, amBX_bool enabled)
{
    if(!self)
        return amBX_BAD_ARGS;
    std::lock_guard<std::mutex> lock(self->mutex);
    self->all_enabled = enabled ? 1 : 0;
    self->dirty = true;
    return amBX_OK;
}

static amBX_RESULT __cdecl Engine_Update(Engine* self, int /*max_wait_ms*/)
{
    if(!self)
        return amBX_BAD_ARGS;
    std::lock_guard<std::mutex> lock(self->mutex);
    if(self->dirty || !self->lights.empty() || HasPlayersLocked(self) || self->player_was_lit)
    {
        EmitGridLocked(self);
        self->dirty = false;
    }
    return amBX_OK;
}

static amBX_RESULT __cdecl Engine_GetVersionInfo(Engine*, int* maj, int* min, int* rev, int* build)
{
    if(maj)
        *maj = 1;
    if(min)
        *min = 0;
    if(rev)
        *rev = 0;
    if(build)
        *build = 0;
    return amBX_OK;
}

static amBX_RESULT __cdecl Engine_RunThread(Engine* self, int, int)
{
    if(self)
        StartRenderThread(self);
    return amBX_OK;
}

static amBX_RESULT __cdecl Engine_StopThread(Engine* self, int)
{
    if(!self)
        return amBX_OK;
    self->render_stop = true;
    if(self->render_thread.joinable())
        self->render_thread.join();
    return amBX_OK;
}

static const IamBX_Vtbl kEngineVtbl = {
    Engine_Release,
    Engine_CreateLight,
    Engine_CreateFan,
    Engine_CreateRumble,
    Engine_CreateMovie,
    Engine_CreateEvent,
    Engine_SetAllEnabled,
    Engine_Update,
    Engine_GetVersionInfo,
    Engine_RunThread,
    Engine_StopThread,
};

} // namespace

extern "C" __declspec(dllexport) amBX_RESULT __cdecl amBXCreateInterface(
    Engine** out_engine,
    amBX_u32 /*major*/,
    amBX_u32 /*minor*/,
    const char* app_name,
    const char* app_ver,
    void* /*mem*/,
    amBX_bool using_threads)
{
    if(!out_engine)
        return amBX_BAD_ARGS;

    GwCapture::BeginSession();
    char detail[160];
    std::snprintf(detail,
                  sizeof(detail),
                  "app=%s ver=%s threads=%d",
                  app_name ? app_name : "(null)",
                  app_ver ? app_ver : "(null)",
                  using_threads ? 1 : 0);
    GwCapture::LogApi("amBXCreateInterface", detail);

    Engine* eng = new (std::nothrow) Engine();
    if(!eng)
        return amBX_OUT_OF_MEMORY;
    eng->vtbl = kEngineVtbl;
    {
        std::lock_guard<std::mutex> lock(g_engines_mutex);
        g_engines.push_back(eng);
    }
    *out_engine = eng;
    if(using_threads)
        StartRenderThread(eng);
    return amBX_OK;
}

BOOL APIENTRY DllMain(HMODULE, DWORD reason, LPVOID)
{
    if(reason == DLL_PROCESS_ATTACH)
    {
        GwCapture::BeginSession();
        GwCapture::LogApi("DllMain", "ATTACH ambxrt");
    }
    else if(reason == DLL_PROCESS_DETACH)
    {
        GwUdp::PushEndSession("ambxrt");
        GwCapture::LogApi("DllMain", "DETACH");
        GwCapture::EndSession();
    }
    return TRUE;
}
