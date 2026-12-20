// SPDX-License-Identifier: GPL-2.0-or-later

#include "ambx_mean.h"

#include "ambx_cube.h"

#include <cstring>

namespace AmbxMean
{

bool SampleToGrid(HWND hwnd, bool desktop, std::uint32_t* grid27)
{
    if(!grid27)
        return false;
    std::memset(grid27, 0, sizeof(std::uint32_t) * (std::size_t)AmbxCube::kGridCells);

    HDC screen = GetDC(nullptr);
    if(!screen)
        return false;

    RECT rc{};
    if(desktop)
    {
        rc.left = GetSystemMetrics(SM_XVIRTUALSCREEN);
        rc.top = GetSystemMetrics(SM_YVIRTUALSCREEN);
        rc.right = rc.left + GetSystemMetrics(SM_CXVIRTUALSCREEN);
        rc.bottom = rc.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
    }
    else
    {
        HWND target = hwnd ? hwnd : GetForegroundWindow();
        if(!target || !GetClientRect(target, &rc))
        {
            ReleaseDC(nullptr, screen);
            return false;
        }
        POINT tl{rc.left, rc.top};
        POINT br{rc.right, rc.bottom};
        ClientToScreen(target, &tl);
        ClientToScreen(target, &br);
        rc = {tl.x, tl.y, br.x, br.y};
    }

    const int width = rc.right - rc.left;
    const int height = rc.bottom - rc.top;
    if(width < 8 || height < 8)
    {
        ReleaseDC(nullptr, screen);
        return false;
    }

    const int gw = AmbxCube::kGridCols * 16;
    const int gh = AmbxCube::kGridRows * 3;
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = gw;
    bmi.bmiHeader.biHeight = -gh;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC mem = CreateCompatibleDC(screen);
    HBITMAP dib = CreateDIBSection(mem, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if(!mem || !dib || !bits)
    {
        if(dib)
            DeleteObject(dib);
        if(mem)
            DeleteDC(mem);
        ReleaseDC(nullptr, screen);
        return false;
    }
    HGDIOBJ old = SelectObject(mem, dib);
    SetStretchBltMode(mem, HALFTONE);
    StretchBlt(mem, 0, 0, gw, gh, screen, rc.left, rc.top, width, height, SRCCOPY);

    const auto* px = (const std::uint32_t*)bits;
    for(int cell = 0; cell < AmbxCube::kGridCells; ++cell)
    {
        const int row = cell / AmbxCube::kGridCols;
        const int col = cell % AmbxCube::kGridCols;
        const int layer = row / AmbxCube::kCompassRows;
        const int compass_row = row % AmbxCube::kCompassRows;
        const int y0 = layer * (gh / AmbxCube::kHeightLayers)
                       + compass_row * ((gh / AmbxCube::kHeightLayers) / AmbxCube::kCompassRows);
        const int y1 = y0 + ((gh / AmbxCube::kHeightLayers) / AmbxCube::kCompassRows);
        const int x0 = col * (gw / AmbxCube::kGridCols);
        const int x1 = x0 + (gw / AmbxCube::kGridCols);
        std::uint64_t r = 0, g = 0, b = 0, n = 0;
        for(int y = y0; y < y1; ++y)
            for(int x = x0; x < x1; ++x)
            {
                const std::uint32_t c = px[y * gw + x];
                b += c & 0xFF;
                g += (c >> 8) & 0xFF;
                r += (c >> 16) & 0xFF;
                ++n;
            }
        if(n)
        {
            const auto R = (std::uint32_t)(r / n);
            const auto G = (std::uint32_t)(g / n);
            const auto B = (std::uint32_t)(b / n);
            grid27[cell] = R | (G << 8) | (B << 16);
        }
    }

    SelectObject(mem, old);
    DeleteObject(dib);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
    return true;
}

bool EmitMeanColor(HWND hwnd, bool desktop)
{
    std::uint32_t grid[AmbxCube::kGridCells];
    if(!SampleToGrid(hwnd, desktop, grid))
        return false;
    AmbxCube::EmitGrid(grid);
    return true;
}

} // namespace AmbxMean
