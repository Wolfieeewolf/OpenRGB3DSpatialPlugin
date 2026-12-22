// SPDX-License-Identifier: GPL-2.0-or-later
//
// OpenRGB SDK helper: connect :6742 → find Spatial plugin → push GW01 (pkt 12).

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#endif

#include "gw_sdk_client.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace
{

constexpr char kOrgbMagic[4] = {'O', 'R', 'G', 'B'};
constexpr unsigned kNetRequestProtocolVersion = 40;
constexpr unsigned kNetSetClientName = 50;
constexpr unsigned kNetPluginList = 200;
constexpr unsigned kNetPluginSpecific = 201;
constexpr std::uint32_t kSdkGwPushFrame = 12;
constexpr std::uint32_t kSdkGwEndSession = 13;
#ifdef GW_TEST_SDK_PORT
constexpr unsigned kDefaultPort = GW_TEST_SDK_PORT;
#else
constexpr unsigned kDefaultPort = 6742;
#endif
constexpr unsigned long long kRetryCooldownMs = 2000;
constexpr int kConnectTimeoutMs = 80;
constexpr int kIoTimeoutMs = 200;

#ifdef _WIN32
using Sock = SOCKET;
constexpr Sock kInvalid = INVALID_SOCKET;
#else
using Sock = int;
constexpr Sock kInvalid = -1;
#endif

std::mutex g_mu;
Sock g_sock = kInvalid;
int g_plugin_idx = -1;
bool g_wsa = false;
unsigned long long g_fail_until_ms = 0;
std::atomic<bool> g_live{false};

std::mutex g_async_mu;
std::condition_variable g_async_cv;
/* The newest frame of every slot, kept after sending so a restarted OpenRGB gets them all. */
struct SlotFrame
{
    std::vector<unsigned char> bytes;
    bool waiting = false;
};
std::map<int, SlotFrame> g_async_slots;
bool g_async_ready = false; /* some slot is waiting */
bool g_async_end_session = false;
char g_async_end_source[24]{};
std::once_flag g_async_once;
std::atomic<bool> g_async_worker_live{false};

static unsigned long long NowMs()
{
    return (unsigned long long)std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

static void CloseSockUnlocked()
{
    if(g_sock != kInvalid)
    {
#ifdef _WIN32
        closesocket(g_sock);
#else
        close(g_sock);
#endif
        g_sock = kInvalid;
    }
    g_plugin_idx = -1;
    g_live.store(false, std::memory_order_relaxed);
}

static bool EnsureWsa()
{
#ifdef _WIN32
    if(g_wsa)
        return true;
    WSADATA wsa{};
    if(WSAStartup(MAKEWORD(2, 2), &wsa) != 0)
        return false;
    g_wsa = true;
#endif
    return true;
}

static void SetSockTimeouts(Sock s)
{
#ifdef _WIN32
    DWORD tv = (DWORD)kIoTimeoutMs;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, sizeof(tv));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char*)&tv, sizeof(tv));
#else
    timeval tv{};
    tv.tv_sec = kIoTimeoutMs / 1000;
    tv.tv_usec = (kIoTimeoutMs % 1000) * 1000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#endif
}

static bool ConnectNonBlock(Sock s, const sockaddr_in& addr)
{
#ifdef _WIN32
    u_long nonblock = 1;
    ioctlsocket(s, FIONBIO, &nonblock);
    const int r = connect(s, reinterpret_cast<const sockaddr*>(&addr), (int)sizeof(addr));
    if(r == 0)
    {
        nonblock = 0;
        ioctlsocket(s, FIONBIO, &nonblock);
        return true;
    }
    if(WSAGetLastError() != WSAEWOULDBLOCK)
        return false;
    fd_set wset;
    FD_ZERO(&wset);
    FD_SET(s, &wset);
    timeval tv{};
    tv.tv_sec = kConnectTimeoutMs / 1000;
    tv.tv_usec = (kConnectTimeoutMs % 1000) * 1000;
    if(select(0, nullptr, &wset, nullptr, &tv) <= 0)
        return false;
    int err = 0;
    int elen = sizeof(err);
    getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&err, &elen);
    nonblock = 0;
    ioctlsocket(s, FIONBIO, &nonblock);
    return err == 0;
#else
    const int flags = fcntl(s, F_GETFL, 0);
    fcntl(s, F_SETFL, flags | O_NONBLOCK);
    const int r = connect(s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
    if(r == 0)
    {
        fcntl(s, F_SETFL, flags);
        return true;
    }
    if(errno != EINPROGRESS)
        return false;
    fd_set wset;
    FD_ZERO(&wset);
    FD_SET(s, &wset);
    timeval tv{};
    tv.tv_sec = kConnectTimeoutMs / 1000;
    tv.tv_usec = (kConnectTimeoutMs % 1000) * 1000;
    if(select(s + 1, nullptr, &wset, nullptr, &tv) <= 0)
        return false;
    int err = 0;
    socklen_t elen = sizeof(err);
    getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &elen);
    fcntl(s, F_SETFL, flags);
    return err == 0;
#endif
}

static bool SendAll(Sock s, const void* data, std::size_t n)
{
    const char* p = static_cast<const char*>(data);
    std::size_t off = 0;
    while(off < n)
    {
#ifdef _WIN32
        const int sent = send(s, p + off, (int)(n - off), 0);
#else
        const int sent = (int)send(s, p + off, n - off, MSG_NOSIGNAL);
#endif
        if(sent <= 0)
            return false;
        off += (std::size_t)sent;
    }
    return true;
}

static bool RecvExact(Sock s, void* data, std::size_t n)
{
    char* p = static_cast<char*>(data);
    std::size_t off = 0;
    while(off < n)
    {
#ifdef _WIN32
        const int got = recv(s, p + off, (int)(n - off), 0);
#else
        const int got = (int)recv(s, p + off, n - off, 0);
#endif
        if(got <= 0)
            return false;
        off += (std::size_t)got;
    }
    return true;
}

static bool SendPacket(Sock s, unsigned dev_id, unsigned pkt_id, const void* body, unsigned body_n)
{
    /* One send: header and body as separate writes stall on Nagle + delayed ACK. */
    std::vector<unsigned char> msg(16u + (body ? body_n : 0u));
    std::memcpy(msg.data(), kOrgbMagic, 4);
    std::memcpy(msg.data() + 4, &dev_id, 4);
    std::memcpy(msg.data() + 8, &pkt_id, 4);
    std::memcpy(msg.data() + 12, &body_n, 4);
    if(body && body_n)
        std::memcpy(msg.data() + 16, body, body_n);
    return SendAll(s, msg.data(), msg.size());
}

static bool RecvPacket(Sock s, unsigned& out_dev, unsigned& out_pkt, std::vector<unsigned char>& out_body)
{
    unsigned char hdr[16];
    if(!RecvExact(s, hdr, 16))
        return false;
    if(std::memcmp(hdr, kOrgbMagic, 4) != 0)
        return false;
    std::memcpy(&out_dev, hdr + 4, 4);
    std::memcpy(&out_pkt, hdr + 8, 4);
    unsigned size = 0;
    std::memcpy(&size, hdr + 12, 4);
    /* Cap — corrupt / unexpected replies must not throw bad_alloc on the worker. */
    constexpr unsigned kMaxBody = 4u * 1024u * 1024u;
    if(size > kMaxBody)
        return false;
    try
    {
        out_body.assign(size, 0);
    }
    catch(...)
    {
        out_body.clear();
        return false;
    }
    if(size && !RecvExact(s, out_body.data(), size))
        return false;
    return true;
}

/** The server can interleave unsolicited packets (device list updates) with replies; skip them. */
static bool RecvExpected(Sock s, unsigned expect_pkt, std::vector<unsigned char>& out_body)
{
    constexpr int kMaxSkipped = 8;
    for(int i = 0; i < kMaxSkipped; ++i)
    {
        unsigned dev = 0, pkt = 0;
        if(!RecvPacket(s, dev, pkt, out_body))
            return false;
        if(pkt == expect_pkt)
            return true;
    }
    return false;
}

static int FindPluginIndex(Sock s)
{
    if(!SendPacket(s, 0, kNetPluginList, nullptr, 0))
        return -1;
    std::vector<unsigned char> body;
    if(!RecvExpected(s, kNetPluginList, body) || body.size() < 6)
        return -1;

    unsigned data_size = 0;
    unsigned short num = 0;
    std::memcpy(&data_size, body.data(), 4);
    std::memcpy(&num, body.data() + 4, 2);
    (void)data_size;
    std::size_t off = 6;
    for(unsigned i = 0; i < num; ++i)
    {
        if(off + 2 > body.size())
            break;
        unsigned short nlen = 0;
        std::memcpy(&nlen, body.data() + off, 2);
        off += 2;
        if(off + nlen > body.size())
            break;
        std::string name(reinterpret_cast<const char*>(body.data() + off), nlen);
        const auto z = name.find('\0');
        if(z != std::string::npos)
            name.resize(z);
        off += nlen;

        unsigned short dlen = 0;
        if(off + 2 > body.size())
            break;
        std::memcpy(&dlen, body.data() + off, 2);
        off += 2 + dlen;
        unsigned short vlen = 0;
        if(off + 2 > body.size())
            break;
        std::memcpy(&vlen, body.data() + off, 2);
        off += 2 + vlen;
        if(off + 8 > body.size())
            break;
        unsigned idx = 0;
        std::memcpy(&idx, body.data() + off, 4);
        off += 8;

        for(char& c : name)
        {
            if(c >= 'A' && c <= 'Z')
                c = static_cast<char>(c - 'A' + 'a');
        }
        if(name.find("3d spatial") != std::string::npos)
            return (int)idx;
    }
    return -1;
}

static bool HandshakeUnlocked()
{
    if(g_sock != kInvalid && g_plugin_idx >= 0)
        return true;

    CloseSockUnlocked();
    if(!EnsureWsa())
        return false;

    Sock s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if(s == kInvalid)
        return false;

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons((unsigned short)kDefaultPort);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    if(!ConnectNonBlock(s, addr))
    {
#ifdef _WIN32
        closesocket(s);
#else
        close(s);
#endif
        return false;
    }
    SetSockTimeouts(s);
    {
        const int nodelay = 1;
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&nodelay), sizeof(nodelay));
    }

    const char name[] = "gw_sdk_client";
    if(!SendPacket(s, 0, kNetSetClientName, name, (unsigned)sizeof(name)))
    {
#ifdef _WIN32
        closesocket(s);
#else
        close(s);
#endif
        return false;
    }
    const std::uint32_t ver = 4;
    if(!SendPacket(s, 0, kNetRequestProtocolVersion, &ver, 4))
    {
#ifdef _WIN32
        closesocket(s);
#else
        close(s);
#endif
        return false;
    }
    /* Drain optional version reply (short timeout already set). */
    {
        unsigned d = 0, p = 0;
        std::vector<unsigned char> b;
        RecvPacket(s, d, p, b);
    }

    const int idx = FindPluginIndex(s);
    if(idx < 0)
    {
#ifdef _WIN32
        closesocket(s);
#else
        close(s);
#endif
        return false;
    }

    g_sock = s;
    g_plugin_idx = idx;
    return true;
}

static bool PushUnlocked(const void* data, std::size_t size)
{
    if(!data || size == 0 || size > 0x100000u)
        return false;
    if(!HandshakeUnlocked())
        return false;

    std::vector<unsigned char> payload(4 + size);
    const std::uint32_t pkt = kSdkGwPushFrame;
    std::memcpy(payload.data(), &pkt, 4);
    std::memcpy(payload.data() + 4, data, size);

    if(!SendPacket(g_sock, (unsigned)g_plugin_idx, kNetPluginSpecific, payload.data(),
                   (unsigned)payload.size()))
    {
        CloseSockUnlocked();
        return false;
    }

    std::vector<unsigned char> body;
    if(!RecvExpected(g_sock, kNetPluginSpecific, body) || body.size() < 12)
    {
        CloseSockUnlocked();
        return false;
    }
    std::uint32_t reply_id = 0;
    std::memcpy(&reply_id, body.data(), 4);
    if(reply_id != kSdkGwPushFrame)
    {
        CloseSockUnlocked();
        return false;
    }
    std::uint32_t status = 1;
    std::uint32_t accepted = 0;
    std::memcpy(&status, body.data() + 4, 4);
    std::memcpy(&accepted, body.data() + 8, 4);
    if(status != 0 || accepted == 0)
        return false;

    g_live.store(true, std::memory_order_relaxed);
    return true;
}

static bool EndSessionUnlocked(const char* source)
{
    if(!HandshakeUnlocked())
        return false;

    char src[24]{};
    if(source && source[0])
        std::strncpy(src, source, sizeof(src) - 1);

    std::vector<unsigned char> payload(4 + 24);
    const std::uint32_t pkt = kSdkGwEndSession;
    std::memcpy(payload.data(), &pkt, 4);
    std::memcpy(payload.data() + 4, src, 24);

    if(!SendPacket(g_sock, (unsigned)g_plugin_idx, kNetPluginSpecific, payload.data(),
                   (unsigned)payload.size()))
    {
        CloseSockUnlocked();
        return false;
    }

    std::vector<unsigned char> body;
    if(!RecvExpected(g_sock, kNetPluginSpecific, body) || body.size() < 8)
    {
        CloseSockUnlocked();
        return false;
    }
    std::uint32_t reply_id = 0;
    std::memcpy(&reply_id, body.data(), 4);
    if(reply_id != kSdkGwEndSession)
    {
        CloseSockUnlocked();
        return false;
    }
    std::uint32_t status = 1;
    std::memcpy(&status, body.data() + 4, 4);
    if(status != 0)
        return false;

    g_live.store(false, std::memory_order_relaxed);
    return true;
}

} // namespace

namespace GwSdk
{

bool PushFrames(const void* data, std::size_t size)
{
    std::lock_guard<std::mutex> lock(g_mu);
    const unsigned long long now = NowMs();
    if(now < g_fail_until_ms)
        return false;

    if(PushUnlocked(data, size))
        return true;

    CloseSockUnlocked();
    g_fail_until_ms = now + kRetryCooldownMs;
    return false;
}

static bool EndSessionNow(const char* source)
{
    std::lock_guard<std::mutex> lock(g_mu);
    const unsigned long long now = NowMs();
    if(now < g_fail_until_ms)
        return false;

    if(EndSessionUnlocked(source))
        return true;

    CloseSockUnlocked();
    g_fail_until_ms = now + kRetryCooldownMs;
    return false;
}

static void AsyncWorkerMain()
{
    std::chrono::steady_clock::time_point retry_at{};
    for(;;)
    {
        std::vector<unsigned char> job;
        bool end_session = false;
        char end_src[24]{};
        {
            std::unique_lock<std::mutex> lock(g_async_mu);
            while(!g_async_end_session && !(g_async_ready && std::chrono::steady_clock::now() >= retry_at))
            {
                if(g_async_ready)
                    g_async_cv.wait_until(lock, retry_at);
                else
                    g_async_cv.wait(lock);
            }
            end_session = g_async_end_session;
            if(end_session)
            {
                std::memcpy(end_src, g_async_end_source, sizeof(end_src));
                g_async_end_session = false;
                std::memset(g_async_end_source, 0, sizeof(g_async_end_source));
            }
            for(std::pair<const int, SlotFrame>& slot : g_async_slots)
            {
                if(!slot.second.waiting)
                    continue;
                job.insert(job.end(), slot.second.bytes.begin(), slot.second.bytes.end());
                slot.second.waiting = false;
            }
            g_async_ready = false;
        }
        bool sent = true;
        try
        {
            /* EndSessionAsync dropped what waited, so these frames are newer than it. */
            if(end_session)
                EndSessionNow(end_src[0] ? end_src : nullptr);
            if(!job.empty())
                sent = PushFrames(job.data(), job.size());
        }
        catch(...)
        {
            /* Never let the detached worker abort the host process. */
            std::lock_guard<std::mutex> lock(g_mu);
            CloseSockUnlocked();
            g_fail_until_ms = NowMs() + kRetryCooldownMs;
            sent = false;
        }
        if(!sent)
        {
            /* OpenRGB is closed or was restarted: send every slot again when it is back. */
            std::lock_guard<std::mutex> lock(g_async_mu);
            retry_at = std::chrono::steady_clock::now() + std::chrono::milliseconds(kRetryCooldownMs);
            for(std::pair<const int, SlotFrame>& slot : g_async_slots)
            {
                slot.second.waiting = true;
                g_async_ready = true;
            }
        }
    }
}

void PushFramesAsync(std::vector<Frame>&& frames)
{
    if(frames.empty())
        return;

    std::call_once(g_async_once, [] {
#ifdef _WIN32
        /* The detached worker runs this module's code; games FreeLibrary shims. */
        HMODULE self = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                           reinterpret_cast<LPCWSTR>(&AsyncWorkerMain),
                           &self);
#endif
        try
        {
            std::thread(AsyncWorkerMain).detach();
            g_async_worker_live.store(true, std::memory_order_release);
        }
        catch(...)
        {
        }
    });

    {
        std::lock_guard<std::mutex> lock(g_async_mu);
        for(Frame& frame : frames)
        {
            SlotFrame& slot = g_async_slots[frame.slot];
            slot.bytes = std::move(frame.bytes);
            slot.waiting = true;
        }
        g_async_ready = true;
    }
    g_async_cv.notify_one();
}

bool EndSession(const char* source)
{
    {
        std::lock_guard<std::mutex> lock(g_async_mu);
        g_async_slots.clear();
        g_async_ready = false;
    }
    return EndSessionNow(source);
}

bool EndSessionAsync(const char* source)
{
    /* Do not CreateThread here — DETACH may run under the loader lock.
     * If the push worker never started, session_watch EndSession is the fallback. */
    if(!g_async_worker_live.load(std::memory_order_acquire))
        return false;

    {
        std::lock_guard<std::mutex> lock(g_async_mu);
        g_async_end_session = true;
        std::memset(g_async_end_source, 0, sizeof(g_async_end_source));
        if(source && source[0])
            std::strncpy(g_async_end_source, source, sizeof(g_async_end_source) - 1);
        /* These frames belong to the session that ends. */
        g_async_slots.clear();
        g_async_ready = false;
    }
    g_async_cv.notify_one();
    return true;
}

bool IsConnected()
{
    return g_live.load(std::memory_order_relaxed);
}

void Disconnect()
{
    {
        std::lock_guard<std::mutex> lock(g_async_mu);
        g_async_slots.clear();
        g_async_ready = false;
        g_async_end_session = false;
        std::memset(g_async_end_source, 0, sizeof(g_async_end_source));
    }
    std::lock_guard<std::mutex> lock(g_mu);
    CloseSockUnlocked();
    g_fail_until_ms = 0;
}

} // namespace GwSdk
