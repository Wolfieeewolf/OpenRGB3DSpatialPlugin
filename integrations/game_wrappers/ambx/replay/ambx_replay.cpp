// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * ambx_replay: play a record-mode recording (.ambxrec, see ambx_com/ambx_record.cpp)
 * through our own amBX code, at the recorded pace, so its output can be compared
 * with what Philips' engine sent the devices for the same game input.
 *
 *   ambx_replay <file.ambxrec> --trace <out.trace> [--dll <amBX_InterfacesCOM.dll>]
 *   ambx_replay --script <markup.xml> --trace <out.trace> [--dll ...] [--tail s]
 *     sends one hand-written script and waits --tail seconds: with --dll pointing
 *     at Philips' amBX_InterfacesCOM.dll it plays on the real engine instead.
 *
 * Loads our amBX COM (the same code as winmm.dll) in local mode, connects like a
 * game does, then hands it every game→engine message of the recording:
 *   op 10  Send (markup, in 384-byte mailslot chunks)  -> Engine[2]
 *   op 8   movie seek (ms)                              -> Engine[5]
 *   op 7   movie time query                             -> Engine[6]
 *   op 11  flag 1/0                                     -> Engine[8] / Engine[9]
 *   op 12  movie frozen 1/0                             -> Engine[10] / Engine[11]
 *   op 3   engine released                              -> Engine[0]
 * Each game connection (mailslot "from" id) gets its own app and engine, as
 * games such as Hell's Highway connect again for every cutscene.
 *   --movie            (script mode) send the script as a movie load (p5 = 1)
 *   --call ms:slot,..  (script mode) also call Engine[slot](timeout) at ms
 *   --then ms:file.xml (script mode, repeatable) send another script at ms
 *   --follow           shadow a live game instead: waits for the next recording
 *                      (record.on), feeds each message to ours the moment the game
 *                      sends it to Philips, traces only (Philips drives the devices)
 *                      and stops when the game exits.
 * Our output goes to <out.trace> (OPENRGB_AMBX_TRACE) and to OpenRGB as usual.
 * <out.trace>.sync gets the recording's start time and the replay's start time.
 */
#include <windows.h>
#include <objbase.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace
{
const CLSID kClsid = {0x8C779023, 0xBD0E, 0x43A0, {0xA8, 0x76, 0xC4, 0xA5, 0x4E, 0x0A, 0x7D, 0x5C}};

using FlatFn = std::uint32_t(__cdecl*)(void*, void*, void*, void*, void*, void*, void*);

struct Rec
{
    std::uint64_t t;
    std::uint32_t kind, handle, result;
    std::vector<unsigned char> data;
};

struct Msg
{
    std::uint64_t t; /* when the game sent it (last chunk for a Send) */
    int op;
    std::vector<unsigned char> body; /* Send: the markup; else the payload after the op */
    std::uint32_t p3 = 0, p4 = 0, p5 = 0;
    std::uint16_t from = 0; /* the game connection it came on */
    int slot = -1;          /* --call: engine slot to call */
    std::uint64_t lead = 0; /* movie load: how long its pieces took to arrive */
};

bool ReadRecording(const char* path, std::vector<Rec>& out)
{
    std::ifstream f(path, std::ios::binary);
    if(!f)
        return false;
    std::vector<unsigned char> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if(d.size() < 8 || std::memcmp(d.data(), "AMBXREC1", 8) != 0)
        return false;
    std::size_t o = 8;
    while(o + 24 <= d.size())
    {
        Rec r;
        std::uint32_t len;
        std::memcpy(&r.t, &d[o], 8);
        std::memcpy(&r.kind, &d[o + 8], 4);
        std::memcpy(&r.handle, &d[o + 12], 4);
        std::memcpy(&r.result, &d[o + 16], 4);
        std::memcpy(&len, &d[o + 20], 4);
        o += 24;
        if(o + len > d.size())
            break;
        r.data.assign(d.begin() + o, d.begin() + o + len);
        o += len;
        out.push_back(std::move(r));
    }
    return true;
}

std::uint16_t U16(const std::vector<unsigned char>& b, std::size_t o)
{
    return (std::uint16_t)(b[o] | (b[o + 1] << 8));
}
std::uint32_t U32(const std::vector<unsigned char>& b, std::size_t o)
{
    std::uint32_t v;
    std::memcpy(&v, &b[o], 4);
    return v;
}

/* Mailslot message: u32 seq, u16 (flags<<12 | length from byte 6), u16 from,
 * u16 to, u16 op, payload. Flags: 5 one piece, 1 first, 2 middle, 6 last. */
struct Assembler
{
    std::map<std::uint32_t, Msg> partial; /* by sequence number: later pieces carry only that */
    void Feed(const Rec& r, std::vector<Msg>& out);
};

void Assembler::Feed(const Rec& r, std::vector<Msg>& out)
{
    {
        if(r.kind != 2 || r.data.size() < 6)
            return;
        const auto& b = r.data;
        const std::uint16_t w = U16(b, 4);
        const unsigned flags = w >> 12;
        const std::size_t end = std::min<std::size_t>(6 + (w & 0xFFF), b.size());
        const std::uint32_t seq = U32(b, 0);
        if((flags == 5 || flags == 1) && b.size() >= 12)
        {
            Msg m;
            m.t = r.t;
            m.op = U16(b, 10);
            m.from = U16(b, 6);
            if(m.op == 10 && b.size() >= 25)
            {
                /* Send header: u16 0, u32 p3, u32 p4, u16 0, u8 p5 (1 = movie load), script */
                m.p3 = U32(b, 14);
                m.p4 = U32(b, 18);
                m.p5 = b[24];
                m.body.assign(b.begin() + 25, b.begin() + std::max<std::size_t>(25, end));
            }
            else
                m.body.assign(b.begin() + 12, b.begin() + std::max<std::size_t>(12, end));
            if(flags == 5)
                out.push_back(std::move(m));
            else
                partial[seq] = std::move(m);
        }
        else if(flags == 2 || flags == 6)
        {
            auto it = partial.find(seq);
            if(it == partial.end())
                return;
            it->second.body.insert(it->second.body.end(), b.begin() + 6, b.begin() + end);
            if(flags == 6)
            {
                /* A movie's clock starts when the game began sending it: Philips
                 * ran Supreme Commander's 33 KB score movie (86 pieces, 65 ms
                 * on the wire) that much ahead of a last-piece start. Live, the
                 * game hands our DLL the whole script in one call. It still
                 * goes in at its last piece: a hold sent meanwhile comes first
                 * (BBB). */
                if(it->second.op == 10 && it->second.p5 == 1)
                    it->second.lead = r.t - it->second.t;
                it->second.t = r.t;
                out.push_back(std::move(it->second));
                partial.erase(it);
            }
        }
    }
}

std::vector<Msg> GameMessages(const std::vector<Rec>& recs)
{
    std::vector<Msg> out;
    Assembler a;
    for(const Rec& r : recs)
        a.Feed(r, out);
    return out;
}

/* --follow: the newest recording that appears after we start, read as the game
 * writes it (record mode flushes every record). */
struct Follower
{
    HANDLE f = INVALID_HANDLE_VALUE;
    std::vector<unsigned char> buf;
    bool header = false;
    std::wstring path;
    DWORD pid = 0;
    std::uint64_t created = 0;

    static std::wstring Dir()
    {
        wchar_t d[MAX_PATH]{};
        GetEnvironmentVariableW(L"LOCALAPPDATA", d, MAX_PATH);
        return std::wstring(d) + L"\\OpenRGB\\ambx\\recordings\\";
    }
    /* Waits for a .ambxrec created after `since` (FILETIME). */
    bool WaitNew(std::uint64_t since)
    {
        for(;;)
        {
            WIN32_FIND_DATAW fd;
            HANDLE h = FindFirstFileW((Dir() + L"*.ambxrec").c_str(), &fd);
            std::uint64_t best = since;
            std::wstring name;
            if(h != INVALID_HANDLE_VALUE)
            {
                do
                {
                    const std::uint64_t c = ((std::uint64_t)fd.ftCreationTime.dwHighDateTime << 32) | fd.ftCreationTime.dwLowDateTime;
                    if(c > best)
                        best = c, name = fd.cFileName;
                } while(FindNextFileW(h, &fd));
                FindClose(h);
            }
            if(!name.empty())
            {
                path = Dir() + name;
                f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
                if(f != INVALID_HANDLE_VALUE)
                {
                    /* <exe>_<pid>_<yyyymmdd>_<hhmmss>.ambxrec; the exe name may hold '_' too */
                    const std::size_t c = name.rfind(L'_');
                    const std::size_t b = c == std::wstring::npos ? c : name.rfind(L'_', c - 1);
                    const std::size_t a = b == std::wstring::npos || b == 0 ? std::wstring::npos : name.rfind(L'_', b - 1);
                    pid = a == std::wstring::npos ? 0 : (DWORD)std::wcstoul(name.substr(a + 1, b - a - 1).c_str(), nullptr, 10);
                    created = best;
                    return true;
                }
            }
            Sleep(250);
        }
    }
    /* New complete records since the last call. */
    void Read(std::vector<Rec>& out)
    {
        unsigned char tmp[65536];
        DWORD n = 0;
        while(ReadFile(f, tmp, sizeof(tmp), &n, nullptr) && n)
            buf.insert(buf.end(), tmp, tmp + n);
        std::size_t o = 0;
        if(!header)
        {
            if(buf.size() < 8)
                return;
            header = true;
            o = 8;
        }
        while(o + 24 <= buf.size())
        {
            std::uint32_t len;
            std::memcpy(&len, &buf[o + 20], 4);
            if(o + 24 + len > buf.size())
                break;
            Rec r;
            std::memcpy(&r.t, &buf[o], 8);
            std::memcpy(&r.kind, &buf[o + 8], 4);
            std::memcpy(&r.handle, &buf[o + 12], 4);
            std::memcpy(&r.result, &buf[o + 16], 4);
            r.data.assign(buf.begin() + o + 24, buf.begin() + o + 24 + len);
            o += 24 + len;
            out.push_back(std::move(r));
        }
        buf.erase(buf.begin(), buf.begin() + o);
    }
    bool GameAlive() const
    {
        if(!pid)
            return true;
        HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, pid);
        if(!p)
            return false;
        const bool alive = WaitForSingleObject(p, 0) == WAIT_TIMEOUT;
        CloseHandle(p);
        return alive;
    }
};

std::uint64_t NowFt()
{
    FILETIME ft{};
    GetSystemTimePreciseAsFileTime(&ft);
    return ((std::uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
}

std::string ExeDir()
{
    char p[MAX_PATH]{};
    GetModuleFileNameA(nullptr, p, MAX_PATH);
    std::string s = p;
    return s.substr(0, s.find_last_of('\\') + 1);
}
} // namespace

int main(int argc, char** argv)
{
    const char* rec_path = nullptr;
    const char* script = nullptr;
    std::string trace, dll = ExeDir() + "amBX_InterfacesCOM.dll";
    double tail = 3.0;
    bool movie = false;
    std::string calls;
    std::vector<std::pair<long, std::string>> thens;
    bool follow = false;
    for(int i = 1; i < argc; ++i)
    {
        if(!std::strcmp(argv[i], "--follow"))
        {
            follow = true;
            continue;
        }
        if(!std::strcmp(argv[i], "--trace") && i + 1 < argc)
            trace = argv[++i];
        else if(!std::strcmp(argv[i], "--dll") && i + 1 < argc)
            dll = argv[++i];
        else if(!std::strcmp(argv[i], "--script") && i + 1 < argc)
            script = argv[++i];
        else if(!std::strcmp(argv[i], "--tail") && i + 1 < argc)
            tail = std::atof(argv[++i]);
        else if(!std::strcmp(argv[i], "--movie"))
            movie = true;
        else if(!std::strcmp(argv[i], "--call") && i + 1 < argc)
            calls = argv[++i];
        else if(!std::strcmp(argv[i], "--then") && i + 1 < argc)
        {
            const std::string v = argv[++i];
            const std::size_t colon = v.find(':');
            if(colon != std::string::npos)
                thens.emplace_back(std::strtol(v.c_str(), nullptr, 10), v.substr(colon + 1));
        }
        else
            rec_path = argv[i];
    }
    if((!rec_path && !script && !follow) || trace.empty())
    {
        std::fprintf(stderr, "usage: ambx_replay <file.ambxrec> --trace <out.trace> [--dll <path>] [--tail s]\n"
                             "       ambx_replay --follow --trace <out.trace>\n");
        return 2;
    }
    Follower follower;
    if(follow)
    {
        /* Philips drives the devices; ours only traces. */
        SetEnvironmentVariableA("OPENRGB_AMBX_TRACE_ONLY", "1");
        std::printf("waiting for a game in record mode (record.on)...\n");
        std::fflush(stdout);
        follower.WaitNew(NowFt());
        std::wprintf(L"following %ls (game pid %lu)\n", follower.path.c_str(), (unsigned long)follower.pid);
        std::fflush(stdout);
        rec_path = "(live)";
    }
    std::vector<Rec> recs;
    std::vector<Msg> msgs;
    if(script)
    {
        std::ifstream f(script, std::ios::binary);
        Msg m;
        m.op = 10;
        m.body.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
        m.p3 = 9; /* what the demo sent */
        m.p5 = movie ? 1 : 0;
        if(m.body.empty())
        {
            std::fprintf(stderr, "cannot read %s\n", script);
            return 1;
        }
        Rec r{};
        r.t = NowFt();
        m.t = r.t;
        recs.push_back(r);
        msgs.push_back(std::move(m));
        for(const char* c = calls.c_str(); *c;)
        {
            char* end = nullptr;
            const long ms = std::strtol(c, &end, 10);
            if(!end || *end != ':')
                break;
            Msg k;
            k.op = -1;
            k.slot = (int)std::strtol(end + 1, &end, 10);
            k.t = r.t + (std::uint64_t)ms * 10000;
            msgs.push_back(std::move(k));
            c = *end == ',' ? end + 1 : end;
        }
        for(const auto& th : thens)
        {
            std::ifstream g(th.second, std::ios::binary);
            Msg k;
            k.op = 10;
            k.body.assign(std::istreambuf_iterator<char>(g), std::istreambuf_iterator<char>());
            k.p3 = 9;
            k.t = r.t + (std::uint64_t)th.first * 10000;
            if(k.body.empty())
            {
                std::fprintf(stderr, "cannot read %s\n", th.second.c_str());
                return 1;
            }
            msgs.push_back(std::move(k));
        }
        std::stable_sort(msgs.begin(), msgs.end(), [](const Msg& a, const Msg& b) { return a.t < b.t; });
        rec_path = script;
    }
    else if(follow)
    {
        Rec r{};
        r.t = NowFt();
        recs.push_back(r); /* only its time: the clock's zero */
    }
    else if(!ReadRecording(rec_path, recs) || recs.empty())
    {
        std::fprintf(stderr, "cannot read %s\n", rec_path);
        return 1;
    }
    else
        msgs = GameMessages(recs);
    std::printf("%zu records, %zu game messages\n", recs.size(), msgs.size());

    SetEnvironmentVariableA("OPENRGB_AMBX_TRACE", trace.c_str());
    SetEnvironmentVariableA("OPENRGB_AMBX_COM", "local");
    CoInitialize(nullptr);
    const bool ours = dll == ExeDir() + "amBX_InterfacesCOM.dll";
    HMODULE h = LoadLibraryA(dll.c_str());
    if(!h)
    {
        std::fprintf(stderr, "cannot load %s (%lu)\n", dll.c_str(), GetLastError());
        return 1;
    }
    using Gco = HRESULT(STDAPICALLTYPE*)(REFCLSID, REFIID, void**);
    auto gco = (Gco)GetProcAddress(h, "DllGetClassObject");
    IClassFactory* cf = nullptr;
    IUnknown* com = nullptr;
    if(!gco || FAILED(gco(kClsid, IID_IClassFactory, (void**)&cf)) || FAILED(cf->CreateInstance(nullptr, IID_IUnknown, (void**)&com)))
    {
        std::fprintf(stderr, "no amBX COM in %s\n", dll.c_str());
        return 1;
    }
    struct
    {
        std::uint32_t status;
        void* core;
        void* teardown;
    } ep_out{};
    ULONG actual = 0;
    using Ep = HRESULT(STDMETHODCALLTYPE*)(void*, ULONG, ULONG*, void*, void*);
    ((Ep)(*(void***)com)[7])(com, 0x01010100, &actual, nullptr, &ep_out);
    auto** core = (FlatFn*)ep_out.core;
    if(!core)
    {
        std::fprintf(stderr, "EntryPoint gave no core (status %u)\n", ep_out.status);
        return 1;
    }
    struct Conn
    {
        FlatFn* app = nullptr;
        FlatFn* eng = nullptr;
    };
    /* Register an app and connect its engine, as a game does. */
    auto connect = [&](Conn& c) {
        /* One name per run and connection: Philips keeps a name registered for a while. */
        static int n = 0;
        char app_name[40];
        std::snprintf(app_name, sizeof(app_name), "ambx_replay_%lu_%d", (unsigned long)GetCurrentProcessId(), n++);
        /* Philips refuses (2001) while an earlier run's session is still open: wait for it. */
        void* app = nullptr;
        std::uint32_t st_app = 0, st_eng = 0;
        for(int attempt = 0; attempt < 30 && !app; ++attempt)
        {
            if(attempt)
                Sleep(2000);
            st_app = core[5](core, &app, app_name, (void*)"1.0", nullptr, nullptr, nullptr);
        }
        c.app = (FlatFn*)app;
        void* eng = nullptr;
        for(int attempt = 0; c.app && !eng && attempt < 5; ++attempt)
        {
            if(attempt)
                Sleep(2000);
            st_eng = c.app[2](c.app, nullptr, nullptr, nullptr, &eng, (void*)(std::uintptr_t)5000, nullptr);
        }
        c.eng = (FlatFn*)eng;
        std::printf("RegisterApp status %u, ConnectEngine status %u\n", st_app, st_eng);
        return c.eng != nullptr;
    };
    auto release = [](Conn& c) {
        if(c.eng)
            c.eng[0](c.eng, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
        if(c.app)
            c.app[0](c.app, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
        c = Conn{};
    };
    std::map<std::uint16_t, Conn> conns;
    if(!connect(conns[0]))
    {
        std::fprintf(stderr, "no engine\n");
        return 1;
    }
    if(std::getenv("AMBX_REPLAY_SLOTS"))
    {
        /* Maintainer aid: engine slot addresses as module offsets, to read them in a disassembler. */
        void** eng = (void**)conns[0].eng;
        HMODULE mod = nullptr;
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCSTR)eng[2], &mod);
        for(int i = 0; i < 16; ++i)
            std::printf("engine[%d] rva 0x%x\n", i, (unsigned)((std::uintptr_t)eng[i] - (std::uintptr_t)mod));
    }
    /* Every further connection the recording makes is opened now, before the
     * clock starts: connecting can take seconds (Philips retries), which would
     * shift everything after it. */
    std::vector<Conn> spares;
    if(!script && !follow)
    {
        std::map<std::uint16_t, bool> open;
        int need = 0;
        for(const Msg& m : msgs)
        {
            const bool engine_op = m.op == -1 || m.op == 7 || m.op == 8 || m.op == 10 || m.op == 11 || m.op == 12;
            if(engine_op && !open[m.from])
                open[m.from] = true, ++need;
            else if(m.op == 3)
                open[m.from] = false;
        }
        for(int i = 1; i < need; ++i)
        {
            Conn c;
            if(connect(c))
                spares.push_back(c);
        }
    }
    /* A recording's first connection reuses the one made above. */
    bool first_used = false;
    auto engine_for = [&](std::uint16_t from) -> FlatFn* {
        if(script)
            return conns[0].eng;
        auto it = conns.find(from);
        if(it != conns.end() && it->second.eng)
            return it->second.eng;
        Conn& c = conns[from];
        if(!first_used)
        {
            first_used = true;
            c = conns[0];
            conns[0] = Conn{};
            return c.eng;
        }
        if(!spares.empty())
        {
            c = spares.back();
            spares.pop_back();
            return c.eng;
        }
        return connect(c) ? c.eng : nullptr;
    };

    const std::uint64_t rec0 = recs.front().t;
    const std::uint64_t run0 = NowFt();
    {
        FILE* s = std::fopen((trace + ".sync").c_str(), "w");
        if(s)
        {
            std::fprintf(s, "recording_start %llu\nreplay_start %llu\nrecording %s\n", (unsigned long long)rec0,
                         (unsigned long long)run0, rec_path);
            std::fclose(s);
        }
    }
    int counts[16]{};
    std::uint32_t st = 0;
    auto dispatch = [&](const Msg& m, std::uint64_t due) {
        /* Only engine calls need a connection; ops 1/4 are registration and keep-alive. */
        const bool engine_op = m.op == -1 || m.op == 7 || m.op == 8 || m.op == 10 || m.op == 11 || m.op == 12;
        FlatFn* engt = engine_op ? engine_for(m.from) : nullptr;
        const std::uint64_t call0 = NowFt();
        if(engine_op && !engt)
            return;
        switch(m.op)
        {
        case -1:
            std::printf("call Engine[%d] -> %u\n", m.slot,
                        engt[m.slot](engt, (void*)(std::uintptr_t)1000, nullptr, nullptr, nullptr, nullptr, nullptr));
            break;
        case 3:
            if(conns.count(m.from))
                release(conns[m.from]);
            break;
        case 10:
            st = engt[2](engt, (void*)m.body.data(), (void*)(std::uintptr_t)m.body.size(), (void*)(std::uintptr_t)m.p3,
                    (void*)(std::uintptr_t)m.p4, (void*)(std::uintptr_t)m.p5, (void*)(std::uintptr_t)1000);
            /* Our engine starts the clock at this call: move it to the first
             * piece (Philips' own DLL is replayed as the game sent it). */
            if(m.lead && ours)
            {
                const std::int64_t ms = (std::int64_t)(m.lead / 10000);
                engt[5](engt, (void*)(std::uintptr_t)(std::uint32_t)ms, (void*)(std::uintptr_t)(std::uint32_t)(ms >> 32),
                        nullptr, nullptr, nullptr, nullptr);
            }
            if(script)
                std::printf("Send status %u\n", st);
            break;
        case 8:
            if(m.body.size() >= 10)
            {
                /* payload: u16 0, u16 8, i64 ms */
                std::int64_t ms;
                std::memcpy(&ms, &m.body[4], 8);
                engt[5](engt, (void*)(std::uintptr_t)(std::uint32_t)ms, (void*)(std::uintptr_t)(std::uint32_t)(ms >> 32),
                        nullptr, nullptr, nullptr, nullptr);
            }
            break;
        case 7:
        {
            std::int64_t t = 0;
            engt[6](engt, &t, nullptr, nullptr, nullptr, nullptr, nullptr);
            break;
        }
        case 11:
        case 12:
            if(m.body.size() >= 5)
            {
                /* payload: u16 0, u16 1, u8 flag. op 11 -> Engine[8]/[9], op 12 (frozen) -> Engine[10]/[11] */
                const int base = m.op == 11 ? 8 : 10;
                engt[base + (m.body[4] ? 0 : 1)](engt, (void*)(std::uintptr_t)1000, nullptr, nullptr, nullptr, nullptr,
                                                  nullptr);
            }
            break;
        case 1:
        case 4:
            break; /* registration and connect: done per connection above */
        default:
            std::printf("op %d not replayed (%zu bytes)\n", m.op, m.body.size());
            break;
        }
        if(m.op >= 0 && m.op < 16)
            ++counts[m.op];
        /* A call that returns late shifts everything after it: say so. */
        const std::uint64_t done = NowFt();
        if(done > due + 500000)
            std::printf("late: op %d at %.2f s returned %.0f ms after its time (call took %.0f ms)\n", m.op,
                        (m.t - rec0) / 1e7, (done - due) / 1e4, (done - call0) / 1e4);
    };
    while(follow)
    {
        /* Each message goes in as soon as the game has handed it to Philips. */
        Assembler asmb;
        std::vector<Rec> fresh;
        std::vector<Msg> ready;
        for(bool alive = true;;)
        {
            fresh.clear();
            ready.clear();
            follower.Read(fresh);
            for(const Rec& r : fresh)
                asmb.Feed(r, ready);
            for(const Msg& m : ready)
                dispatch(m, m.t);
            if(fresh.empty())
            {
                if(!alive)
                    break;
                alive = follower.GameAlive();
                Sleep(1);
            }
        }
        std::printf("game ended: recording_start %llu last %llu\n", (unsigned long long)follower.created,
                    (unsigned long long)NowFt());
        /* Its connections go; the next game (a new recording) gets fresh ones. */
        for(auto& kv : conns)
            release(kv.second);
        conns.clear();
        CloseHandle(follower.f);
        const std::uint64_t after = follower.created;
        follower = Follower{};
        std::printf("waiting for the next game...\n");
        std::fflush(stdout);
        follower.WaitNew(after);
        std::wprintf(L"following %ls (game pid %lu)\n", follower.path.c_str(), (unsigned long)follower.pid);
        std::fflush(stdout);
    }
    for(const Msg& m : follow ? std::vector<Msg>() : msgs)
    {
        const std::uint64_t due = run0 + (m.t - rec0);
        for(std::uint64_t now = NowFt(); now < due; now = NowFt())
        {
            /* Sleep() wakes on 15.6 ms ticks: sleep while far off, then yield,
             * so each message goes out on time (within ~1 ms). */
            const DWORD ms = (DWORD)((due - now) / 10000);
            Sleep(ms > 17 ? ms - 16 : 0);
        }
        dispatch(m, due);
    }
    std::printf("replayed: send %d, seek %d, time %d, op11 %d, op12 %d, released %d, connections %zu\n", counts[10],
                counts[8], counts[7], counts[11], counts[12], counts[3], conns.size());
    Sleep((DWORD)(tail * 1000));
    /* Release engines and apps, so Philips frees the sessions for the next run. */
    for(auto& kv : conns)
        release(kv.second);
    return 0;
}
