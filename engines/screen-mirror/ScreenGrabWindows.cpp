// SPDX-License-Identifier: GPL-2.0-or-later

#ifdef _WIN32

#include "ScreenGrabWindows.h"
#include "ScreenCaptureSize.h"
#include "ScreenCaptureManager.h"
#include "PluginLog.h"

#include <d3dcompiler.h>
#include <dxgi1_5.h>

#include <cstdint>
#include <cstring>

using Microsoft::WRL::ComPtr;

/* Duplicated pictures come as the monitor scans them out: a turned monitor's have to be turned back. */
static const char kShader[] = R"(
cbuffer Params : register(b0)
{
    float2 g_reach; /* a quarter of a target pixel, in the source's 0..1 */
    uint   g_rotation;
    uint   g_unused;
};
Texture2D    g_picture : register(t0);
SamplerState g_sampler : register(s0);

struct Corner
{
    float4 position : SV_POSITION;
    float2 uv       : TEXCOORD0;
};

Corner vs_main(uint id : SV_VertexID)
{
    const float2 at = float2((id << 1) & 2, id & 2);
    Corner corner;
    corner.position = float4(at * float2(2, -2) + float2(-1, 1), 0, 1);
    corner.uv = g_rotation == 2 ? float2(at.y, 1 - at.x)
              : g_rotation == 3 ? 1 - at
              : g_rotation == 4 ? float2(1 - at.y, at.x)
              : at;
    return corner;
}

float4 ps_main(Corner corner) : SV_Target
{
    float3 sum = g_picture.Sample(g_sampler, corner.uv + g_reach * float2(-1, -1)).rgb;
    sum += g_picture.Sample(g_sampler, corner.uv + g_reach * float2( 1, -1)).rgb;
    sum += g_picture.Sample(g_sampler, corner.uv + g_reach * float2(-1,  1)).rgb;
    sum += g_picture.Sample(g_sampler, corner.uv + g_reach * float2( 1,  1)).rgb;
    return float4(sum * 0.25, 1);
}
)";

namespace
{
struct ShaderParams
{
    float    reach[2];
    uint32_t rotation;
    uint32_t unused;
};
} // namespace

static ComPtr<ID3DBlob> Compile(const char* entry, const char* target)
{
    ComPtr<ID3DBlob> code;
    ComPtr<ID3DBlob> errors;
    if(FAILED(D3DCompile(kShader, sizeof(kShader) - 1, nullptr, nullptr, nullptr, entry, target, 0, 0, &code, &errors)))
    {
        LOG_WARNING("[ScreenCapture] Shader %s: %s", entry,
                    errors ? static_cast<const char*>(errors->GetBufferPointer()) : "not compiled");
        return nullptr;
    }
    return code;
}

HMONITOR ScreenGrabWindows::MonitorAt(int x, int y, RECT& area)
{
    const HMONITOR monitor = MonitorFromPoint(POINT{x, y}, MONITOR_DEFAULTTONULL);
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if(!monitor || !GetMonitorInfoW(monitor, &info))
    {
        return nullptr;
    }
    area = info.rcMonitor;
    return monitor;
}

void ScreenGrabWindows::Close()
{
    *this = ScreenGrabWindows();
}

bool ScreenGrabWindows::Open(HMONITOR monitor)
{
    Close();
    ComPtr<IDXGIFactory1> factory;
    if(FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
    {
        return false;
    }
    ComPtr<IDXGIAdapter1> adapter;
    ComPtr<IDXGIOutput> output;
    bool found = false;
    for(UINT a = 0; !found && SUCCEEDED(factory->EnumAdapters1(a, adapter.ReleaseAndGetAddressOf())); ++a)
    {
        for(UINT o = 0; !found && SUCCEEDED(adapter->EnumOutputs(o, output.ReleaseAndGetAddressOf())); ++o)
        {
            DXGI_OUTPUT_DESC desc{};
            found = SUCCEEDED(output->GetDesc(&desc)) && desc.Monitor == monitor;
        }
    }
    if(!found
       || FAILED(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION,
                                   &device_, nullptr, &context_))
       || !MakePipeline())
    {
        Close();
        return false;
    }

    /* On an HDR desktop, ask Windows for ordinary colours. */
    ComPtr<IDXGIOutput5> output5;
    if(SUCCEEDED(output.As(&output5)))
    {
        const DXGI_FORMAT format = DXGI_FORMAT_B8G8R8A8_UNORM;
        output5->DuplicateOutput1(device_.Get(), 0, 1, &format, &duplication_);
    }
    ComPtr<IDXGIOutput1> output1;
    if(!duplication_ && SUCCEEDED(output.As(&output1)))
    {
        output1->DuplicateOutput(device_.Get(), &duplication_);
    }
    if(!duplication_)
    {
        Close();
        return false;
    }
    DXGI_OUTDUPL_DESC desc{};
    duplication_->GetDesc(&desc);
    rotation_ = desc.Rotation;
    if(desc.ModeDesc.Format != DXGI_FORMAT_B8G8R8A8_UNORM)
    {
        Close(); /* HDR: washed out without tone mapping, so GDI does it better */
        return false;
    }
    return true;
}

bool ScreenGrabWindows::MakePipeline()
{
    const ComPtr<ID3DBlob> vertex = Compile("vs_main", "vs_5_0");
    const ComPtr<ID3DBlob> pixel  = Compile("ps_main", "ps_5_0");
    if(!vertex || !pixel)
    {
        return false;
    }
    D3D11_BUFFER_DESC params{};
    params.ByteWidth = sizeof(ShaderParams);
    params.Usage     = D3D11_USAGE_DEFAULT;
    params.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    D3D11_SAMPLER_DESC sampler{};
    sampler.Filter   = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    return SUCCEEDED(device_->CreateVertexShader(vertex->GetBufferPointer(), vertex->GetBufferSize(), nullptr, &vertex_shader_))
        && SUCCEEDED(device_->CreatePixelShader(pixel->GetBufferPointer(), pixel->GetBufferSize(), nullptr, &pixel_shader_))
        && SUCCEEDED(device_->CreateBuffer(&params, nullptr, &params_))
        && SUCCEEDED(device_->CreateSamplerState(&sampler, &sampler_));
}

bool ScreenGrabWindows::MakeTarget(int width, int height)
{
    if(target_ && width_ == width && height_ == height)
    {
        return true;
    }
    width_  = width;
    height_ = height;
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width            = (UINT)width;
    desc.Height           = (UINT)height;
    desc.MipLevels        = 1;
    desc.ArraySize        = 1;
    desc.Format           = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage            = D3D11_USAGE_DEFAULT;
    desc.BindFlags        = D3D11_BIND_RENDER_TARGET;
    D3D11_TEXTURE2D_DESC readback = desc;
    readback.Usage          = D3D11_USAGE_STAGING;
    readback.BindFlags      = 0;
    readback.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if(SUCCEEDED(device_->CreateTexture2D(&desc, nullptr, target_.ReleaseAndGetAddressOf()))
       && SUCCEEDED(device_->CreateRenderTargetView(target_.Get(), nullptr, target_view_.ReleaseAndGetAddressOf()))
       && SUCCEEDED(device_->CreateTexture2D(&readback, nullptr, readback_.ReleaseAndGetAddressOf())))
    {
        return true;
    }
    target_.Reset();
    return false;
}

bool ScreenGrabWindows::Draw(ID3D11Texture2D* source, DXGI_MODE_ROTATION rotation, int max_width, int max_height,
                             CapturedFrame& frame)
{
    const bool sideways = rotation == DXGI_MODE_ROTATION_ROTATE90 || rotation == DXGI_MODE_ROTATION_ROTATE270;
    D3D11_TEXTURE2D_DESC desc{};
    source->GetDesc(&desc);
    int width  = max_width;
    int height = max_height;
    ClampWorkingCaptureSize((int)(sideways ? desc.Height : desc.Width), (int)(sideways ? desc.Width : desc.Height),
                            width, height);
    ComPtr<ID3D11ShaderResourceView> picture;
    if(!MakeTarget(width, height) || FAILED(device_->CreateShaderResourceView(source, nullptr, &picture)))
    {
        return false;
    }

    ShaderParams params{};
    params.reach[0] = 0.25f / (float)(sideways ? height : width);
    params.reach[1] = 0.25f / (float)(sideways ? width : height);
    if((UINT)(sideways ? height : width) == desc.Width && (UINT)(sideways ? width : height) == desc.Height)
    {
        params.reach[0] = 0.0f; /* full size: each pixel as it is */
        params.reach[1] = 0.0f;
    }
    params.rotation = (uint32_t)rotation;
    context_->UpdateSubresource(params_.Get(), 0, nullptr, &params, 0, 0);

    const D3D11_VIEWPORT viewport = {0.0f, 0.0f, (float)width, (float)height, 0.0f, 1.0f};
    context_->RSSetViewports(1, &viewport);
    context_->OMSetRenderTargets(1, target_view_.GetAddressOf(), nullptr);
    context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context_->VSSetShader(vertex_shader_.Get(), nullptr, 0);
    context_->VSSetConstantBuffers(0, 1, params_.GetAddressOf());
    context_->PSSetShader(pixel_shader_.Get(), nullptr, 0);
    context_->PSSetConstantBuffers(0, 1, params_.GetAddressOf());
    context_->PSSetSamplers(0, 1, sampler_.GetAddressOf());
    context_->PSSetShaderResources(0, 1, picture.GetAddressOf());
    context_->Draw(3, 0);
    context_->ClearState(); /* lets go of the duplicated picture */
    context_->CopyResource(readback_.Get(), target_.Get());

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if(FAILED(context_->Map(readback_.Get(), 0, D3D11_MAP_READ, 0, &mapped)))
    {
        return false;
    }
    const size_t row_bytes = (size_t)width * 4u;
    frame.width  = width;
    frame.height = height;
    frame.data.resize(row_bytes * (size_t)height);
    for(int y = 0; y < height; ++y)
    {
        std::memcpy(frame.data.data() + (size_t)y * row_bytes,
                    static_cast<const uint8_t*>(mapped.pData) + (size_t)y * mapped.RowPitch, row_bytes);
    }
    context_->Unmap(readback_.Get(), 0);
    return true;
}

ScreenGrabWindows::Result ScreenGrabWindows::Grab(int max_width, int max_height, CapturedFrame& frame)
{
    DXGI_OUTDUPL_FRAME_INFO info{};
    ComPtr<IDXGIResource> resource;
    const HRESULT acquired = duplication_->AcquireNextFrame(1, &info, &resource);
    if(acquired == DXGI_ERROR_WAIT_TIMEOUT)
    {
        return Result::Unchanged;
    }
    if(FAILED(acquired))
    {
        Close();
        return Result::Lost;
    }
    if(has_frame_ && info.LastPresentTime.QuadPart == 0)
    {
        duplication_->ReleaseFrame(); /* only the mouse pointer moved */
        return Result::Unchanged;
    }
    ComPtr<ID3D11Texture2D> picture;
    const bool drawn = SUCCEEDED(resource.As(&picture)) && Draw(picture.Get(), rotation_, max_width, max_height, frame);
    duplication_->ReleaseFrame();
    if(!drawn)
    {
        Close();
        return Result::Lost;
    }
    has_frame_ = true;
    return Result::Frame;
}

bool ScreenGrabWindows::GrabGdi(const RECT& area, int max_width, int max_height, CapturedFrame& frame)
{
    const int from_w = area.right - area.left;
    const int from_h = area.bottom - area.top;
    int width  = max_width;
    int height = max_height;
    ClampWorkingCaptureSize(from_w, from_h, width, height);

    const HDC screen = GetDC(nullptr);
    if(!screen)
    {
        return false;
    }
    bool ok = false;
    const HDC memory = CreateCompatibleDC(screen);
    BITMAPINFO info{};
    info.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth       = width;
    info.bmiHeader.biHeight      = -height; /* top row first */
    info.bmiHeader.biPlanes      = 1;
    info.bmiHeader.biBitCount    = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* pixels = nullptr;
    const HBITMAP bitmap = memory ? CreateDIBSection(screen, &info, DIB_RGB_COLORS, &pixels, nullptr, 0) : nullptr;
    if(bitmap)
    {
        const HGDIOBJ before = SelectObject(memory, bitmap);
        SetStretchBltMode(memory, HALFTONE);
        SetBrushOrgEx(memory, 0, 0, nullptr);
        ok = StretchBlt(memory, 0, 0, width, height, screen, area.left, area.top, from_w, from_h, SRCCOPY) != FALSE;
        GdiFlush();
        if(ok)
        {
            const size_t count = (size_t)width * (size_t)height;
            frame.width  = width;
            frame.height = height;
            frame.data.resize(count * 4u);
            const uint8_t* from = static_cast<const uint8_t*>(pixels);
            uint8_t* to = frame.data.data();
            for(size_t i = 0; i < count; ++i, from += 4, to += 4)
            {
                to[0] = from[2];
                to[1] = from[1];
                to[2] = from[0];
                to[3] = 255; /* GDI leaves it at 0 */
            }
        }
        SelectObject(memory, before);
        DeleteObject(bitmap);
    }
    if(memory)
    {
        DeleteDC(memory);
    }
    ReleaseDC(nullptr, screen);
    return ok;
}

#endif
