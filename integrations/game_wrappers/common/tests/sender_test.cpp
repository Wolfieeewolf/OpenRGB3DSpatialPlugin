// SPDX-License-Identifier: GPL-2.0-or-later
// The shared sender against a make-believe OpenRGB: every colour a game sets once must arrive,
// also when the server is slow, not started yet, or restarted.
#include "../../ambx/tests/check.h"
#include "../gw_udp_emit.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#pragma comment(lib, "ws2_32.lib")

static std::mutex g_mutex;
static std::map<int, std::vector<unsigned char>> g_seen; /* device (100 = wind and rumble) -> newest colours */
static std::atomic<int> g_ends{0};

static bool ReadAll(SOCKET s, void* data, int n)
{
    char* p = static_cast<char*>(data);
    for(int got; n > 0; p += got, n -= got)
    {
        got = recv(s, p, n, 0);
        if(got <= 0)
        {
            return false;
        }
    }
    return true;
}

static void Reply(SOCKET s, unsigned id, const std::vector<unsigned char>& body)
{
    std::vector<unsigned char> m(16);
    const unsigned size = (unsigned)body.size();
    std::memcpy(m.data(), "ORGB", 4);
    std::memcpy(m.data() + 8, &id, 4);
    std::memcpy(m.data() + 12, &size, 4);
    m.insert(m.end(), body.begin(), body.end());
    send(s, reinterpret_cast<const char*>(m.data()), (int)m.size(), 0);
}

static std::vector<unsigned char> PluginList()
{
    std::vector<unsigned char> b(6);
    b[4] = 1;
    const char* const texts[] = {"OpenRGB 3D Spatial", "d", "v"};
    for(const char* text : texts)
    {
        const std::size_t n = std::strlen(text) + 1;
        b.push_back((unsigned char)n);
        b.push_back(0);
        b.insert(b.end(), text, text + n);
    }
    b.resize(b.size() + 8);
    return b;
}

static void Keep(const std::vector<unsigned char>& body)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    for(std::size_t at = 4; at + 45 <= body.size();)
    {
        const bool aux = body[at + 16] == 3;
        const std::size_t colours = (std::size_t)body[at + 42] * body[at + 43] * 3u + (aux ? 9u : 0u);
        g_seen[aux ? 100 : body[at + 41]].assign(body.begin() + at + 45, body.begin() + at + 45 + colours);
        at += 45 + colours;
    }
}

struct Server
{
    SOCKET listener = INVALID_SOCKET;
    SOCKET client = INVALID_SOCKET;
    std::thread thread;
};

static void Serve(Server* server, int slow_ms)
{
    server->client = accept(server->listener, nullptr, nullptr);
    const int no_delay = 1; /* as OpenRGB does */
    setsockopt(server->client, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&no_delay), sizeof(no_delay));
    unsigned char head[16];
    while(ReadAll(server->client, head, sizeof(head)))
    {
        unsigned id = 0, size = 0;
        std::memcpy(&id, head + 8, 4);
        std::memcpy(&size, head + 12, 4);
        std::vector<unsigned char> body(size);
        if(size && !ReadAll(server->client, body.data(), (int)size))
        {
            break;
        }
        if(id == 40)
        {
            Reply(server->client, 40, {4, 0, 0, 0});
        }
        else if(id == 200)
        {
            Reply(server->client, 100, {}); /* a device list change can come first */
            Reply(server->client, 200, PluginList());
        }
        else if(id == 201)
        {
            Sleep(slow_ms);
            if(body[0] == 12)
            {
                Keep(body);
            }
            else
            {
                ++g_ends;
            }
            Reply(server->client, 201, {body[0], 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0});
        }
    }
}

static void Start(Server& server, int slow_ms)
{
    server.listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(GW_TEST_SDK_PORT);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    Check("test port is free", bind(server.listener, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
    listen(server.listener, 1);
    server.thread = std::thread(Serve, &server, slow_ms);
}

static void Stop(Server& server)
{
    closesocket(server.client);
    server.thread.join();
    closesocket(server.listener);
}

static bool Arrives(int device, int red, int wait_ms)
{
    for(int t = 0; t < wait_ms; t += 20)
    {
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            const std::map<int, std::vector<unsigned char>>::const_iterator it = g_seen.find(device);
            if(it != g_seen.end() && !it->second.empty() && it->second[0] == red)
            {
                return true;
            }
        }
        Sleep(20);
    }
    return false;
}

static void Paint(GwUdp::DeviceId id, unsigned red)
{
    GwUdp::SetDeviceColorRef(id, red, "test.exe");
    GwUdp::FlushDevices("test.exe");
}

int main()
{
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);

    /* Set before OpenRGB runs, one after the other. */
    Paint(GwUdp::DeviceId::Keyboard, 10);
    Paint(GwUdp::DeviceId::Mouse, 20);
    Sleep(300);
    Paint(GwUdp::DeviceId::Headset, 30);

    Server first;
    Start(first, 60);
    Check("keyboard set before OpenRGB started arrives", Arrives(0, 10, 6000));
    Check("mouse too", Arrives(1, 20, 1000));
    Check("headset too", Arrives(3, 30, 1000));

    /* All at once while the server is busy. */
    for(int i = 0; i < 7; ++i)
    {
        Paint(static_cast<GwUdp::DeviceId>(i), 100u + i);
    }
    const float wind[9] = {1.f};
    GwUdp::EmitAmbxAux(wind, nullptr, nullptr, "test.exe");
    bool all = true;
    for(int i = 0; i < 7; ++i)
    {
        all = Arrives(i, 100 + i, 2000) && all;
    }
    Check("seven devices in a burst all arrive", all);
    Check("wind sent after them arrives", Arrives(100, 255, 1000));

    /* OpenRGB restarts; the game changes only the mouse. */
    Stop(first);
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_seen.clear();
    }
    Paint(GwUdp::DeviceId::Mouse, 55);
    Server second;
    Start(second, 0);
    Check("after a restart the new mouse colour arrives", Arrives(1, 55, 6000));
    Check("and the keyboard as it was", Arrives(0, 100, 1000));

    GwUdp::PushEndSession("test.exe");
    for(int t = 0; t < 1500 && g_ends == 0; t += 20)
    {
        Sleep(20);
    }
    Check("the end of the game arrives", g_ends == 1);
    Stop(second);
    return Done();
}
