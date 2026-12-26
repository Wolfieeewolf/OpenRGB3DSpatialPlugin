// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SCREENGRABWINDOWS_H
#define SCREENGRABWINDOWS_H

#ifdef _WIN32

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

struct CapturedFrame;

/** Pictures of one monitor, made no bigger than asked: by desktop duplication (the graphics card
 *  shrinks them), or by GDI for screens that can't be duplicated. For one thread. */
class ScreenGrabWindows
{
public:
    enum class Result
    {
        Frame,
        Unchanged, /* the last one still holds */
        Lost       /* closed: open it again later */
    };

    /** The monitor at a desktop position, and its area in real pixels. Null when it is gone. */
    static HMONITOR MonitorAt(int x, int y, RECT& area);

    bool Open(HMONITOR monitor);
    void Close();
    bool IsOpen() const { return duplication_ != nullptr; }
    /** False until the first picture since Open(). */
    bool HasFrame() const { return has_frame_; }
    Result Grab(int max_width, int max_height, CapturedFrame& frame);

    static bool GrabGdi(const RECT& area, int max_width, int max_height, CapturedFrame& frame);

private:
    bool MakePipeline();
    bool MakeTarget(int width, int height);
    bool Draw(ID3D11Texture2D* source, DXGI_MODE_ROTATION rotation, int max_width, int max_height,
              CapturedFrame& frame);

    template<typename T>
    using ComPtr = Microsoft::WRL::ComPtr<T>;

    ComPtr<ID3D11Device>           device_;
    ComPtr<ID3D11DeviceContext>    context_;
    ComPtr<IDXGIOutputDuplication> duplication_;
    ComPtr<ID3D11VertexShader>     vertex_shader_;
    ComPtr<ID3D11PixelShader>      pixel_shader_;
    ComPtr<ID3D11Buffer>           params_;
    ComPtr<ID3D11SamplerState>     sampler_;
    ComPtr<ID3D11Texture2D>        target_;
    ComPtr<ID3D11RenderTargetView> target_view_;
    ComPtr<ID3D11Texture2D>        readback_;
    int                            width_ = 0;
    int                            height_ = 0;
    DXGI_MODE_ROTATION             rotation_ = DXGI_MODE_ROTATION_IDENTITY;
    bool                           has_frame_ = false;
};

#endif

#endif
