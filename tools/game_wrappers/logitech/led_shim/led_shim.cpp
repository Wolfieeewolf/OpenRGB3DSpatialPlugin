// SPDX-License-Identifier: GPL-2.0-only
// Logitech LED Illumination / Lightsync proxy → GW01 DeviceGrid + capture log.
//
// Games LoadLibrary LogitechLed.dll or LogitechLedEnginesWrapper.dll.
// Bitmap path is the real animation lane (21×6 BGRA). Solid / zone calls fill
// the matching GwUdp channel. Flash/pulse run on a small worker thread (best-effort
// timing). Behaviour follows the official Logitech Gaming LED SDK docs (v9.00).

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "LogitechLEDLib.h"
#include "../../common/gw_udp_emit.h"
#include "../../common/gw_sdk_client.h"
#include "../../common/gw_capture_log.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>

namespace
{

constexpr int kBitmapW = LOGI_LED_BITMAP_WIDTH;
constexpr int kBitmapH = LOGI_LED_BITMAP_HEIGHT;
constexpr int kBitmapKeys = kBitmapW * kBitmapH;

std::mutex g_mu;
bool g_init = false;
int g_target = LOGI_DEVICETYPE_ALL;
std::uint32_t g_kb[kBitmapKeys]{};
std::uint32_t g_saved_kb[kBitmapKeys]{};
std::uint32_t g_mouse = 0;
std::uint32_t g_mousepad = 0;
std::uint32_t g_headset = 0;
std::uint32_t g_speaker = 0;
std::uint32_t g_saved_mouse = 0;
std::uint32_t g_saved_mousepad = 0;
std::uint32_t g_saved_headset = 0;
std::uint32_t g_saved_speaker = 0;
char g_source[24] = "logi:";

/** GW01 source: "logi:<exe>" (24-byte field) so profiles/banner key off the game. */
void InitSourceName()
{
#ifdef _WIN32
    wchar_t path_w[MAX_PATH]{};
    if(GetModuleFileNameW(nullptr, path_w, MAX_PATH) == 0)
        return;
    const wchar_t* base = path_w;
    for(const wchar_t* p = path_w; *p; ++p)
    {
        if(*p == L'\\' || *p == L'/')
            base = p + 1;
    }
    char utf8[MAX_PATH]{};
    if(WideCharToMultiByte(CP_UTF8, 0, base, -1, utf8, (int)sizeof(utf8), nullptr, nullptr) <= 0)
        return;
    std::snprintf(g_source, sizeof(g_source), "logi:%s", utf8);
#endif
}

const char* Source()
{
    return g_source;
}

std::uint32_t PctToColorRef(int rPct, int gPct, int bPct)
{
    const auto clampPct = [](int v) {
        if(v < 0)
            return 0;
        if(v > 100)
            return 100;
        return v;
    };
    const int r = (clampPct(rPct) * 255 + 50) / 100;
    const int g = (clampPct(gPct) * 255 + 50) / 100;
    const int b = (clampPct(bPct) * 255 + 50) / 100;
    return RGB(r, g, b);
}

void FillKeyboard(std::uint32_t color)
{
    for(int i = 0; i < kBitmapKeys; ++i)
        g_kb[i] = color;
}

void EmitLocked()
{
    if(!g_init)
        return;

    const bool wantPerKey = (g_target & LOGI_DEVICETYPE_PERKEY_RGB) != 0;
    const bool wantRgb = (g_target & LOGI_DEVICETYPE_RGB) != 0;
    const bool wantMono = (g_target & LOGI_DEVICETYPE_MONOCHROME) != 0;
    const bool wantAny = wantPerKey || wantRgb || wantMono || g_target == 0;

    /* Games call SetTargetDevice/SetLighting/SetLightingFromBitmap every frame
     * (Terraria ~30 Hz × 4 calls). Skip emits that change nothing so the game
     * thread is not logging/queueing the same frame 100+ times a second; a short
     * keep-alive still re-sends so the plugin never sees the source go idle. */
    {
        const std::uint32_t peri[4] = {g_mouse, g_mousepad, g_headset, g_speaker};
        const int mask = ((wantAny || wantPerKey) ? 1 : 0) | ((wantAny || wantRgb) ? 2 : 0);
        const std::uint64_t now = GetTickCount64();
        static std::uint32_t last_kb[kBitmapKeys]{};
        static std::uint32_t last_peri[4]{};
        static int last_mask = -1;
        static std::uint64_t last_ms = 0;
        const bool same = mask == last_mask && std::memcmp(last_kb, g_kb, sizeof(last_kb)) == 0 &&
                          std::memcmp(last_peri, peri, sizeof(last_peri)) == 0;
        if(same && (now - last_ms) < 250)
            return;
        std::memcpy(last_kb, g_kb, sizeof(last_kb));
        std::memcpy(last_peri, peri, sizeof(last_peri));
        last_mask = mask;
        last_ms = now;
    }

    if(wantAny || wantPerKey)
    {
        GwCapture::LogGrid("Keyboard", 0, g_kb, kBitmapH, kBitmapW);
        GwUdp::SetDeviceGridColorRef(GwUdp::DeviceId::Keyboard, g_kb, kBitmapH, kBitmapW, Source());
    }
    if(wantAny || wantRgb)
    {
        GwCapture::LogStatic("Mouse", 0, g_mouse);
        GwUdp::SetDeviceColorRef(GwUdp::DeviceId::Mouse, g_mouse, Source());
        GwCapture::LogStatic("Mousepad", 0, g_mousepad);
        GwUdp::SetDeviceColorRef(GwUdp::DeviceId::Mousepad, g_mousepad, Source());
        GwCapture::LogStatic("Headset", 0, g_headset);
        GwUdp::SetDeviceColorRef(GwUdp::DeviceId::Headset, g_headset, Source());
        GwCapture::LogStatic("ChromaLink", 0, g_speaker);
        GwUdp::SetDeviceColorRef(GwUdp::DeviceId::ChromaLink, g_speaker, Source());
    }
}

// Bitmap cell for a LogiLed::KeyName, or -1 when the key has no cell.
// Layout is the real 21x6 Logitech key bitmap (cell = byte offset / 4), taken from
// the Aurora-RGB/Aurora-Wrappers LogiLED wrapper's reverse-engineered BITLOC table.
int KeyNameToBitmapIndex(int keyName)
{
    struct Map
    {
        int key;
        int cell;
    };
    static const Map kMap[] = {
        {LogiLed::ESC, 0},          {LogiLed::F1, 1},           {LogiLed::F2, 2},
        {LogiLed::F3, 3},           {LogiLed::F4, 4},           {LogiLed::F5, 5},
        {LogiLed::F6, 6},           {LogiLed::F7, 7},           {LogiLed::F8, 8},
        {LogiLed::F9, 9},           {LogiLed::F10, 10},         {LogiLed::F11, 11},
        {LogiLed::F12, 12},         {LogiLed::PRINT_SCREEN, 13}, {LogiLed::SCROLL_LOCK, 14},
        {LogiLed::PAUSE_BREAK, 15},
        {LogiLed::TILDE, 21},       {LogiLed::ONE, 22},         {LogiLed::TWO, 23},
        {LogiLed::THREE, 24},       {LogiLed::FOUR, 25},        {LogiLed::FIVE, 26},
        {LogiLed::SIX, 27},         {LogiLed::SEVEN, 28},       {LogiLed::EIGHT, 29},
        {LogiLed::NINE, 30},        {LogiLed::ZERO, 31},        {LogiLed::MINUS, 32},
        {LogiLed::EQUALS, 33},      {LogiLed::BACKSPACE, 34},   {LogiLed::INSERT, 35},
        {LogiLed::HOME, 36},        {LogiLed::PAGE_UP, 37},     {LogiLed::NUM_LOCK, 38},
        {LogiLed::NUM_SLASH, 39},   {LogiLed::NUM_ASTERISK, 40}, {LogiLed::NUM_MINUS, 41},
        {LogiLed::TAB, 42},         {LogiLed::Q, 43},           {LogiLed::W, 44},
        {LogiLed::E, 45},           {LogiLed::R, 46},           {LogiLed::T, 47},
        {LogiLed::Y, 48},           {LogiLed::U, 49},           {LogiLed::I, 50},
        {LogiLed::O, 51},           {LogiLed::P, 52},           {LogiLed::OPEN_BRACKET, 53},
        {LogiLed::CLOSE_BRACKET, 54}, {LogiLed::BACKSLASH, 55}, {LogiLed::KEYBOARD_DELETE, 56},
        {LogiLed::END, 57},         {LogiLed::PAGE_DOWN, 58},   {LogiLed::NUM_SEVEN, 59},
        {LogiLed::NUM_EIGHT, 60},   {LogiLed::NUM_NINE, 61},    {LogiLed::NUM_PLUS, 62},
        {LogiLed::CAPS_LOCK, 63},   {LogiLed::A, 64},           {LogiLed::S, 65},
        {LogiLed::D, 66},           {LogiLed::F, 67},           {LogiLed::G, 68},
        {LogiLed::H, 69},           {LogiLed::J, 70},           {LogiLed::K, 71},
        {LogiLed::L, 72},           {LogiLed::SEMICOLON, 73},   {LogiLed::APOSTROPHE, 74},
        {LogiLed::ISO_TILDE, 75},   {LogiLed::ENTER, 76},       {LogiLed::NUM_FOUR, 80},
        {LogiLed::NUM_FIVE, 81},    {LogiLed::NUM_SIX, 82},
        {LogiLed::LEFT_SHIFT, 84},  {LogiLed::ISO_BACKSLASH, 85}, {LogiLed::Z, 86},
        {LogiLed::X, 87},           {LogiLed::C, 88},           {LogiLed::V, 89},
        {LogiLed::B, 90},           {LogiLed::N, 91},           {LogiLed::M, 92},
        {LogiLed::COMMA, 93},       {LogiLed::PERIOD, 94},      {LogiLed::FORWARD_SLASH, 95},
        {LogiLed::RIGHT_SHIFT, 97}, {LogiLed::ARROW_UP, 99},    {LogiLed::NUM_ONE, 101},
        {LogiLed::NUM_TWO, 102},    {LogiLed::NUM_THREE, 103},  {LogiLed::NUM_ENTER, 104},
        {LogiLed::LEFT_CONTROL, 105}, {LogiLed::LEFT_WINDOWS, 106}, {LogiLed::LEFT_ALT, 107},
        {LogiLed::SPACE, 110},      {LogiLed::RIGHT_ALT, 116},  {LogiLed::RIGHT_WINDOWS, 117},
        {LogiLed::APPLICATION_SELECT, 118}, {LogiLed::RIGHT_CONTROL, 119},
        {LogiLed::ARROW_LEFT, 120}, {LogiLed::ARROW_DOWN, 121}, {LogiLed::ARROW_RIGHT, 122},
        {LogiLed::NUM_ZERO, 123},   {LogiLed::NUM_PERIOD, 124},
    };
    for(const Map& m : kMap)
    {
        if(m.key == keyName)
            return m.cell;
    }
    return -1;
}
void SetKeyColor(int keyName, std::uint32_t color)
{
    if((g_target & LOGI_DEVICETYPE_PERKEY_RGB) == 0)
        return; // per-key calls are ignored while only RGB/MONO devices are targeted
    const int idx = KeyNameToBitmapIndex(keyName);
    if(idx >= 0 && idx < kBitmapKeys)
        g_kb[idx] = color;
}

// ---- Effects (LogiLedFlashLighting / PulseLighting / *SingleKey) -------------
// The real SDK runs these inside G HUB. Here a small worker thread animates them
// and restores the saved lighting when a timed effect ends. Timing is best-effort:
// the SDK docs do not say whether "interval" is the half-period or the full period,
// so flash/pulse use a full period of 2 * interval.

constexpr unsigned kFxTickMs = 25;

struct LightFx
{
    bool active = false;
    bool pulse = false;
    std::uint32_t color = 0;
    int duration = 0; // 0 == infinite
    int interval = 100;
    int target = LOGI_DEVICETYPE_ALL; // SetTargetDevice mask captured when the effect started
    ULONGLONG start = 0;
};

struct KeyFx
{
    bool active = false;
    bool pulse = false;
    bool infinite = false;
    std::uint32_t from = 0;
    std::uint32_t to = 0;
    int duration = 0;
    int interval = 100;
    ULONGLONG start = 0;
};

LightFx g_fx;
KeyFx g_keyfx[kBitmapKeys];
bool g_fx_thread = false;
std::uint32_t g_fx_saved_kb[kBitmapKeys]{};
std::uint32_t g_fx_saved_mouse = 0;
std::uint32_t g_fx_saved_mousepad = 0;
std::uint32_t g_fx_saved_headset = 0;
std::uint32_t g_fx_saved_speaker = 0;
std::uint32_t g_saved_key[kBitmapKeys]{};
bool g_excluded[kBitmapKeys]{};

std::uint32_t Lerp(std::uint32_t a, std::uint32_t b, float t)
{
    const auto mix = [t](int x, int y) { return static_cast<int>(x + (y - x) * t + 0.5f); };
    return RGB(mix(GetRValue(a), GetRValue(b)), mix(GetGValue(a), GetGValue(b)), mix(GetBValue(a), GetBValue(b)));
}

/**
 * Whole-device colour honouring LogiLedSetTargetDevice. Per the SDK, per-key keyboards ignore
 * calls made while only MONOCHROME/RGB are targeted (Terraria alternates RGB then PERKEY every frame).
 */
void ApplyColorForTarget(std::uint32_t c, int target)
{
    if(target & LOGI_DEVICETYPE_PERKEY_RGB)
        FillKeyboard(c);
    if(target & (LOGI_DEVICETYPE_RGB | LOGI_DEVICETYPE_MONOCHROME))
        g_mouse = g_mousepad = g_headset = g_speaker = c;
}

bool KeyboardTargeted()
{
    return (g_target & LOGI_DEVICETYPE_PERKEY_RGB) != 0;
}

void RestoreFxSavedLocked()
{
    std::memcpy(g_kb, g_fx_saved_kb, sizeof(g_kb));
    g_mouse = g_fx_saved_mouse;
    g_mousepad = g_fx_saved_mousepad;
    g_headset = g_fx_saved_headset;
    g_speaker = g_fx_saved_speaker;
}

/** @return true while any effect is still running. */
bool TickEffectsLocked()
{
    const ULONGLONG now = GetTickCount64();
    bool changed = false;
    bool any = false;

    if(g_fx.active)
    {
        const ULONGLONG elapsed = now - g_fx.start;
        const int period = (g_fx.interval > 0 ? g_fx.interval : 100) * 2;
        if(g_fx.duration > 0 && elapsed >= static_cast<ULONGLONG>(g_fx.duration))
        {
            g_fx.active = false;
            RestoreFxSavedLocked();
        }
        else
        {
            const int phase = static_cast<int>(elapsed % static_cast<ULONGLONG>(period));
            std::uint32_t c = 0;
            if(g_fx.pulse)
            {
                const float t = phase < period / 2 ? phase / (period / 2.0f) : (period - phase) / (period / 2.0f);
                c = Lerp(0, g_fx.color, t);
            }
            else
            {
                c = phase < period / 2 ? g_fx.color : 0;
            }
            ApplyColorForTarget(c, g_fx.target);
            any = true;
        }
        changed = true;
    }

    for(int i = 0; i < kBitmapKeys; ++i)
    {
        KeyFx& k = g_keyfx[i];
        if(!k.active)
            continue;
        const ULONGLONG elapsed = now - k.start;
        if(!k.infinite && k.duration > 0 && elapsed >= static_cast<ULONGLONG>(k.duration))
        {
            k.active = false;
            g_kb[i] = k.pulse ? k.to : g_saved_key[i];
            changed = true;
            continue;
        }
        const int step = k.pulse ? (k.duration > 0 ? k.duration : 1000) : (k.interval > 0 ? k.interval : 100);
        const int period = step * 2;
        const int phase = static_cast<int>(elapsed % static_cast<ULONGLONG>(period));
        if(k.pulse)
        {
            const float t = k.infinite
                                ? (phase < step ? phase / static_cast<float>(step) : (period - phase) / static_cast<float>(step))
                                : static_cast<float>(elapsed) / static_cast<float>(k.duration);
            g_kb[i] = Lerp(k.from, k.to, t > 1.0f ? 1.0f : t);
        }
        else
        {
            g_kb[i] = phase < step ? k.from : 0;
        }
        any = true;
        changed = true;
    }

    if(changed)
        EmitLocked();
    return any;
}

DWORD WINAPI FxThreadProc(LPVOID)
{
    for(;;)
    {
        Sleep(kFxTickMs);
        std::lock_guard<std::mutex> lock(g_mu);
        if(!g_init || !TickEffectsLocked())
        {
            g_fx_thread = false;
            return 0;
        }
    }
}

void EnsureFxThreadLocked()
{
    if(g_fx_thread)
        return;
    HANDLE h = CreateThread(nullptr, 0, FxThreadProc, nullptr, 0, nullptr);
    if(h)
    {
        g_fx_thread = true;
        CloseHandle(h);
    }
}

void SnapshotForFxLocked()
{
    std::memcpy(g_fx_saved_kb, g_kb, sizeof(g_kb));
    g_fx_saved_mouse = g_mouse;
    g_fx_saved_mousepad = g_mousepad;
    g_fx_saved_headset = g_headset;
    g_fx_saved_speaker = g_speaker;
}

bool StartLightFx(bool pulse, int r, int g, int b, int durationMs, int intervalMs)
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!g_init || g_fx.active)
        return false; // SDK: false if another effect is running
    SnapshotForFxLocked();
    g_fx.active = true;
    g_fx.pulse = pulse;
    g_fx.color = PctToColorRef(r, g, b);
    g_fx.duration = durationMs;
    g_fx.interval = intervalMs;
    g_fx.start = GetTickCount64();
    g_fx.target = g_target;
    char detail[128];
    std::snprintf(detail, sizeof(detail), "rgb=%d,%d,%d dur=%d interval=%d", r, g, b, durationMs, intervalMs);
    GwCapture::LogApi(pulse ? "LogiLedPulseLighting" : "LogiLedFlashLighting", detail);
    TickEffectsLocked();
    EnsureFxThreadLocked();
    return true;
}

bool StartKeyFx(int keyName, bool pulse, std::uint32_t from, std::uint32_t to, int durationMs, int intervalMs, bool infinite)
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!g_init)
        return false;
    if(!KeyboardTargeted())
        return true;
    const int idx = KeyNameToBitmapIndex(keyName);
    if(idx < 0 || idx >= kBitmapKeys)
        return true; // key has no cell on the 21x6 lattice; SDK still reports success
    KeyFx& k = g_keyfx[idx];
    if(!k.active)
        g_saved_key[idx] = g_kb[idx];
    k.active = true;
    k.pulse = pulse;
    k.infinite = infinite || durationMs <= 0;
    k.from = from;
    k.to = to;
    k.duration = durationMs;
    k.interval = intervalMs;
    k.start = GetTickCount64();
    TickEffectsLocked();
    EnsureFxThreadLocked();
    return true;
}

void StopAllEffectsLocked()
{
    if(g_fx.active)
    {
        g_fx.active = false;
        RestoreFxSavedLocked();
    }
    for(int i = 0; i < kBitmapKeys; ++i)
    {
        if(g_keyfx[i].active)
        {
            g_keyfx[i].active = false;
            g_kb[i] = g_saved_key[i];
        }
    }
}

} // namespace

extern "C" {

bool LogiLedInit()
{
    std::lock_guard<std::mutex> lock(g_mu);
    InitSourceName();
    g_init = true;
    g_target = LOGI_DEVICETYPE_ALL;
    StopAllEffectsLocked();
    std::memset(g_excluded, 0, sizeof(g_excluded));
    FillKeyboard(0);
    g_mouse = g_mousepad = g_headset = g_speaker = 0;
    GwCapture::BeginSession();
    GwCapture::LogApi("LogiLedInit", Source());
    return true;
}

bool LogiLedInitWithName(const char name[])
{
    char detail[160];
    std::snprintf(detail, sizeof(detail), "name=%s src=%s", name ? name : "(null)", Source());
    {
        std::lock_guard<std::mutex> lock(g_mu);
        InitSourceName();
        g_init = true;
        g_target = LOGI_DEVICETYPE_ALL;
        StopAllEffectsLocked();
        std::memset(g_excluded, 0, sizeof(g_excluded));
        FillKeyboard(0);
        g_mouse = g_mousepad = g_headset = g_speaker = 0;
        GwCapture::BeginSession();
        GwCapture::LogApi("LogiLedInitWithName", detail);
    }
    return true;
}

bool LogiLedGetSdkVersion(int* majorNum, int* minorNum, int* buildNum)
{
    if(majorNum)
        *majorNum = 9;
    if(minorNum)
        *minorNum = 87;
    if(buildNum)
        *buildNum = 0;
    return true;
}

bool LogiLedGetConfigOptionNumber(const wchar_t*, double* defaultValue)
{
    (void)defaultValue;
    return true;
}

bool LogiLedGetConfigOptionBool(const wchar_t*, bool* defaultValue)
{
    (void)defaultValue;
    return true;
}

bool LogiLedGetConfigOptionColor(const wchar_t*, int*, int*, int*)
{
    return true;
}

bool LogiLedGetConfigOptionRect(const wchar_t*, int*, int*, int*, int*)
{
    return true;
}

bool LogiLedGetConfigOptionString(const wchar_t*, wchar_t*, int)
{
    return true;
}

bool LogiLedGetConfigOptionKeyInput(const wchar_t*, wchar_t*, int)
{
    return true;
}

bool LogiLedGetConfigOptionSelect(const wchar_t*, wchar_t*, int*, const wchar_t*, int)
{
    return true;
}

bool LogiLedGetConfigOptionRange(const wchar_t*, int*, int, int)
{
    return true;
}

bool LogiLedSetConfigOptionLabel(const wchar_t*, wchar_t*)
{
    return true;
}

bool LogiLedSetTargetDevice(int targetDevice)
{
    std::lock_guard<std::mutex> lock(g_mu);
    g_target = targetDevice;
    char detail[64];
    std::snprintf(detail, sizeof(detail), "target=0x%X", targetDevice);
    GwCapture::LogApi("LogiLedSetTargetDevice", detail);
    return g_init;
}

bool LogiLedSaveCurrentLighting()
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!g_init)
        return false;
    std::memcpy(g_saved_kb, g_kb, sizeof(g_kb));
    g_saved_mouse = g_mouse;
    g_saved_mousepad = g_mousepad;
    g_saved_headset = g_headset;
    g_saved_speaker = g_speaker;
    GwCapture::LogApi("LogiLedSaveCurrentLighting", "ok");
    return true;
}

bool LogiLedRestoreLighting()
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!g_init)
        return false;
    std::memcpy(g_kb, g_saved_kb, sizeof(g_kb));
    g_mouse = g_saved_mouse;
    g_mousepad = g_saved_mousepad;
    g_headset = g_saved_headset;
    g_speaker = g_saved_speaker;
    GwCapture::LogApi("LogiLedRestoreLighting", "ok");
    EmitLocked();
    return true;
}

bool LogiLedSetLighting(int redPercentage, int greenPercentage, int bluePercentage)
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!g_init)
        return false;
    const std::uint32_t c = PctToColorRef(redPercentage, greenPercentage, bluePercentage);
    ApplyColorForTarget(c, g_target);
    char detail[96];
    std::snprintf(detail, sizeof(detail), "rgb=%d,%d,%d", redPercentage, greenPercentage, bluePercentage);
    GwCapture::LogApi("LogiLedSetLighting", detail);
    EmitLocked();
    return true;
}

bool LogiLedFlashLighting(int redPercentage,
                          int greenPercentage,
                          int bluePercentage,
                          int milliSecondsDuration,
                          int milliSecondsInterval)
{
    return StartLightFx(false, redPercentage, greenPercentage, bluePercentage, milliSecondsDuration, milliSecondsInterval);
}

bool LogiLedPulseLighting(int redPercentage,
                          int greenPercentage,
                          int bluePercentage,
                          int milliSecondsDuration,
                          int milliSecondsInterval)
{
    return StartLightFx(true, redPercentage, greenPercentage, bluePercentage, milliSecondsDuration, milliSecondsInterval);
}

bool LogiLedStopEffects()
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!g_init)
        return false;
    GwCapture::LogApi("LogiLedStopEffects", "ok");
    StopAllEffectsLocked();
    EmitLocked();
    return true;
}

bool LogiLedSetLightingFromBitmap(unsigned char bitmap[])
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!g_init || !bitmap)
        return false;
    if(!KeyboardTargeted())
        return true; // per-key bitmap is ignored while only RGB/MONO devices are targeted

    for(int i = 0; i < kBitmapKeys; ++i)
    {
        const unsigned char* px = bitmap + i * 4;
        // Per the SDK: alpha 0 leaves the key untouched (partial updates) and keys listed
        // via LogiLedExcludeKeysFromBitmap are skipped. Bitmap is BGRA.
        if(px[3] == 0 || g_excluded[i])
            continue;
        g_kb[i] = RGB(px[2], px[1], px[0]);
    }
    GwCapture::LogApi("LogiLedSetLightingFromBitmap", "21x6");
    EmitLocked();
    return true;
}

bool LogiLedSetLightingForKeyWithScanCode(int keyCode,
                                          int redPercentage,
                                          int greenPercentage,
                                          int bluePercentage)
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!g_init)
        return false;
    SetKeyColor(keyCode, PctToColorRef(redPercentage, greenPercentage, bluePercentage));
    EmitLocked();
    return true;
}

bool LogiLedSetLightingForKeyWithHidCode(int keyCode,
                                         int redPercentage,
                                         int greenPercentage,
                                         int bluePercentage)
{
    return LogiLedSetLightingForKeyWithScanCode(keyCode, redPercentage, greenPercentage, bluePercentage);
}

bool LogiLedSetLightingForKeyWithQuartzCode(int keyCode,
                                            int redPercentage,
                                            int greenPercentage,
                                            int bluePercentage)
{
    return LogiLedSetLightingForKeyWithScanCode(keyCode, redPercentage, greenPercentage, bluePercentage);
}

bool LogiLedSetLightingForKeyWithKeyName(LogiLed::KeyName keyName,
                                         int redPercentage,
                                         int greenPercentage,
                                         int bluePercentage)
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!g_init)
        return false;
    SetKeyColor(static_cast<int>(keyName), PctToColorRef(redPercentage, greenPercentage, bluePercentage));
    EmitLocked();
    return true;
}

bool LogiLedSaveLightingForKey(LogiLed::KeyName keyName)
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!g_init)
        return false;
    const int idx = KeyNameToBitmapIndex(static_cast<int>(keyName));
    if(idx >= 0)
        g_saved_key[idx] = g_kb[idx];
    return true;
}

bool LogiLedRestoreLightingForKey(LogiLed::KeyName keyName)
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!g_init)
        return false;
    const int idx = KeyNameToBitmapIndex(static_cast<int>(keyName));
    if(idx >= 0)
    {
        g_kb[idx] = g_saved_key[idx];
        EmitLocked();
    }
    return true;
}

bool LogiLedExcludeKeysFromBitmap(LogiLed::KeyName* keyList, int listCount)
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!g_init)
        return false;
    std::memset(g_excluded, 0, sizeof(g_excluded));
    if(keyList)
    {
        for(int i = 0; i < listCount; ++i)
        {
            const int idx = KeyNameToBitmapIndex(static_cast<int>(keyList[i]));
            if(idx >= 0)
                g_excluded[idx] = true;
        }
    }
    return true;
}

bool LogiLedFlashSingleKey(LogiLed::KeyName keyName,
                           int redPercentage,
                           int greenPercentage,
                           int bluePercentage,
                           int msDuration,
                           int msInterval)
{
    return StartKeyFx(static_cast<int>(keyName),
                      false,
                      PctToColorRef(redPercentage, greenPercentage, bluePercentage),
                      0,
                      msDuration,
                      msInterval,
                      msDuration <= 0);
}

bool LogiLedPulseSingleKey(LogiLed::KeyName keyName,
                           int startRedPercentage,
                           int startGreenPercentage,
                           int startBluePercentage,
                           int finishRedPercentage,
                           int finishGreenPercentage,
                           int finishBluePercentage,
                           int msDuration,
                           bool isInfinite)
{
    return StartKeyFx(static_cast<int>(keyName),
                      true,
                      PctToColorRef(startRedPercentage, startGreenPercentage, startBluePercentage),
                      PctToColorRef(finishRedPercentage, finishGreenPercentage, finishBluePercentage),
                      msDuration,
                      100,
                      isInfinite);
}

bool LogiLedStopEffectsOnKey(LogiLed::KeyName keyName)
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!g_init)
        return false;
    const int idx = KeyNameToBitmapIndex(static_cast<int>(keyName));
    if(idx >= 0 && g_keyfx[idx].active)
    {
        g_keyfx[idx].active = false;
        g_kb[idx] = g_saved_key[idx];
        EmitLocked();
    }
    return true;
}

bool LogiLedSetLightingForTargetZone(LogiLed::DeviceType deviceType,
                                     int zone,
                                     int redPercentage,
                                     int greenPercentage,
                                     int bluePercentage)
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!g_init)
        return false;
    const std::uint32_t c = PctToColorRef(redPercentage, greenPercentage, bluePercentage);
    char detail[96];
    std::snprintf(detail,
                  sizeof(detail),
                  "dev=%d zone=%d rgb=%d,%d,%d",
                  static_cast<int>(deviceType),
                  zone,
                  redPercentage,
                  greenPercentage,
                  bluePercentage);
    GwCapture::LogApi("LogiLedSetLightingForTargetZone", detail);

    switch(deviceType)
    {
    case LogiLed::Keyboard:
        FillKeyboard(c);
        break;
    case LogiLed::Mouse:
        g_mouse = c;
        break;
    case LogiLed::Mousemat:
        g_mousepad = c;
        break;
    case LogiLed::Headset:
        g_headset = c;
        break;
    case LogiLed::Speaker:
        g_speaker = c;
        break;
    default:
        g_speaker = c;
        break;
    }
    EmitLocked();
    return true;
}

void LogiLedShutdown()
{
    std::lock_guard<std::mutex> lock(g_mu);
    GwCapture::LogApi("LogiLedShutdown", "ok");
    StopAllEffectsLocked();
    GwUdp::PushEndSession(Source());
    GwCapture::EndSession();
    g_init = false;
}

} // extern "C"

#ifdef _WIN32
BOOL APIENTRY DllMain(HMODULE, DWORD reason, LPVOID)
{
    if(reason == DLL_PROCESS_ATTACH)
    {
        InitSourceName();
        /* Full capture flushes every line on the game thread and lagged Terraria;
         * default to sampled unless the user set OPENRGB_GW_CAPTURE themselves. */
        if(GetEnvironmentVariableA("OPENRGB_GW_CAPTURE", nullptr, 0) == 0)
            SetEnvironmentVariableA("OPENRGB_GW_CAPTURE", "sampled");
        GwCapture::BeginSession();
        GwCapture::LogApi("DllMain", Source());
    }
    else if(reason == DLL_PROCESS_DETACH)
    {
        GwUdp::PushEndSession(Source());
        GwCapture::LogApi("DllMain", "DETACH");
        GwCapture::EndSession();
    }
    return TRUE;
}
#endif
