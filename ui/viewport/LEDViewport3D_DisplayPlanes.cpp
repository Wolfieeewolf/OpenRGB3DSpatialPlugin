// SPDX-License-Identifier: GPL-2.0-or-later

#include "LEDViewport3D.h"
#include "ScreenCaptureManager.h"
#include "viewport/MeshGeometry.h"

#include <map>
#include <memory>

using MeshGeometry::PushPosColor;

static void PushQuad(std::vector<float>& out,
                     const Vector3D& a, const Vector3D& b, const Vector3D& c, const Vector3D& d,
                     float cr, float cg, float cb)
{
    MeshGeometry::PushQuadAsTris(out, a.x, a.y, a.z, b.x, b.y, b.z, c.x, c.y, c.z, d.x, d.y, d.z, cr, cg, cb);
}

/* x y z u v for each vertex. */
static std::vector<float> PictureVertices(const Vector3D corners[4])
{
    static const float uv[4][2] = {{0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f}, {0.0f, 0.0f}};
    std::vector<float> out;
    for(int i : {0, 1, 2, 0, 2, 3})
    {
        out.insert(out.end(), {corners[i].x, corners[i].y, corners[i].z, uv[i][0], uv[i][1]});
    }
    return out;
}

static void AppendCalibrationQuads(std::vector<float>& out, const Vector3D world_corners[4])
{
    /* corners: 0=BL, 1=BR, 2=TR, 3=TL (local +Y = screen top).
       Match ScreenMirrorFillCalibrationPatternBuffer + SampleNearestRgba
       (spatial v=1 → buffer top): TL=R, TR=G, BR=B, BL=Y. */
    Vector3D center;
    center.x = (world_corners[0].x + world_corners[2].x) * 0.5f;
    center.y = (world_corners[0].y + world_corners[2].y) * 0.5f;
    center.z = (world_corners[0].z + world_corners[2].z) * 0.5f;

    Vector3D mid_bottom, mid_top, mid_left, mid_right;
    mid_bottom.x = (world_corners[0].x + world_corners[1].x) * 0.5f;
    mid_bottom.y = (world_corners[0].y + world_corners[1].y) * 0.5f;
    mid_bottom.z = (world_corners[0].z + world_corners[1].z) * 0.5f;
    mid_top.x = (world_corners[2].x + world_corners[3].x) * 0.5f;
    mid_top.y = (world_corners[2].y + world_corners[3].y) * 0.5f;
    mid_top.z = (world_corners[2].z + world_corners[3].z) * 0.5f;
    mid_left.x = (world_corners[0].x + world_corners[3].x) * 0.5f;
    mid_left.y = (world_corners[0].y + world_corners[3].y) * 0.5f;
    mid_left.z = (world_corners[0].z + world_corners[3].z) * 0.5f;
    mid_right.x = (world_corners[1].x + world_corners[2].x) * 0.5f;
    mid_right.y = (world_corners[1].y + world_corners[2].y) * 0.5f;
    mid_right.z = (world_corners[1].z + world_corners[2].z) * 0.5f;

    PushQuad(out, world_corners[0], mid_bottom, center, mid_left, 1.0f, 1.0f, 0.0f); /* BL yellow */
    PushQuad(out, mid_bottom, world_corners[1], mid_right, center, 0.0f, 0.0f, 1.0f); /* BR blue */
    PushQuad(out, center, mid_right, world_corners[2], mid_top, 0.0f, 1.0f, 0.0f);    /* TR green */
    PushQuad(out, mid_left, center, mid_top, world_corners[3], 1.0f, 0.0f, 0.0f);    /* TL red */
}

void LEDViewport3D::DrawDisplayPlanes()
{
    if(!display_planes)
    {
        return;
    }
    UpdateScreenPictures();

    for(size_t plane_index = 0; plane_index < display_planes->size(); plane_index++)
    {
        DisplayPlane3D* plane_ptr = (*display_planes)[plane_index].get();
        if(!plane_ptr)
        {
            continue;
        }

        const bool wants_cal = PlaneWantsCalibrationPattern(plane_ptr);
        const bool wants_prev = PlaneWantsScreenPreview(plane_ptr);
        if(!plane_ptr->IsVisible() && !wants_cal && !wants_prev)
        {
            continue;
        }

        float width_units = MMToGridUnits(plane_ptr->GetWidthMM(), grid_scale_mm);
        float height_units = MMToGridUnits(plane_ptr->GetHeightMM(), grid_scale_mm);

        if(width_units <= 0.0f || height_units <= 0.0f)
        {
            continue;
        }

        float half_w = width_units * 0.5f;
        float half_h = height_units * 0.5f;

        Vector3D local_corners[4] = {
            { -half_w, -half_h, 0.0f },
            {  half_w, -half_h, 0.0f },
            {  half_w,  half_h, 0.0f },
            { -half_w,  half_h, 0.0f }
        };

        Vector3D world_corners[4];
        for(int i = 0; i < 4; ++i)
        {
            world_corners[i] = TransformLocalToWorld(local_corners[i], plane_ptr->GetTransform());
        }

        const bool selected = ((int)plane_index == selected_display_plane_idx);
        const float fill_r = selected ? 0.35f : 0.2f;
        const float fill_g = selected ? 0.80f : 0.60f;
        const float fill_b = 1.0f;
        const float fill_a = selected ? 0.30f : 0.18f;
        const float border_r = selected ? 0.65f : 0.35f;
        const float border_g = selected ? 0.90f : 0.70f;
        const float border_b = 1.0f;
        const float border_a = selected ? 1.00f : 0.85f;

        ViewportRenderer::Look fill;
        const std::map<std::string, ScreenPicture>::const_iterator picture =
            wants_prev ? screen_pictures_.find(plane_ptr->GetCaptureSourceId()) : screen_pictures_.end();
        if(!wants_cal && picture != screen_pictures_.end() && picture->second.texture.IsValid())
        {
            fill.alpha = 0.85f;
            renderer_.DrawPicture(picture->second.texture, PictureVertices(world_corners), fill);
        }
        else
        {
            std::vector<float> faces;
            if(wants_cal || wants_prev)
            {
                AppendCalibrationQuads(faces, world_corners);
                fill.alpha = 0.85f;
            }
            else
            {
                PushQuad(faces, world_corners[0], world_corners[1], world_corners[2], world_corners[3],
                         fill_r, fill_g, fill_b);
                fill.alpha = fill_a;
            }
            renderer_.Draw(ViewportRenderer::Shape::Triangles, faces, fill);
        }

        std::vector<float> border;
        for(int i = 0; i < 4; ++i)
        {
            const Vector3D& a = world_corners[i];
            const Vector3D& b = world_corners[(i + 1) % 4];
            PushPosColor(border, a.x, a.y, a.z, border_r, border_g, border_b);
            PushPosColor(border, b.x, b.y, b.z, border_r, border_g, border_b);
        }
        ViewportRenderer::Look edge;
        edge.alpha = border_a;
        edge.size = selected ? 3.0f : 1.0f;
        renderer_.Draw(ViewportRenderer::Shape::Lines, border, edge);
    }
}

/* Drawing: put the newest captured frame of each shown screen on the GPU. */
void LEDViewport3D::UpdateScreenPictures()
{
    ScreenCaptureManager& capture_mgr = ScreenCaptureManager::Instance();
    if(!AnyDisplayPlaneWantsScreenPreview())
    {
        screen_pictures_.clear();
        return;
    }
    if(!capture_mgr.IsCaptureSessionActive())
    {
        return;
    }
    if(!capture_mgr.IsInitialized())
    {
        capture_mgr.Initialize();
        if(!capture_mgr.IsInitialized())
        {
            return;
        }
    }

    std::map<std::string, ScreenPicture> shown;
    for(const std::unique_ptr<DisplayPlane3D>& plane : *display_planes)
    {
        if(!plane || !PlaneWantsScreenPreview(plane.get()))
        {
            continue;
        }
        const std::string source_id = plane->GetCaptureSourceId();
        if(source_id.empty() || shown.count(source_id))
        {
            continue;
        }
        /* Pictures not moved over (plane gone, or switched to another screen) are dropped below. */
        ScreenPicture& picture = shown[source_id];
        const std::map<std::string, ScreenPicture>::iterator known = screen_pictures_.find(source_id);
        if(known != screen_pictures_.end())
        {
            picture = std::move(known->second);
        }

        if(!capture_mgr.IsCapturing(source_id))
        {
            capture_mgr.StartCapture(source_id);
        }
        const std::shared_ptr<CapturedFrame> frame = capture_mgr.GetLatestFrame(source_id);
        if(!frame || !frame->valid || frame->data.empty()
           || (picture.texture.IsValid() && picture.frame_id == frame->frame_id))
        {
            continue;
        }
        renderer_.Upload(picture.texture, ViewportRenderer::PixelFormat::Rgba8, frame->width, frame->height,
                         frame->data.data());
        picture.frame_id = frame->frame_id;
    }
    screen_pictures_ = std::move(shown);
}
