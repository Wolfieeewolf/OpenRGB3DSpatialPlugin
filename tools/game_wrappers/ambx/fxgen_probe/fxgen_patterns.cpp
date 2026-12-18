/*
 * fxgen_patterns - a plain Direct3D 9 window that shows a timed sequence of
 * test patterns, so Philips' Gaming FXGen (which hooks D3D apps) can be fed
 * known pictures while ambx_device_client logs what FXGen sends each light.
 * Every step's first frame on screen is written to a CSV with local time
 * (same clock format as ambx_device_client) and FILETIME, so the two logs
 * line up afterwards.
 *
 *   fxgen_patterns [--log patterns.csv] [--script file] [--dump file]
 *                  [--hold ms] [--gap ms] [--delay ms] [--monitor n]
 *                  [--window WxH] [--only name-prefix] [--loop]
 *
 *   --script  read steps from a text file instead of the built-in sequence
 *   --dump    write the built-in sequence as a script file and exit
 *   --hold    default time each built-in step is shown (3000 ms)
 *   --gap     black shown between steps (1500 ms, 0 = none)
 *   --delay   black shown before the first step (10000 ms), time to set up
 *   --monitor which monitor to cover (0 = primary, default)
 *   --window  a normal window of that size instead of covering the monitor
 *   --only    run only steps whose name starts with this
 *   --loop    start again after the last step
 *   --hook-wait  ms to wait, with the window open, before loading d3d9.dll
 *             (3000). FXGen gets into new windows a moment after they
 *             appear and only hooks d3d9 if it loads after that.
 *   Esc quits.
 *
 * Script format, one command per line, '#' starts a comment:
 *   step <ms> <name>                   start a new step
 *   bg <r> <g> <b>                     background colour (default black)
 *   rect <x0> <y0> <x1> <y1> <r> <g> <b>
 *   grad <x0> <y0> <x1> <y1> <r> <g> <b> <r> <g> <b> h|v
 *   flash <period-ms> <r> <g> <b>      background swaps to this colour for
 *                                      half of each period
 * Coordinates are fractions of the screen (0..1), colours 0..255.
 */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d9.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <fstream>
#include <sstream>

namespace
{

struct Quad
{
    float x0, y0, x1, y1;
    D3DCOLOR c[4];   /* top-left, top-right, bottom-right, bottom-left */
};

struct Step
{
    std::string name;
    int ms = 3000;
    D3DCOLOR bg = D3DCOLOR_XRGB(0, 0, 0);
    std::vector<Quad> quads;
    int flash_ms = 0;
    D3DCOLOR flash_bg = D3DCOLOR_XRGB(0, 0, 0);
};

D3DCOLOR Rgb(int r, int g, int b) { return D3DCOLOR_XRGB(r & 255, g & 255, b & 255); }

Quad Rect(float x0, float y0, float x1, float y1, D3DCOLOR c)
{
    return Quad{x0, y0, x1, y1, {c, c, c, c}};
}

Step Solid(const std::string& name, int ms, int r, int g, int b)
{
    Step s;
    s.name = name;
    s.ms = ms;
    s.bg = Rgb(r, g, b);
    return s;
}

Step Box(const std::string& name, int ms, float x0, float y0, float x1, float y1, int r, int g, int b)
{
    Step s;
    s.name = name;
    s.ms = ms;
    s.quads.push_back(Rect(x0, y0, x1, y1, Rgb(r, g, b)));
    return s;
}

std::vector<Step> BuiltIn(int hold)
{
    std::vector<Step> v;
    /* plain colours */
    struct { const char* n; int r, g, b; } solids[] = {
        {"white", 255, 255, 255}, {"red", 255, 0, 0}, {"green", 0, 255, 0}, {"blue", 0, 0, 255},
        {"yellow", 255, 255, 0}, {"cyan", 0, 255, 255}, {"magenta", 255, 0, 255},
        {"orange", 255, 128, 0}, {"purple", 128, 0, 255}, {"black", 0, 0, 0}};
    for(const auto& s : solids)
        v.push_back(Solid(std::string("solid_") + s.n, hold, s.r, s.g, s.b));

    /* brightness curve */
    for(int lv : {4, 8, 16, 32, 48, 64, 96, 128, 160, 192, 224, 255})
        v.push_back(Solid("grey_" + std::to_string(lv), hold, lv, lv, lv));
    for(int lv : {32, 64, 128, 192})
        v.push_back(Solid("red_" + std::to_string(lv), hold, lv, 0, 0));
    for(int lv : {32, 64, 128, 192})
        v.push_back(Solid("blue_" + std::to_string(lv), hold, 0, 0, lv));

    /* saturation: red mixed toward white, and toward grey */
    for(int w : {64, 128, 192})
        v.push_back(Solid("pink_" + std::to_string(w), hold, 255, w, w));
    /* red toward grey at the same brightness */
    v.push_back(Solid("dullred_192_64", hold, 192, 64, 64));
    v.push_back(Solid("dullred_160_96", hold, 160, 96, 96));

    /* where on screen each light looks: 3x3, then 5x5 */
    const char* g3[] = {"nw", "n", "ne", "w", "c", "e", "sw", "s", "se"};
    for(int i = 0; i < 9; i++)
    {
        float x = (i % 3) / 3.0f, y = (i / 3) / 3.0f;
        v.push_back(Box(std::string("grid3_") + g3[i], hold, x, y, x + 1 / 3.0f, y + 1 / 3.0f, 255, 255, 255));
    }
    for(int i = 0; i < 25; i++)
    {
        float x = (i % 5) / 5.0f, y = (i / 5) / 5.0f;
        char n[32];
        std::snprintf(n, sizeof n, "grid5_r%dc%d", i / 5, i % 5);
        v.push_back(Box(n, hold, x, y, x + 0.2f, y + 0.2f, 255, 255, 255));
    }
    /* same 3x3 in red, to see whether a cell's colour or only its brightness travels */
    for(int i = 0; i < 9; i++)
    {
        float x = (i % 3) / 3.0f, y = (i / 3) / 3.0f;
        v.push_back(Box(std::string("grid3red_") + g3[i], hold, x, y, x + 1 / 3.0f, y + 1 / 3.0f, 255, 0, 0));
    }

    /* edges and centre */
    v.push_back(Box("edge_top10", hold, 0, 0, 1, 0.1f, 255, 255, 255));
    v.push_back(Box("edge_bottom10", hold, 0, 0.9f, 1, 1, 255, 255, 255));
    v.push_back(Box("edge_left10", hold, 0, 0, 0.1f, 1, 255, 255, 255));
    v.push_back(Box("edge_right10", hold, 0.9f, 0, 1, 1, 255, 255, 255));
    v.push_back(Box("centre50", hold, 0.25f, 0.25f, 0.75f, 0.75f, 255, 255, 255));
    v.push_back(Box("border_only", hold, 0, 0, 1, 1, 255, 255, 255));
    v.back().quads.push_back(Rect(0.1f, 0.1f, 0.9f, 0.9f, Rgb(0, 0, 0)));

    /* halves and quadrants */
    {
        Step s; s.name = "half_lr_red_blue"; s.ms = hold;
        s.quads.push_back(Rect(0, 0, 0.5f, 1, Rgb(255, 0, 0)));
        s.quads.push_back(Rect(0.5f, 0, 1, 1, Rgb(0, 0, 255)));
        v.push_back(s);
    }
    {
        Step s; s.name = "half_tb_red_blue"; s.ms = hold;
        s.quads.push_back(Rect(0, 0, 1, 0.5f, Rgb(255, 0, 0)));
        s.quads.push_back(Rect(0, 0.5f, 1, 1, Rgb(0, 0, 255)));
        v.push_back(s);
    }
    {
        Step s; s.name = "quad_rgby"; s.ms = hold;
        s.quads.push_back(Rect(0, 0, 0.5f, 0.5f, Rgb(255, 0, 0)));
        s.quads.push_back(Rect(0.5f, 0, 1, 0.5f, Rgb(0, 255, 0)));
        s.quads.push_back(Rect(0, 0.5f, 0.5f, 1, Rgb(0, 0, 255)));
        s.quads.push_back(Rect(0.5f, 0.5f, 1, 1, Rgb(255, 255, 0)));
        v.push_back(s);
    }

    /* mean or peak: same average brightness, different spread */
    v.push_back(Box("dot_2pct", hold, 0.49f, 0.49f, 0.51f, 0.51f, 255, 255, 255));
    v.push_back(Box("dot_10pct", hold, 0.45f, 0.45f, 0.55f, 0.55f, 255, 255, 255));
    v.push_back(Box("half_white", hold, 0, 0, 0.5f, 1, 255, 255, 255));
    v.push_back(Solid("full_grey128", hold, 128, 128, 128));
    {
        Step s; s.name = "checker_bw"; s.ms = hold;
        for(int y = 0; y < 8; y++)
            for(int x = 0; x < 8; x++)
                if((x + y) & 1)
                    s.quads.push_back(Rect(x / 8.0f, y / 8.0f, (x + 1) / 8.0f, (y + 1) / 8.0f, Rgb(255, 255, 255)));
        v.push_back(s);
    }
    {
        Step s; s.name = "red_on_grey"; s.ms = hold; s.bg = Rgb(128, 128, 128);
        s.quads.push_back(Rect(0.4f, 0.4f, 0.6f, 0.6f, Rgb(255, 0, 0)));
        v.push_back(s);
    }

    /* gradients */
    {
        Step s; s.name = "grad_h_black_white"; s.ms = hold;
        s.quads.push_back(Quad{0, 0, 1, 1, {Rgb(0, 0, 0), Rgb(255, 255, 255), Rgb(255, 255, 255), Rgb(0, 0, 0)}});
        v.push_back(s);
    }
    {
        Step s; s.name = "grad_v_black_white"; s.ms = hold;
        s.quads.push_back(Quad{0, 0, 1, 1, {Rgb(0, 0, 0), Rgb(0, 0, 0), Rgb(255, 255, 255), Rgb(255, 255, 255)}});
        v.push_back(s);
    }
    {
        Step s; s.name = "grad_h_red_blue"; s.ms = hold;
        s.quads.push_back(Quad{0, 0, 1, 1, {Rgb(255, 0, 0), Rgb(0, 0, 255), Rgb(0, 0, 255), Rgb(255, 0, 0)}});
        v.push_back(s);
    }

    /* timing: long steps for the fade shape, then flashing */
    v.push_back(Solid("step_black_long", 6000, 0, 0, 0));
    v.push_back(Solid("step_white_long", 8000, 255, 255, 255));
    v.push_back(Solid("step_red_long", 8000, 255, 0, 0));
    v.push_back(Solid("step_blue_long", 8000, 0, 0, 255));
    for(int hz : {1, 2, 5, 10, 20})
    {
        Step s = Solid("flash_white_" + std::to_string(hz) + "hz", 6000, 0, 0, 0);
        s.flash_ms = 1000 / hz;
        s.flash_bg = Rgb(255, 255, 255);
        v.push_back(s);
    }
    {
        Step s = Solid("flash_red_blue_2hz", 6000, 255, 0, 0);
        s.flash_ms = 500;
        s.flash_bg = Rgb(0, 0, 255);
        v.push_back(s);
    }
    return v;
}

int C8(D3DCOLOR c, int shift) { return (int)((c >> shift) & 255); }

std::string ColourText(D3DCOLOR c)
{
    return std::to_string(C8(c, 16)) + " " + std::to_string(C8(c, 8)) + " " + std::to_string(C8(c, 0));
}

void Dump(const std::vector<Step>& steps, const char* path)
{
    std::ofstream f(path);
    f << "# fxgen_patterns script (coordinates 0..1, colours 0..255)\n";
    for(const auto& s : steps)
    {
        f << "\nstep " << s.ms << " " << s.name << "\n";
        if(s.bg != Rgb(0, 0, 0))
            f << "bg " << ColourText(s.bg) << "\n";
        if(s.flash_ms)
            f << "flash " << s.flash_ms << " " << ColourText(s.flash_bg) << "\n";
        for(const auto& q : s.quads)
        {
            if(q.c[0] == q.c[1] && q.c[1] == q.c[2] && q.c[2] == q.c[3])
                f << "rect " << q.x0 << " " << q.y0 << " " << q.x1 << " " << q.y1 << " " << ColourText(q.c[0]) << "\n";
            else if(q.c[0] == q.c[3])
                f << "grad " << q.x0 << " " << q.y0 << " " << q.x1 << " " << q.y1 << " " << ColourText(q.c[0]) << " " << ColourText(q.c[1]) << " h\n";
            else
                f << "grad " << q.x0 << " " << q.y0 << " " << q.x1 << " " << q.y1 << " " << ColourText(q.c[0]) << " " << ColourText(q.c[3]) << " v\n";
        }
    }
}

bool Load(const char* path, std::vector<Step>& out)
{
    std::ifstream f(path);
    if(!f)
        return false;
    std::string line;
    int ln = 0;
    while(std::getline(f, line))
    {
        ln++;
        size_t hash = line.find('#');
        if(hash != std::string::npos)
            line.resize(hash);
        std::istringstream is(line);
        std::string cmd;
        if(!(is >> cmd))
            continue;
        if(cmd == "step")
        {
            Step s;
            is >> s.ms >> s.name;
            out.push_back(s);
            continue;
        }
        if(out.empty())
        {
            std::fprintf(stderr, "%s:%d: '%s' before any step\n", path, ln, cmd.c_str());
            return false;
        }
        Step& s = out.back();
        int r = 0, g = 0, b = 0, r2 = 0, g2 = 0, b2 = 0;
        float x0, y0, x1, y1;
        if(cmd == "bg" && (is >> r >> g >> b))
            s.bg = Rgb(r, g, b);
        else if(cmd == "flash" && (is >> s.flash_ms >> r >> g >> b))
            s.flash_bg = Rgb(r, g, b);
        else if(cmd == "rect" && (is >> x0 >> y0 >> x1 >> y1 >> r >> g >> b))
            s.quads.push_back(Rect(x0, y0, x1, y1, Rgb(r, g, b)));
        else if(cmd == "grad" && (is >> x0 >> y0 >> x1 >> y1 >> r >> g >> b >> r2 >> g2 >> b2))
        {
            std::string dir;
            is >> dir;
            D3DCOLOR a = Rgb(r, g, b), z = Rgb(r2, g2, b2);
            if(dir == "v")
                s.quads.push_back(Quad{x0, y0, x1, y1, {a, a, z, z}});
            else
                s.quads.push_back(Quad{x0, y0, x1, y1, {a, z, z, a}});
        }
        else
        {
            std::fprintf(stderr, "%s:%d: cannot read '%s'\n", path, ln, line.c_str());
            return false;
        }
    }
    return !out.empty();
}

struct Vtx
{
    float x, y, z, rhw;
    D3DCOLOR c;
};

bool g_quit = false;

LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if(m == WM_KEYDOWN && w == VK_ESCAPE)
    {
        g_quit = true;
        return 0;
    }
    if(m == WM_CLOSE || m == WM_DESTROY)
    {
        g_quit = true;
        if(m == WM_DESTROY)
            PostQuitMessage(0);
        return m == WM_CLOSE ? DefWindowProcW(h, m, w, l) : 0;
    }
    if(m == WM_SETCURSOR && LOWORD(l) == HTCLIENT)
    {
        SetCursor(nullptr);
        return TRUE;
    }
    return DefWindowProcW(h, m, w, l);
}

struct MonitorPick
{
    int want, seen;
    RECT rc;
    bool found;
};

BOOL CALLBACK MonEnum(HMONITOR mon, HDC, LPRECT, LPARAM p)
{
    MonitorPick* mp = (MonitorPick*)p;
    MONITORINFO mi{sizeof mi};
    GetMonitorInfoW(mon, &mi);
    bool primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
    /* index 0 is the primary; the others follow in enumeration order */
    int idx = primary ? 0 : ++mp->seen;
    if(idx == mp->want)
    {
        mp->rc = mi.rcMonitor;
        mp->found = true;
    }
    return TRUE;
}

void LocalStamp(char* buf, size_t n, unsigned long long& ft_out)
{
    FILETIME ft, lft;
    GetSystemTimePreciseAsFileTime(&ft);
    ft_out = ((unsigned long long)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    FileTimeToLocalFileTime(&ft, &lft);
    SYSTEMTIME st;
    FileTimeToSystemTime(&lft, &st);
    std::snprintf(buf, n, "%04u-%02u-%02u,%02u:%02u:%02u.%03u", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute,
                  st.wSecond, st.wMilliseconds);
}

} // namespace

int main(int argc, char** argv)
{
    const char* log_path = "fxgen_patterns.csv";
    const char* script = nullptr;
    const char* dump = nullptr;
    const char* only = nullptr;
    int hold = 3000, gap = 1500, delay = 10000, monitor = 0, win_w = 0, win_h = 0, hook_wait = 3000;
    bool loop = false;
    for(int i = 1; i < argc; i++)
    {
        auto next = [&](void) -> const char* { return i + 1 < argc ? argv[++i] : ""; };
        if(!std::strcmp(argv[i], "--log")) log_path = next();
        else if(!std::strcmp(argv[i], "--script")) script = next();
        else if(!std::strcmp(argv[i], "--dump")) dump = next();
        else if(!std::strcmp(argv[i], "--only")) only = next();
        else if(!std::strcmp(argv[i], "--hold")) hold = std::atoi(next());
        else if(!std::strcmp(argv[i], "--gap")) gap = std::atoi(next());
        else if(!std::strcmp(argv[i], "--delay")) delay = std::atoi(next());
        else if(!std::strcmp(argv[i], "--monitor")) monitor = std::atoi(next());
        else if(!std::strcmp(argv[i], "--window")) std::sscanf(next(), "%dx%d", &win_w, &win_h);
        else if(!std::strcmp(argv[i], "--loop")) loop = true;
        else if(!std::strcmp(argv[i], "--hook-wait")) hook_wait = std::atoi(next());
        else
        {
            std::fprintf(stderr, "unknown option %s (see the top of fxgen_patterns.cpp)\n", argv[i]);
            return 2;
        }
    }

    std::vector<Step> steps;
    if(script)
    {
        if(!Load(script, steps))
        {
            std::fprintf(stderr, "cannot load script %s\n", script);
            return 1;
        }
    }
    else
        steps = BuiltIn(hold);

    if(dump)
    {
        Dump(steps, dump);
        std::printf("wrote %zu steps to %s\n", steps.size(), dump);
        return 0;
    }
    if(only)
    {
        std::vector<Step> keep;
        for(const auto& s : steps)
            if(s.name.compare(0, std::strlen(only), only) == 0)
                keep.push_back(s);
        steps.swap(keep);
        if(steps.empty())
        {
            std::fprintf(stderr, "no step starts with %s\n", only);
            return 1;
        }
    }
    long long total = delay;
    for(const auto& s : steps)
        total += s.ms + gap;
    std::printf("%zu steps, about %lld s\n", steps.size(), total / 1000);

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    WNDCLASSW wc{};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"fxgen_patterns";
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    RegisterClassW(&wc);

    HWND hwnd;
    int w, h;
    if(win_w > 0 && win_h > 0)
    {
        RECT r{0, 0, win_w, win_h};
        AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
        hwnd = CreateWindowW(wc.lpszClassName, L"amBX FXGen test patterns", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                             CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, nullptr, nullptr,
                             wc.hInstance, nullptr);
        w = win_w;
        h = win_h;
    }
    else
    {
        MonitorPick mp{monitor, 0, {}, false};
        EnumDisplayMonitors(nullptr, nullptr, MonEnum, (LPARAM)&mp);
        if(!mp.found)
        {
            std::fprintf(stderr, "no monitor %d\n", monitor);
            return 1;
        }
        w = mp.rc.right - mp.rc.left;
        h = mp.rc.bottom - mp.rc.top;
        hwnd = CreateWindowExW(WS_EX_TOPMOST, wc.lpszClassName, L"amBX FXGen test patterns", WS_POPUP | WS_VISIBLE,
                               mp.rc.left, mp.rc.top, w, h, nullptr, nullptr, wc.hInstance, nullptr);
    }
    if(!hwnd)
    {
        std::fprintf(stderr, "CreateWindow failed (%lu)\n", GetLastError());
        return 1;
    }

    /* let FXGen get into the process before d3d9 is loaded */
    {
        DWORD until = GetTickCount() + (DWORD)(hook_wait > 0 ? hook_wait : 0);
        MSG m;
        while(!g_quit && (int)(until - GetTickCount()) > 0)
        {
            while(PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE))
            {
                TranslateMessage(&m);
                DispatchMessageW(&m);
            }
            Sleep(10);
        }
    }
    HMODULE d3d9dll = LoadLibraryW(L"d3d9.dll");
    typedef IDirect3D9*(WINAPI * Create9Fn)(UINT);
    Create9Fn create9 = d3d9dll ? (Create9Fn)GetProcAddress(d3d9dll, "Direct3DCreate9") : nullptr;
    IDirect3D9* d3d = create9 ? create9(D3D_SDK_VERSION) : nullptr;
    if(!d3d)
    {
        std::fprintf(stderr, "Direct3DCreate9 failed\n");
        return 1;
    }
    D3DPRESENT_PARAMETERS pp{};
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.BackBufferWidth = w;
    pp.BackBufferHeight = h;
    pp.hDeviceWindow = hwnd;
    pp.PresentationInterval = D3DPRESENT_INTERVAL_ONE;
    IDirect3DDevice9* dev = nullptr;
    HRESULT hr = d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &dev);
    if(FAILED(hr))
        hr = d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, D3DCREATE_SOFTWARE_VERTEXPROCESSING, &pp, &dev);
    if(FAILED(hr))
    {
        std::fprintf(stderr, "CreateDevice failed 0x%08lx\n", (unsigned long)hr);
        return 1;
    }
    dev->SetRenderState(D3DRS_LIGHTING, FALSE);
    dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    dev->SetRenderState(D3DRS_ZENABLE, FALSE);
    dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);

    FILE* log = std::fopen(log_path, "w");
    if(!log)
    {
        std::fprintf(stderr, "cannot write %s\n", log_path);
        return 1;
    }
    std::fprintf(log, "date,local_time,filetime,index,name,ms\n");

    /* the timeline: delay, then each step followed by a gap */
    struct Slot
    {
        const Step* step;   /* null = black (delay or gap) */
        std::string name;
        int ms;
    };
    std::vector<Slot> slots;
    slots.push_back({nullptr, "delay", delay});
    for(const auto& s : steps)
    {
        slots.push_back({&s, s.name, s.ms});
        if(gap > 0)
            slots.push_back({nullptr, "gap", gap});
    }

    LARGE_INTEGER freq, t0, now;
    QueryPerformanceFrequency(&freq);
    size_t cur = 0;
    bool logged = false;
    QueryPerformanceCounter(&t0);
    std::vector<Vtx> vb;
    MSG msg;
    while(!g_quit)
    {
        while(PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if(g_quit)
            break;

        QueryPerformanceCounter(&now);
        double el = (now.QuadPart - t0.QuadPart) * 1000.0 / freq.QuadPart;
        if(el >= slots[cur].ms)
        {
            cur++;
            if(cur >= slots.size())
            {
                if(!loop)
                    break;
                cur = 1;
            }
            t0 = now;
            el = 0;
            logged = false;
        }
        const Slot& sl = slots[cur];
        D3DCOLOR bg = Rgb(0, 0, 0);
        if(sl.step)
        {
            bg = sl.step->bg;
            if(sl.step->flash_ms > 0 && ((long long)el % sl.step->flash_ms) >= sl.step->flash_ms / 2)
                bg = sl.step->flash_bg;
        }

        dev->Clear(0, nullptr, D3DCLEAR_TARGET, bg, 1.0f, 0);
        if(sl.step && !sl.step->quads.empty() && SUCCEEDED(dev->BeginScene()))
        {
            vb.clear();
            for(const auto& q : sl.step->quads)
            {
                float X0 = q.x0 * w - 0.5f, Y0 = q.y0 * h - 0.5f, X1 = q.x1 * w - 0.5f, Y1 = q.y1 * h - 0.5f;
                Vtx a{X0, Y0, 0, 1, q.c[0]}, b{X1, Y0, 0, 1, q.c[1]}, c{X1, Y1, 0, 1, q.c[2]}, d{X0, Y1, 0, 1, q.c[3]};
                vb.insert(vb.end(), {a, b, c, a, c, d});
            }
            dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, (UINT)(vb.size() / 3), vb.data(), sizeof(Vtx));
            dev->EndScene();
        }
        hr = dev->Present(nullptr, nullptr, nullptr, nullptr);
        if(hr == D3DERR_DEVICELOST)
        {
            Sleep(50);
            if(dev->TestCooperativeLevel() == D3DERR_DEVICENOTRESET)
                dev->Reset(&pp);
            continue;
        }
        if(!logged)
        {
            char stamp[64];
            unsigned long long ft;
            LocalStamp(stamp, sizeof stamp, ft);
            std::fprintf(log, "%s,%llu,%zu,%s,%d\n", stamp, ft, cur, sl.name.c_str(), sl.ms);
            std::fflush(log);
            if(sl.step)
                std::printf("%s  %s\n", stamp + 11, sl.name.c_str());
            logged = true;
        }
    }

    char stamp[64];
    unsigned long long ft;
    LocalStamp(stamp, sizeof stamp, ft);
    std::fprintf(log, "%s,%llu,%zu,%s,0\n", stamp, ft, cur, g_quit ? "quit" : "end");
    std::fclose(log);
    dev->Release();
    d3d->Release();
    DestroyWindow(hwnd);
    return 0;
}
