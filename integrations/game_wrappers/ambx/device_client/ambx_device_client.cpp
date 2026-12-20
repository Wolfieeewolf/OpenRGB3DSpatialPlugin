// SPDX-License-Identifier: GPL-2.0-or-later
//
// ambx_device_client: OpenRGB as an amBX *device*. Registers nine compass
// units (light + fan + rumbler each) with the Philips amBX engine
// (amBX_Service.exe), so every amBX app on the PC (games, FXGen, Illuminate,
// DirectControl…) drives OpenRGB through the stock engine — no per-game DLL.
// For PCs with the Philips software installed; the per-game winmm.dll stays
// the route for PCs without it.
//
// Call sequence follows the SDK's Virtual amBX Test Tool (2009):
//   IamBXCOM::amBX_EntryPoint(0x01010100) -> Core (flat tables, cdecl, self first)
//   Core[7](core, &driver, name, version, 2000)        IDeviceDriver
//   driver[2](driver, OnDriverEvent, ctx)               engine announces a slot id later
//   driver[3](driver, 0, &client, 10000)                device client, opened at once for slot 0
//   client[3](client, &stream)                          OpenScriptStream
//   client[4](client, stream, xml, len, &n, 30000)      write <amBX> device list
//   stream[1](stream, 30000), stream[0](stream)         commit, release
//   client[2](client, OnData, ctx)                      command arrival
//   client[5](client, in, buf, 1024, &len, 1000)        read one command
//   Core[11](core, &app, name, version, 2000); app[2](app, OnAppEvent, ctx); app[3](app, 2000)
//     second engine link; its connection object delivers commands the same way
//     (conn[3](conn,0,0,10000), conn[1](conn, OnData), conn[2]->[0](OnLost), conn[5] read).
//
// A command is a list of records: u16 type, u16 size, payload[size].
//   type 0     u16 code (0 = stop, 1 = play, 2 = attribute)
//   type 1     u16 len + device id (lower case), u16 len + command
//              (setcolour / setfan / playrumble)
//   type 2     8 bytes (sequence; unused)
//   type 3     payload+0xA u16 len, +0xC value text
//   type 4     payload+0xA u16 len, +0xC text, payload+8 u16 count, then
//              count x (u16 len, text) (not seen yet; parsed as a fallback)
//   type 0x8000 attribute (Position / Enabled / Suspended / ScalingFactor)
// Values (seen live): light "034 067 041 " (0..100 each), fan "091 ",
// rumbler "amBX_road            069 08.30 1" (waveform, intensity, speed, ?).
// Each device is registered as "<device>ID<description> ID </description>…";
// the engine names devices by the text right after <device>.
//
// Usage: ambx_device_client [--seconds N] [--log file] [--no-openrgb] [--kinds lfr] [--heights]
// --heights registers 27 lights (9 compass spots x top/middle/bottom, as Philips' USB driver
// gives each light a <height>), so apps that address heights get real layers.
// Win32 only (the Philips DLL is 32-bit).
#include <windows.h>
#include <objbase.h>

#include "../cube/ambx_cube.h"
#include "../player/ambx_player.h"
#include "../../common/gw_sdk_client.h"
#include "../../common/gw_udp_emit.h"

#include <atomic>
#include <cctype>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

namespace
{
constexpr std::uint32_t kOk = 0x3E8;
const char* kSource = "ambx_device_client";

const CLSID kClsid = {0x8C779023, 0xBD0E, 0x43A0, {0xA8, 0x76, 0xC4, 0xA5, 0x4E, 0x0A, 0x7D, 0x5C}};
const IID kIid = {0x2FEBF6A6, 0x9B56, 0x488B, {0x8D, 0x2A, 0x35, 0x84, 0x8D, 0xD4, 0xAC, 0x92}};

using Fn = std::uint32_t(__cdecl*)(...);
using Table = void**;

struct EntryOut
{
    std::uint32_t status;
    void* core;
    void* teardown;
};

Fn Slot(void* t, int i)
{
    return (Fn)((Table)t)[i];
}

/* ---------- logging ---------- */
std::mutex g_log_mu;
FILE* g_log = nullptr;
bool g_verbose = false;

void Log(const char* fmt, ...)
{
    char buf[4096];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    SYSTEMTIME st;
    GetLocalTime(&st);
    std::lock_guard<std::mutex> lk(g_log_mu);
    std::printf("%02d:%02d:%02d.%03d %s\n", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, buf);
    std::fflush(stdout);
    if(g_log)
    {
        std::fprintf(g_log, "%02d:%02d:%02d.%03d %s\n", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
                     buf);
        std::fflush(g_log);
    }
}

/* ---------- units ---------- */
struct Unit
{
    const char* name;
    int cell; /* AmbxPlayer::Cell */
};
const Unit kUnits[] = {{"N", AmbxPlayer::N},   {"NE", AmbxPlayer::NE}, {"E", AmbxPlayer::E},
                       {"SE", AmbxPlayer::SE}, {"S", AmbxPlayer::S},   {"SW", AmbxPlayer::SW},
                       {"W", AmbxPlayer::W},   {"NW", AmbxPlayer::NW}, {"C", AmbxPlayer::C}};

enum class Kind
{
    Light,
    Fan,
    Rumble,
};
const char* KindName(Kind k)
{
    return k == Kind::Light ? "light" : k == Kind::Fan ? "fan" : "rumble";
}

/* Lower case: the engine echoes ids lower-cased (Virtual amBX keys its devices with tolower). */
bool g_heights = false; /* --heights: 27 lights (3 heights) instead of 9 */
const char* const kHeightName[3] = {"top", "middle", "bottom"}; /* AmbxPlayer layer order */

/* layer -1 = the light covers every height (9-light mode). */
std::string DeviceId(Kind k, const char* unit, int layer = -1)
{
    std::string id = std::string("openrgb_") + KindName(k) + "_" + unit;
    if(layer >= 0)
        id += std::string("_") + kHeightName[layer];
    for(char& c : id)
        c = (char)std::tolower((unsigned char)c);
    return id;
}

bool ParseDeviceId(std::string id, Kind& kind, int& cell, int& layer)
{
    for(char& c : id)
        c = (char)std::tolower((unsigned char)c);
    for(Kind k : {Kind::Light, Kind::Fan, Kind::Rumble})
        for(const Unit& u : kUnits)
            for(int l = -1; l < 3; ++l)
                if(id == DeviceId(k, u.name, l))
                {
                    kind = k;
                    cell = u.cell;
                    layer = l;
                    return true;
                }
    return false;
}

/* Same shape as Virtual amBX's (read from its memory): the engine names the
 * device from the text right after <device>; without it every device becomes
 * "<_auto_…". Values are space-padded as in that XML. */
std::string DeviceXml(Kind k, const char* unit, int layer = -1)
{
    const std::string id = DeviceId(k, unit, layer);
    std::string x = "<device>" + id + "<description> " + id + " </description><vendor> amBX </vendor><device_id> " + id +
                    " </device_id><device_command_version> 1.0.0 </device_command_version><fragment>amBXFrag";
    if(k == Kind::Light)
        x += "<capability> SetColour <type> amBX_rgb_light </type><effect> amBX_fade fade </effect>";
    else if(k == Kind::Fan)
        x += "<capability> SetFan <type> amBX_fan </type><effect> amBX_fade fade </effect>";
    else
        x += "<capability> PlayRumble <type> amBX_rumbler </type><effect> </effect>";
    x += "<quality> very_high </quality><location> ";
    x += unit;
    if(layer >= 0) /* Philips' USB driver nests the height inside the location */
        x += std::string(" <height> ") + kHeightName[layer] + " </height>";
    x += " </location></capability></fragment></device>";
    return x;
}

/* ---------- state ---------- */
std::mutex g_state_mu;
AmbxPlayer::Frame g_frame;
bool g_dirty = false;
std::atomic<int> g_cmds{0};

/* An "amBX_fade" play carries its time in the param text ("+00:00:00.30"):
   the unit moves from where it is now to the new value over that time. */
struct Fade
{
    float from[3]{};
    float to[3]{};
    DWORD start = 0;
    DWORD ms = 0;
    bool active = false;
};
Fade g_light_fade[AmbxPlayer::kLightCells]; /* per height x compass */
Fade g_fan_fade[9];

/* "+HH:MM:SS.ff" (or plain seconds) -> milliseconds; 0 when it is not a time. */
DWORD ParseDuration(const std::string& t)
{
    int h = 0, m = 0;
    double sec = 0;
    const char* c = t.c_str();
    while(*c == ' ' || *c == '+')
        ++c;
    if(std::sscanf(c, "%d:%d:%lf", &h, &m, &sec) == 3)
        return (DWORD)((h * 3600.0 + m * 60.0 + sec) * 1000.0);
    return 0;
}

void SetLight(int i, float r, float g, float b)
{
    g_frame.light[i] = {r, g, b};
    g_frame.light_set[i] = true;
    g_frame.light_rank[i] = AmbxPlayer::DirectLightRank();
}

/* Moves every running fade to time now; call under g_state_mu. */
void StepFades(DWORD now)
{
    for(int cell = 0; cell < AmbxPlayer::kLightCells; ++cell)
    {
        for(int fan = 0; fan < 2; ++fan)
        {
            if(fan && cell >= 9)
                continue;
            Fade& f = fan ? g_fan_fade[cell] : g_light_fade[cell];
            if(!f.active)
                continue;
            const DWORD el = now - f.start;
            const float k = (f.ms == 0 || el >= f.ms) ? 1.f : (float)el / (float)f.ms;
            float v[3];
            for(int c = 0; c < 3; ++c)
                v[c] = f.from[c] + (f.to[c] - f.from[c]) * k;
            if(fan)
            {
                g_frame.fan[cell] = v[0];
                g_frame.fan_set[cell] = true;
            }
            else
                SetLight(cell, v[0], v[1], v[2]);
            if(k >= 1.f)
                f.active = false;
            g_dirty = true;
        }
    }
}

float Pct(int v)
{
    return v <= 0 ? 0.f : v >= 100 ? 1.f : (float)v / 100.f;
}

void ApplyStop(Kind kind, int cell, int only_layer = -1)
{
    std::lock_guard<std::mutex> lk(g_state_mu);
    if(kind == Kind::Light)
    {
        for(int layer = 0; layer < AmbxPlayer::kHeightLayers; ++layer)
        {
            if(only_layer >= 0 && layer != only_layer)
                continue;
            const int i = AmbxPlayer::LightCell(layer, cell);
            g_light_fade[i].active = false;
            g_frame.light[i] = {};
            g_frame.light_set[i] = true;
        }
    }
    else if(kind == Kind::Fan)
    {
        g_fan_fade[cell].active = false;
        g_frame.fan[cell] = 0.f;
        g_frame.fan_set[cell] = true;
    }
    else
    {
        g_frame.rumble[cell] = {};
        g_frame.rumble_set[cell] = false;
    }
    g_dirty = true;
}

/* The value is in the asset text (seen live); param holds the fade time when the
   effect is amBX_fade. Older effect forms may carry the value in param instead. */
void ApplyPlay(Kind kind, int cell, const std::string& asset, const std::string& effect, const std::string& param,
               int only_layer = -1)
{
    const DWORD fade_ms = ParseDuration(param);
    const std::string* texts[] = {&asset, fade_ms ? &asset : &param, &effect};
    const DWORD now = GetTickCount();
    std::lock_guard<std::mutex> lk(g_state_mu);
    StepFades(now); /* so a new fade starts from what is on screen */
    if(kind == Kind::Light)
    {
        for(const std::string* t : texts)
        {
            int r = 0, g = 0, b = 0;
            const int n = std::sscanf(t->c_str(), "%d %d %d", &r, &g, &b);
            if(n <= 0)
                continue;
            if(n == 1)
                g = b = r;
            else if(n == 2)
                b = 0;
            for(int layer = 0; layer < AmbxPlayer::kHeightLayers; ++layer)
            {
                if(only_layer >= 0 && layer != only_layer)
                    continue;
                const int i = AmbxPlayer::LightCell(layer, cell);
                Fade& f = g_light_fade[i];
                const auto& cur = g_frame.light[i];
                f.from[0] = cur.r;
                f.from[1] = cur.g;
                f.from[2] = cur.b;
                f.to[0] = Pct(r);
                f.to[1] = Pct(g);
                f.to[2] = Pct(b);
                f.start = now;
                f.ms = fade_ms;
                f.active = true;
            }
            StepFades(now);
            return;
        }
    }
    else if(kind == Kind::Fan)
    {
        for(const std::string* t : texts)
        {
            int v = 0;
            if(std::sscanf(t->c_str(), "%d", &v) != 1)
                continue;
            Fade& f = g_fan_fade[cell];
            f.from[0] = g_frame.fan[cell];
            f.to[0] = Pct(v);
            f.start = now;
            f.ms = fade_ms;
            f.active = true;
            StepFades(now);
            return;
        }
    }
    else
    {
        for(const std::string* t : texts)
        {
            char type[64]{};
            int intensity = 0, duration = 0;
            double speed = 1.0;
            if(std::sscanf(t->c_str(), "%63s %d %lf %d", type, &intensity, &speed, &duration) < 2)
                continue;
            g_frame.rumble[cell].waveform = type;
            g_frame.rumble[cell].intensity = Pct(intensity);
            g_frame.rumble[cell].speed = (float)speed;
            g_frame.rumble_set[cell] = intensity > 0;
            g_dirty = true;
            return;
        }
    }
}

std::uint16_t U16(const unsigned char* p)
{
    return (std::uint16_t)(p[0] | (p[1] << 8));
}

std::string Hex(const unsigned char* p, std::uint32_t n)
{
    std::string s;
    char b[4];
    for(std::uint32_t i = 0; i < n && i < 96; ++i)
    {
        std::snprintf(b, sizeof(b), "%02X", p[i]);
        s += b;
    }
    return s;
}

void HandleCommand(const unsigned char* buf, std::uint32_t len)
{
    int code = 0xFFFF;
    std::string id, asset, effect, param;
    const unsigned char* p = buf;
    const unsigned char* end = buf + len;
    while(p + 4 <= end)
    {
        const std::uint16_t type = U16(p);
        const std::uint16_t size = U16(p + 2);
        const unsigned char* pl = p + 4;
        if(pl + size > end)
            break;
        auto text_at = [&](std::uint32_t off, std::string& out) {
            if(off + 2 > size)
                return std::uint32_t(0);
            const std::uint16_t n = U16(pl + off);
            if(off + 2u + n > size)
                return std::uint32_t(0);
            out.assign((const char*)pl + off + 2, n);
            return std::uint32_t(off + 2u + n);
        };
        if(type == 0 && size >= 2)
            code = U16(pl);
        else if(type == 1)
            text_at(0, id);
        else if(type == 3)
            text_at(0xA, asset);
        else if(type == 4)
        {
            std::uint32_t at = text_at(0xA, effect);
            int count = size >= 0xA ? U16(pl + 8) : 0;
            while(at && count-- > 0)
            {
                std::string part;
                at = text_at(at, part);
                param += part;
            }
        }
        if(g_verbose)
            Log("  rec type=0x%X size=%u %s", type, size, Hex(pl, size).c_str());
        p = pl + size;
    }
    while(!id.empty() && id.back() == 0)
        id.pop_back();

    const int n = ++g_cmds;
    if(g_verbose || n <= 200 || (n % 500) == 0)
        Log("cmd #%d code=%d dev=%s asset='%s' effect='%s' param='%s'", n, code, id.c_str(), asset.c_str(),
            effect.c_str(), param.c_str());

    Kind kind;
    int cell, layer;
    if(!ParseDeviceId(id, kind, cell, layer))
    {
        if(code == 0) /* broadcast stop */
            for(const Unit& u : kUnits)
                for(Kind k : {Kind::Light, Kind::Fan, Kind::Rumble})
                    ApplyStop(k, u.cell);
        return;
    }
    if(code == 0)
        ApplyStop(kind, cell, layer);
    else if(code == 1)
        ApplyPlay(kind, cell, asset, effect, param, layer);
}

/* ---------- amBX links ---------- */
DWORD g_main_thread = 0;
void* g_driver = nullptr;
void* g_client = nullptr;
void* g_app = nullptr;
void* g_conn = nullptr;
std::string g_kinds = "lfr";

constexpr UINT kMsgSlot = WM_APP + 1;
constexpr UINT kMsgLost = WM_APP + 2;
constexpr UINT kMsgConn = WM_APP + 3;

void ReadCommand(void* owner, void* in)
{
    unsigned char buf[1025]{};
    std::uint32_t len = 0;
    std::uint32_t r = 0xFFFFFFFF;
    if(owner)
        r = Slot(owner, 5)(owner, in, buf, 1024u, &len, 1000u);
    if(in)
        Slot(in, 0)(in);
    if(r != kOk)
    {
        Log("read failed r=0x%X", r);
        return;
    }
    HandleCommand(buf, len > 1024 ? 1024 : len);
}

void __cdecl OnDriverEvent(std::uint32_t v, void*)
{
    Log("driver.event v=0x%08X", v);
    PostThreadMessageA(g_main_thread, kMsgSlot, (WPARAM)(v & 0xFFFF), 0);
}
void __cdecl OnClientData(void* in, void*)
{
    ReadCommand(g_client, in);
}
void __cdecl OnClientLost(std::uint32_t v, void*)
{
    Log("client.lost v=0x%08X", v);
    PostThreadMessageA(g_main_thread, kMsgLost, 0, 0);
}
void __cdecl OnAppEvent(void* conn, void*)
{
    Log("app.event conn=%p", conn);
    PostThreadMessageA(g_main_thread, kMsgConn, 0, (LPARAM)conn);
}
void __cdecl OnConnData(void* in, void*)
{
    ReadCommand(g_conn, in);
}
void __cdecl OnConnLost(std::uint32_t v, void*)
{
    Log("conn.lost v=0x%08X", v);
}

bool RegisterDevices()
{
    void* stream = nullptr;
    std::uint32_t r = Slot(g_client, 3)(g_client, &stream);
    if(r != kOk || !stream)
    {
        Log("OpenScriptStream failed r=0x%X", r);
        return false;
    }
    std::string xml = "<amBX><version> 1.0.0 </version>";
    for(const Unit& u : kUnits)
    {
        if(g_kinds.find('l') != std::string::npos)
        {
            if(g_heights)
                for(int layer = 0; layer < AmbxPlayer::kHeightLayers; ++layer)
                    xml += DeviceXml(Kind::Light, u.name, layer);
            else
                xml += DeviceXml(Kind::Light, u.name);
        }
        if(g_kinds.find('f') != std::string::npos)
            xml += DeviceXml(Kind::Fan, u.name);
        if(g_kinds.find('r') != std::string::npos)
            xml += DeviceXml(Kind::Rumble, u.name);
    }
    xml += "</amBX>";
    std::uint32_t written = 0;
    r = Slot(g_client, 4)(g_client, stream, xml.c_str(), (std::uint32_t)xml.size(), &written, 30000u);
    const std::uint32_t r2 = Slot(stream, 1)(stream, 30000u);
    Slot(stream, 0)(stream);
    Log("registered %u bytes: write r=0x%X commit r=0x%X", (unsigned)xml.size(), r, r2);
    return r == kOk && r2 == kOk;
}

void OnSlot(std::uint32_t id)
{
    if(g_client)
        return;
    const std::uint32_t r = Slot(g_driver, 3)(g_driver, id, &g_client, 10000u);
    Log("driver[3] slot=%u r=0x%X client=%p", id, r, g_client);
    if(r != kOk || !g_client)
    {
        g_client = nullptr;
        return;
    }
    RegisterDevices();
    Slot(g_client, 2)(g_client, &OnClientData, nullptr);
    void* sub = ((Table)g_client)[1];
    Slot(sub, 0)(sub, &OnClientLost, nullptr);
}

void OnConn(void* conn)
{
    g_conn = conn;
    const std::uint32_t r = Slot(g_conn, 3)(g_conn, 0u, 0u, 10000u);
    Log("conn[3] r=0x%X", r);
    Slot(g_conn, 1)(g_conn, &OnConnData, nullptr);
    void* sub = ((Table)g_conn)[2];
    Slot(sub, 0)(sub, &OnConnLost, nullptr);
}

BOOL WINAPI OnCtrl(DWORD)
{
    PostThreadMessageA(g_main_thread, WM_QUIT, 0, 0);
    return TRUE;
}
} // namespace

int main(int argc, char** argv)
{
    int seconds = 0; /* 0 = run until Ctrl+C */
    bool openrgb = true;
    int steps = 9; /* debug: stop setup after N steps (0 = link only, 1 = + driver) */
    const char* name = "OpenRGB amBX Device";
    const char* ver = "v1.0.0";
    for(int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        if(a == "--seconds" && i + 1 < argc)
            seconds = std::atoi(argv[++i]);
        else if(a == "--log" && i + 1 < argc)
            g_log = std::fopen(argv[++i], "w");
        else if(a == "--no-openrgb")
            openrgb = false;
        else if(a == "--kinds" && i + 1 < argc)
            g_kinds = argv[++i];
        else if(a == "--name" && i + 1 < argc)
            name = argv[++i];
        else if(a == "--steps" && i + 1 < argc)
            steps = std::atoi(argv[++i]);
        else if(a == "--verbose")
            g_verbose = true;
        else if(a == "--heights")
            g_heights = true;
        else
        {
            std::printf("usage: ambx_device_client [--seconds N] [--log file] [--no-openrgb] [--kinds lfr] "
                        "[--name text] [--verbose] [--heights]\n");
            return 2;
        }
    }
    g_main_thread = GetCurrentThreadId();
    SetConsoleCtrlHandler(&OnCtrl, TRUE);
    MSG m;
    PeekMessageA(&m, nullptr, 0, 0, PM_NOREMOVE);

    /* Apartment-threaded COM, created like Virtual amBX does; this thread pumps messages. */
    HRESULT hr = CoInitialize(nullptr);
    void* com = nullptr;
    if(SUCCEEDED(hr))
        hr = CoCreateInstance(kClsid, nullptr, CLSCTX_INPROC_SERVER, kIid, &com);
    if(FAILED(hr) || !com)
    {
        Log("Philips amBX not installed or not registered (hr=0x%08lX)", hr);
        return 1;
    }
    using Ep = HRESULT(STDMETHODCALLTYPE*)(void*, ULONG, ULONG*, void*, void*);
    EntryOut out{};
    ULONG actual = 0;
    hr = ((Ep)(*(void***)com)[7])(com, 0x01010100, &actual, nullptr, &out);
    Log("amBX engine link hr=0x%08lX version=0x%08lX status=0x%X", hr, actual, out.status);
    if(FAILED(hr) || out.status != kOk || !out.core)
        return 1;

    std::uint32_t r = kOk;
    if(steps >= 1)
    {
        r = Slot(out.core, 7)(out.core, &g_driver, name, ver, 2000u);
        Log("device driver r=0x%X", r);
        if(r != kOk || !g_driver)
            return 1;
        Slot(g_driver, 2)(g_driver, &OnDriverEvent, nullptr);
    }
    if(steps >= 2)
        r = Slot(out.core, 11)(out.core, &g_app, name, ver, 2000u);
    if(r == kOk && g_app)
    {
        Slot(g_app, 2)(g_app, &OnAppEvent, nullptr);
        r = Slot(g_app, 3)(g_app, 2000u);
    }
    Log("engine app link r=0x%X; waiting for the engine%s", r, openrgb ? " (output: OpenRGB SDK)" : "");
    /* Virtual amBX opens slot 0 straight away; the engine connects once the
     * device client exists. Later driver events (re)open a slot. */
    if(steps >= 3)
        OnSlot(0);

    const DWORD end = GetTickCount() + (DWORD)seconds * 1000u;
    DWORD last_emit = 0;
    bool running = true;
    while(running && (seconds <= 0 || (int)(end - GetTickCount()) > 0))
    {
        while(PeekMessageA(&m, nullptr, 0, 0, PM_REMOVE))
        {
            if(m.message == WM_QUIT)
                running = false;
            else if(m.message == kMsgSlot)
                OnSlot((std::uint32_t)m.wParam);
            else if(m.message == kMsgConn)
                OnConn((void*)m.lParam);
            else if(m.message == kMsgLost)
                g_client = nullptr;
            else
            {
                TranslateMessage(&m);
                DispatchMessageA(&m);
            }
        }
        const DWORD now = GetTickCount();
        if(openrgb && now - last_emit >= 16)
        {
            AmbxPlayer::Frame f;
            bool send = false;
            {
                std::lock_guard<std::mutex> lk(g_state_mu);
                StepFades(now);
                send = g_dirty || now - last_emit >= 1000;
                g_dirty = false;
                f = g_frame;
            }
            if(send)
            {
                AmbxCube::EmitPlayerFrame(f);
                last_emit = now;
            }
        }
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 8, QS_ALLINPUT);
    }
    Log("stopping, %d commands%s", g_cmds.load(), openrgb ? (GwSdk::IsConnected() ? ", OpenRGB connected" : ", OpenRGB not connected") : "");
    if(openrgb)
    {
        GwUdp::ClearDevices();
        GwSdk::EndSession(kSource);
    }
    if(out.teardown)
        ((void(__cdecl*)())out.teardown)();
    CoUninitialize();
    if(g_log)
        std::fclose(g_log);
    return 0;
}
