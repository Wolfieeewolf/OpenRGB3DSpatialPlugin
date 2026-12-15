// SPDX-License-Identifier: GPL-2.0-only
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
 *   op 11  movie frozen 1/0                             -> Engine[10] / Engine[11]
 * Our output goes to <out.trace> (OPENRGB_AMBX_TRACE) and to OpenRGB as usual.
 * <out.trace>.sync gets the recording's start time and the replay's start time.
 */
#include <windows.h>
#include <objbase.h>

#include <cstdint>
#include <cstdio>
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
std::vector<Msg> GameMessages(const std::vector<Rec>& recs)
{
    std::vector<Msg> out;
    std::map<std::uint32_t, Msg> partial; /* by sequence number: later pieces carry only that */
    for(const Rec& r : recs)
    {
        if(r.kind != 2 || r.data.size() < 6)
            continue;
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
                continue;
            it->second.body.insert(it->second.body.end(), b.begin() + 6, b.begin() + end);
            if(flags == 6)
            {
                it->second.t = r.t;
                out.push_back(std::move(it->second));
                partial.erase(it);
            }
        }
    }
    return out;
}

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
    for(int i = 1; i < argc; ++i)
    {
        if(!std::strcmp(argv[i], "--trace") && i + 1 < argc)
            trace = argv[++i];
        else if(!std::strcmp(argv[i], "--dll") && i + 1 < argc)
            dll = argv[++i];
        else if(!std::strcmp(argv[i], "--script") && i + 1 < argc)
            script = argv[++i];
        else if(!std::strcmp(argv[i], "--tail") && i + 1 < argc)
            tail = std::atof(argv[++i]);
        else
            rec_path = argv[i];
    }
    if((!rec_path && !script) || trace.empty())
    {
        std::fprintf(stderr, "usage: ambx_replay <file.ambxrec> --trace <out.trace> [--dll <path>] [--tail s]\n");
        return 2;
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
        rec_path = script;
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
    void* app = nullptr;
    /* One name per run: Philips keeps a name registered for a while after a run ends. */
    char app_name[32];
    std::snprintf(app_name, sizeof(app_name), "ambx_replay_%lu", (unsigned long)GetCurrentProcessId());
    /* Philips refuses (2001) while an earlier run's session is still open: wait for it. */
    std::uint32_t st_app = 0;
    for(int attempt = 0; attempt < 30 && !app; ++attempt)
    {
        if(attempt)
            Sleep(2000);
        st_app = core[5](core, &app, app_name, (void*)"1.0", nullptr, nullptr, nullptr);
    }
    auto** appt = (FlatFn*)app;
    void* eng = nullptr;
    std::uint32_t st_eng = 0;
    /* Philips' engine can refuse once while it still closes the last session. */
    for(int attempt = 0; appt && !eng && attempt < 5; ++attempt)
    {
        if(attempt)
            Sleep(2000);
        st_eng = appt[2](appt, nullptr, nullptr, nullptr, &eng, (void*)(std::uintptr_t)5000, nullptr);
    }
    std::printf("RegisterApp status %u, ConnectEngine status %u\n", st_app, st_eng);
    auto** engt = (FlatFn*)eng;
    if(!engt)
    {
        std::fprintf(stderr, "no engine\n");
        return 1;
    }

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
    for(const Msg& m : msgs)
    {
        const std::uint64_t due = run0 + (m.t - rec0);
        for(std::uint64_t now = NowFt(); now < due; now = NowFt())
        {
            const DWORD ms = (DWORD)((due - now) / 10000);
            Sleep(ms > 1 ? ms - 1 : 0);
        }
        switch(m.op)
        {
        case 10:
            st = engt[2](engt, (void*)m.body.data(), (void*)(std::uintptr_t)m.body.size(), (void*)(std::uintptr_t)m.p3,
                    (void*)(std::uintptr_t)m.p4, (void*)(std::uintptr_t)m.p5, (void*)(std::uintptr_t)1000);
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
            if(m.body.size() >= 5)
            {
                /* payload: u16 0, u16 1, u8 frozen */
                const bool frozen = m.body[4] != 0;
                engt[frozen ? 10 : 11](engt, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
            }
            break;
        default:
            std::printf("op %d not replayed (%zu bytes)\n", m.op, m.body.size());
            break;
        }
        if(m.op >= 0 && m.op < 16)
            ++counts[m.op];
    }
    std::printf("replayed: send %d, seek %d, time %d, frozen %d\n", counts[10], counts[8], counts[7], counts[11]);
    Sleep((DWORD)(tail * 1000));
    /* Release engine then app, so Philips frees the session for the next run. */
    engt[0](engt, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
    appt[0](appt, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
    return 0;
}
