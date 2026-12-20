// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "soft_emit.h"

#include "../../common/gw_capture_log.h"
#include "../../common/gw_udp_emit.h"
#include "../cube/ambx_mean.h"

#include <atomic>
#include <thread>

namespace SoftEmit
{
namespace
{

std::atomic<bool> g_run{false};
std::thread g_thread;
bool g_desktop = false;

} // namespace

bool EmitForegroundMeanColor(bool desktop)
{
    return AmbxMean::EmitMeanColor(nullptr, desktop);
}

void StartBackgroundEmitter(bool desktop)
{
    if(g_run.exchange(true))
        return;
    g_desktop = desktop;
    GwCapture::BeginSession();
    GwCapture::LogApi("SoftEmit", desktop ? "bg desktop" : "bg foreground");
    g_thread = std::thread([] {
        while(g_run.load())
        {
            EmitForegroundMeanColor(g_desktop);
            Sleep(80);
        }
    });
}

void StopBackgroundEmitter()
{
    if(!g_run.exchange(false))
        return;
    if(g_thread.joinable())
        g_thread.join();
    GwUdp::PushEndSession("ambx_hook");
    GwCapture::EndSession();
}

} // namespace SoftEmit
