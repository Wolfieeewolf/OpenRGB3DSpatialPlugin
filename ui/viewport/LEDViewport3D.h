// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef LEDVIEWPORT3D_H
#define LEDVIEWPORT3D_H

#include <QBasicTimer>
#include <QRhiWidget>
#include <QString>
#include <QTimer>

#include <vector>
#include <memory>
#include <map>
#include <cstdint>
#include <functional>

#include "SceneObject.h"
#include "LEDPosition3D.h"
#include "GridSpaceUtils.h"
#include "ControllerLayout3D.h"
#include "Gizmo3D.h"
#include "EffectVolume3D.h"
#include "SpatialLighting/RoomLightScene.h"
#include "VirtualController3D.h"
#include "DisplayPlane3D.h"
#include "SceneProp3D.h"
#include "viewport/ViewportMath.h"
#include "viewport/ViewportRenderer.h"
#include "GpuRoomGridOverlay.h"

class QHideEvent;
class QKeyEvent;
class QMouseEvent;
class QResizeEvent;
class QShowEvent;
class QWheelEvent;
class QWidget;
class ViewportLabels;
class VirtualReferencePoint3D;

class LEDViewport3D : public QRhiWidget
{
    Q_OBJECT

public:
    explicit LEDViewport3D(QWidget *parent = nullptr);

    void SetControllerTransforms(std::vector<std::unique_ptr<ControllerTransform>>* transforms);
    void SelectController(int index);
    void UpdateColors();
    void SetViewportPaintingEnabled(bool enabled);
    bool IsViewportPaintingEnabled() const { return viewport_paint_enabled_; }
    bool FocusSelectionInView();
    void SetGridSnapEnabled(bool enabled);
    bool IsGridSnapEnabled() const { return grid_snap_enabled; }
    void SetRotateSnapEnabled(bool enabled);
    bool IsRotateSnapEnabled() const { return rotate_snap_enabled_; }
    /** In mm. `room` false: a stage for a device on its own, without walls. */
    void SetRoomDimensions(float width, float depth, float height, bool room = true);
    void SetGridScaleMM(float mm_per_unit);
    void SetReferencePoints(std::vector<std::unique_ptr<VirtualReferencePoint3D>>* ref_points);
    void SetDisplayPlanes(std::vector<std::unique_ptr<DisplayPlane3D>>* planes);
    void SetSceneProps(std::vector<std::unique_ptr<SceneProp3D>>* props);
    /** When true, effect frames redraw the view, so the screens need no timer of their own. */
    void SetEffectRenderOwnsScreenPreviewUploads(bool owns);

    /** Whether a screen shows its captured picture, or the test picture. */
    using ScreenPreviewQuery = std::function<bool(const std::string& screen, bool test_picture)>;
    void SetScreenPreviewQuery(ScreenPreviewQuery query) { screen_preview_query_ = std::move(query); }
    /** What the query answers may have changed. */
    void RefreshScreenPreviews();

    void SetShowRoomGuideLabels(bool show) { show_room_guide_labels_ = show; update(); }
    bool GetShowRoomGuideLabels() const { return show_room_guide_labels_; }
    void SetShowRoomGridOverlay(bool show) { show_room_grid_overlay = show; update(); }
    void SetRoomGridBrightness(float brightness);
    void SetRoomGridPointSize(float size);
    void SetRoomGridStep(int step);
    bool GetShowRoomGridOverlay() const { return show_room_grid_overlay; }
    float GetRoomGridBrightness() const { return room_grid_brightness; }
    float GetRoomGridPointSize() const { return room_grid_point_size; }
    int GetRoomGridStep() const { return room_grid_step; }
    /** What the room-grid overlay shows: 0 = effect field (the effects' own volume),
        1 = real light (the room lit by every LED's actual colour, all effects combined). */
    enum RoomGridOverlayMode : int { OverlayEffectField = 0, OverlayRealLight = 1 };
    void SetRoomGridOverlayMode(int mode) { room_grid_overlay_mode_ = (mode == OverlayRealLight) ? OverlayRealLight : OverlayEffectField; update(); }
    int GetRoomGridOverlayMode() const { return room_grid_overlay_mode_; }
    /** How far one LED's light spreads in Real light mode, in mm. */
    void SetRealLightReachMm(float mm);
    float GetRealLightReachMm() const { return real_light_reach_mm_; }
    /** Room exposure (1 = normal): how bright the room reads overall, like a camera. Used by
        the Real light overlay and every Emitter + relay layer. */
    void SetRoomExposure(float e) { room_exposure_ = std::max(0.05f, e); update(); }
    float GetRoomExposure() const { return room_exposure_; }
    void SetRoomGridOverlayBounds(float min_x, float max_x, float min_y, float max_y, float min_z, float max_z);
    void ClearRoomGridOverlayBounds();
    void SetGpuRoomGridOverlayLayers(std::vector<GpuRoomGridOverlayLayer> layers);
    void ClearGpuRoomGridOverlayLayers();
    /** The view has drawn the layers it was last given: only then is a new picture worth making. */
    bool WantsOverlayLayers() const { return !overlay_layers_dirty_ || pending_overlay_layers_.empty(); }
    void SetCamera(float distance, float yaw, float pitch,
                   float target_x, float target_y, float target_z)
    {
        camera_distance = distance;
        camera_yaw = yaw;
        camera_pitch = pitch;
        camera_target_x = target_x;
        camera_target_y = target_y;
        camera_target_z = target_z;
        update();
    }
    void ResetCameraToDefault();
    /** Camera at yaw/pitch looking at target, backed off until the whole box fits the narrower
        view angle (margin > 1 leaves room around it). */
    void FrameBox(const Bounds3D& box, const Vector3D& target, float yaw, float pitch, float margin = 1.05f);
    /** Floor grid line spacing and move-snap step, in mm (Grid spacing). Only the grid changes. */
    void SetGridLineSpacingMM(float mm);
    /** Grid line spacing in grid units. */
    float GridStepUnits() const;
    float ledPreviewPointSize() const;

    void UpdateGizmoPosition();
    bool IsGizmoDragging() const;
    /** Gizmo tool, as GizmoMode (move / rotate / scale ...): the card's Move / Size / Turn
        buttons set it, and GizmoModeChanged tells the card when W / E / R change it. */
    void SetGizmoMode(int mode);
    int GizmoModeValue() const;
    static QString GizmoModeName(int mode);

    void AddControllerToSelection(int index);
    void RemoveControllerFromSelection(int index);
    void ClearSelection();
    bool IsControllerSelected(int index) const;
    const std::vector<int>& GetSelectedControllers() const { return selected_controller_indices; }
    /** What the gizmo moves; the last one of a group of devices. */
    SceneObject SelectedObject() const;
    /** Select just this, without telling the panels. */
    void SelectObject(const SceneObject& object);
    bool                    IsRoomViewportSelected() const { return room_viewport_selected_; }

    /** Stack effect volume box (gizmo target). Clears other scene-object selection. */
    void SelectEffectVolume(const EffectVolume3D& volume, const GridContext3D& grid);
    void ClearEffectVolumeSelection();
    EffectVolume3D* ActiveEffectVolume()
    {
        return effect_volume_active_ ? &effect_volume_ : nullptr;
    }
    /** Refresh the grid snapshot used by ApplyToEffect / wireframe clipping. */
    void SetEffectVolumeGrid(const GridContext3D& grid);

    void update();

    /** W, E, R, Q, F, Home and the rest, anywhere in `scope` (a dialog or the tab's column). Call once. */
    void installViewportKeyboardShortcuts(QWidget* scope);

signals:
    /** A click changed what is selected: ask SelectedObject(). */
    void SceneObjectSelected();
    /** A gizmo drag of the selected object ended. */
    void SceneObjectMoved();
    void ControllerDeleteRequested(int index);
    void RoomViewportSelected(bool selected);
    /** Emitted when the effect-volume gizmo finishes a drag (stack index). */
    void EffectVolumeChanged(int stack_index);
    void GizmoModeChanged(int mode);
    /** Each step of a gizmo drag (any object but an effect volume). Panels refresh their numbers from the selection. */
    void GizmoDragMoved();
    /** Grid snap turned on or off (Q, the tool strip, or Grid Settings). */
    void GridSnapChanged(bool enabled);
    /** The view can draw again (unfrozen, or on a new graphics device): bake its overlay again. */
    void ViewportPaintingResumed();

protected:
    void timerEvent(QTimerEvent* event) override;
    void initialize(QRhiCommandBuffer* commands) override;
    void render(QRhiCommandBuffer* commands) override;
    void releaseResources() override;
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    bool event(QEvent* event) override;

    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    static constexpr float kMostPitchDegrees = 89.0f;

    /** What is selected, or null. A device inside a custom controller doesn't count. */
    ControllerTransform*     selectedController() const;
    VirtualReferencePoint3D* selectedReferencePoint() const;
    DisplayPlane3D*          selectedDisplayPlane() const;
    SceneProp3D*             selectedSceneProp() const;

    void pressLeft(QMouseEvent* event);
    /** Select what the ray hits and tell the panels. False when it hits nothing. */
    bool pickObject(const Ray3D& ray, bool add_to_selection);
    /** Clear the selection and tell the panels. */
    void selectNothing();
    /** Clear every selection but the room's, ready for a new one. */
    void clearSceneObjectSelection();
    void selectRoomViewport();
    void deselectRoomViewport();
    bool pickRoomVolume(const Ray3D& ray) const;
    void clearCameraDragState();
    /** A gizmo drag did something: a step of it, and its end. */
    void gizmoMoved();
    void emitGizmoDragCompleted();
    void showGizmoModeFeedback();
    void askToRemoveSelectedController();
    void showSelectionContextMenu(const QPoint& global_pos);
    bool canFrameSelection() const;

    void zoomBy(float factor);
    /** Look at a place from the usual corner, far enough away to see `span` around it. */
    void lookAt(const Vector3D& at, float span);
    ViewportMat4 roomTurntableMatrix() const;
    void DrawRoomViewportSelection();
    Vector3D GetRoomExtents() const;
    void DrawGrid();
    void DrawRoomFloor();
    void DrawRoomWalls();
    void DrawReferencePoints();
    void DrawEffectVolume();
    void drawGizmo();
    /** The selected object's half size, in grid units. Nothing for a reference point. */
    Vector3D selectedHalfSize() const;
    void syncGizmoSize();
    /** How much of the room the view shows, top to bottom, at that point's distance. */
    float ViewHeightAt(const Vector3D& point) const;
    /** A reference point's marker: as large as a head for the user, and never too small to see. */
    float ReferencePointRadius(const VirtualReferencePoint3D* point) const;
    void DrawAxes();
    /** Put the wall names, turn readout and tool name where the camera now sees them. */
    void refreshLabels();
    /** The camera as it is now: the drawing, the labels and picking all use it. */
    ViewportFrame BuildViewportFrame() const;
    void drawScene();
    struct ControllerDrawCache;
    void collectLedVertices(ControllerTransform* ctrl, const ControllerDrawCache& cache);
    ControllerDrawCache& controllerDrawCache(ControllerTransform* ctrl, int selection_state);
    void RebuildFloorGridCache(const Vector3D& extents);
    void RebuildRoomShellCache(const Vector3D& extents);
    void DrawControllers();
    void DrawUserFigure();
    void DrawRoomBoundary();
    void DrawRoomGridOverlay();
    /** Put the grid points on the GPU when the room or the step changed. */
    void updateRoomGridPoints();
    void uploadPendingOverlayLayers();
    void fillEffectGridColors();
    void fillRealLightGridColors();
    void getRoomGridOverlayExtents(float& min_x, float& max_x, float& min_y, float& max_y, float& min_z, float& max_z) const;
    void DrawDisplayPlanes();
    void DrawSceneProps();
    void DrawLightBlockerLayers();
    void UpdateScreenPictures();
    void SyncScreenPreviewTimer();
    bool AnyScreenShowsPreview() const;
    bool ScreenShows(const DisplayPlane3D& screen, bool test_picture) const;

    int PickController(const Ray3D& ray) const;
    int PickReferencePoint(const Ray3D& ray) const;
    int PickDisplayPlane(const Ray3D& ray) const;
    int PickSceneProp(const Ray3D& ray) const;

    /** The box around a device's lights and light blockers, in its own space. */
    Bounds3D ControllerBounds(const ControllerTransform* ctrl) const;

    std::vector<std::unique_ptr<ControllerTransform>>*     controller_transforms = nullptr;
    std::vector<std::unique_ptr<VirtualReferencePoint3D>>* reference_points = nullptr;
    std::vector<std::unique_ptr<DisplayPlane3D>>*          display_planes = nullptr;
    std::vector<std::unique_ptr<SceneProp3D>>*             scene_props_ = nullptr;
    int                             selected_controller_idx = -1;
    std::vector<int>                selected_controller_indices;
    int                             selected_ref_point_idx = -1;
    int                             selected_display_plane_idx = -1;
    int                             selected_scene_prop_idx_ = -1;
    bool                            effect_volume_active_ = false;
    EffectVolume3D                  effect_volume_{};
    std::unique_ptr<GridContext3D>  effect_volume_grid_;
    bool                            room_viewport_selected_ = false;

    bool    grid_snap_enabled = false;
    bool    rotate_snap_enabled_ = false;
    float   grid_scale_mm = DEFAULT_GRID_SCALE_MM;
    float   grid_line_mm_ = 10.0f;   /* floor grid line spacing and snap step, in mm */

    float   room_width = DEFAULT_ROOM_SIZE_MM;
    float   room_depth = DEFAULT_ROOM_SIZE_MM;
    float   room_height = DEFAULT_ROOM_SIZE_MM;
    bool    has_room_walls_ = true;

    bool    effect_render_owns_preview_uploads_ = false;
    bool    show_room_guide_labels_ = true;
    bool    show_room_grid_overlay = false;
    float   room_grid_brightness = 1.0f;
    float   room_grid_point_size = 3.0f;
    int     room_grid_step = 4;
    bool    room_grid_overlay_use_bounds = false;
    float   room_grid_overlay_min_x = 0.0f, room_grid_overlay_max_x = 0.0f;
    float   room_grid_overlay_min_y = 0.0f, room_grid_overlay_max_y = 0.0f;
    float   room_grid_overlay_min_z = 0.0f, room_grid_overlay_max_z = 0.0f;
    /** The newest frame of each captured screen shown on a display plane. */
    struct ScreenPicture
    {
        ViewportRenderer::Texture texture;
        std::uint64_t frame_id = 0;
    };
    std::map<std::string, ScreenPicture>    screen_pictures_;
    QBasicTimer                             screen_preview_timer_;
    ScreenPreviewQuery                      screen_preview_query_;

    float   camera_distance = 20.0f;
    float   camera_yaw = 45.0f;
    float   camera_pitch = 30.0f;
    float   camera_target_x = 0.0f;
    float   camera_target_y = 0.0f;
    float   camera_target_z = 0.0f;

    bool    dragging_rotate = false;
    bool    dragging_pan = false;
    bool    dragging_grab = false;
    bool    dragging_room_turntable = false;
    float   room_turntable_yaw_deg = 0.0f;
    float   room_turntable_pitch_deg = 0.0f;
    QPoint  last_mouse_pos;
    QPoint  click_start_pos;

    Gizmo3D gizmo;
    QTimer  gizmo_mode_feedback_timer_;
    bool    viewport_paint_enabled_ = false;
    /* UpdateColors (the effect loop, every frame) redraws at most this often; the last frame is
       always drawn. Interaction redraws (update()) are not limited. */
    static constexpr qint64 kColorsRedrawGapMs = 33;
    /** Redraw for a new effect frame (LED colours or overlay), at most about 30 times a second. */
    void RedrawForEffects();
    qint64  colors_redraw_last_ms_ = 0;
    bool    colors_redraw_pending_ = false;

    ViewportRenderer        renderer_;
    ViewportLabels*         labels_ = nullptr;
    void syncViewSize();

    int   room_grid_overlay_mode_ = 0;
    float real_light_reach_mm_ = 600.0f;
    float room_exposure_ = 1.0f;

    /* Room grid. The colour of every point is worked out on the GPU once, into grid_colors_, and
       again only when something it depends on changed: moving the camera just draws the dots. */
    static constexpr int       kGridColumns = 512; /* point and colour textures: this wide, as high as needed */
    ViewportRenderer::Texture  grid_points_;
    ViewportRenderer::Texture  grid_colors_;
    ViewportRenderer::Texture  grid_colors_below_; /* the pass before, while layers are blended */
    int                        grid_rows_ = 0;
    std::vector<float>         grid_xs_;   /* where the points sit along each axis */
    std::vector<float>         grid_ys_;
    std::vector<float>         grid_zs_;
    bool                       grid_colors_stale_ = true;
    std::vector<unsigned char> grid_colors_block_;   /* the values grid_colors_ was filled with */
    bool gridColorsOutdated(const void* values, std::size_t size);

    std::vector<GpuRoomGridOverlayLayer> pending_overlay_layers_;
    bool                                 overlay_layers_dirty_ = false;
    std::vector<GpuRoomGridOverlayLayer> overlay_layers_;   /* on the GPU, pixels dropped */
    struct OverlayLayerTextures
    {
        ViewportRenderer::Texture atlas;
        ViewportRenderer::Texture pattern;
    };
    OverlayLayerTextures overlay_textures_[GpuRoomGridOverlayLayer::kMaxLayers];

    RoomLightScene::ShownLights real_lights_;
    ViewportRenderer::Texture   real_light_shapes_;
    unsigned int                real_light_shapes_revision_ = 0; /* what real_light_shapes_ holds */
    ViewportRenderer::Texture   real_light_colors_;

    ViewportRenderer::Mesh floor_fill_mesh_;
    ViewportRenderer::Mesh floor_grid_mesh_;
    ViewportRenderer::Mesh floor_border_mesh_;
    ViewportRenderer::Mesh room_boundary_mesh_;
    ViewportRenderer::Mesh room_walls_mesh_;

    /* Per device: box, outline, top marker and LED sample positions, rebuilt only when its layout
       or selection changes. */
    struct ControllerDrawCache
    {
        std::uint64_t key = 0;
        int selection_state = -1;
        Bounds3D box;
        std::vector<ControllerLayout3D::ViewportStripDrawSample> strip_samples;
        ViewportRenderer::Mesh faces;
        ViewportRenderer::Mesh edges;
        ViewportRenderer::Mesh indicator;
        float face_alpha = 0.10f;
        float edge_width = 1.25f;
    };
    std::map<const ControllerTransform*, ControllerDrawCache> controller_draw_cache_;
    struct ScenePropMesh
    {
        ViewportRenderer::Mesh mesh;
        const float* source = nullptr; /* the loaded model it was made from */
        unsigned int color = 0;
    };
    std::map<int, ScenePropMesh> scene_prop_meshes_; /* imported models */
    float     room_boundary_cached_max_x_ = -1.0f;
    float     room_boundary_cached_max_y_ = -1.0f;
    float     room_boundary_cached_max_z_ = -1.0f;

    float   cached_floor_grid_max_x = -1.0f;
    float   cached_floor_grid_max_z = -1.0f;
    std::vector<float> led_vertices_;   /* one device at a time, kept to reuse its memory */
};

#endif
