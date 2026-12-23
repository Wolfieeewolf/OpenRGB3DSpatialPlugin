// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef LEDVIEWPORT3D_H
#define LEDVIEWPORT3D_H

#include <QPointF>
#include <QRhiWidget>
#include <QString>
#include <QTimer>

#include <vector>
#include <memory>
#include <map>
#include <cstdint>
#include <functional>

#include "LEDPosition3D.h"
#include "GridSpaceUtils.h"
#include "ControllerLayout3D.h"
#include "Gizmo3D.h"
#include "EffectVolume3D.h"
#include "SpatialEffectTypes.h"
#include "SpatialLighting/RoomLightScene.h"
#include "VirtualController3D.h"
#include "DisplayPlane3D.h"
#include "SceneProp3D.h"
#include "viewport/ViewportMath.h"
#include "viewport/ViewportRenderer.h"
#include "GpuRoomGridOverlay.h"

class QFocusEvent;
class QHideEvent;
class QKeyEvent;
class QMouseEvent;
class QResizeEvent;
class QShowEvent;
class QShortcut;
class QWheelEvent;
class QWidget;
class ViewportLabels;

class LEDViewport3D : public QRhiWidget
{
    Q_OBJECT
    friend class ViewportOverlay;   /* its Frame / Reset view / Snap buttons run the same key actions */

public:
    explicit LEDViewport3D(QWidget *parent = nullptr);
    ~LEDViewport3D();

    void SetControllerTransforms(std::vector<std::unique_ptr<ControllerTransform>>* transforms);
    void SelectController(int index);
    void SelectReferencePoint(int index);
    void UpdateColors();
    void SetViewportPaintingEnabled(bool enabled);
    bool IsViewportPaintingEnabled() const { return viewport_paint_enabled_; }
    bool FocusSelectionInView();
    void SetGridDimensions(int x, int y, int z);
    void SetGridSnapEnabled(bool enabled);
    bool IsGridSnapEnabled() const { return grid_snap_enabled; }
    void SetRotateSnapEnabled(bool enabled);
    bool IsRotateSnapEnabled() const { return rotate_snap_enabled_; }
    void SetRoomDimensions(float width, float depth, float height, bool use_manual);
    void SetGridScaleMM(float mm_per_unit);
    void SetReferencePoints(std::vector<std::unique_ptr<VirtualReferencePoint3D>>* ref_points);
    void SetDisplayPlanes(std::vector<std::unique_ptr<DisplayPlane3D>>* planes);
    void SelectDisplayPlane(int index);
    void SetSceneProps(std::vector<std::unique_ptr<SceneProp3D>>* props);
    void SelectSceneProp(int index);
    void NotifyDisplayPlaneChanged();
    void NotifyScenePropChanged();
    void SetShowScreenPreview(bool show);
    /** When true, effect frames redraw the view; stop the independent preview timer. */
    void SetEffectRenderOwnsScreenPreviewUploads(bool owns);
    void SetScreenPreviewTickCallback(std::function<void()> cb) { screen_preview_tick_cb = std::move(cb); }
    void SetShowCalibrationPattern(bool show) { show_calibration_pattern = show; update(); }

    using PerPlaneFlagQuery = std::function<bool(const std::string& plane_name)>;
    void SetPerPlanePreviewQuery(PerPlaneFlagQuery preview_query, PerPlaneFlagQuery calibration_pattern_query);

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
    /** Grid units changed size (grid scale): keep the same view of the room. */
    void ScaleCameraUnits(float factor)
    {
        camera_distance *= factor;
        camera_target_x *= factor;
        camera_target_y *= factor;
        camera_target_z *= factor;
        update();
    }
    static void DefaultCamera(float& distance, float& yaw, float& pitch,
                              float& target_x, float& target_y, float& target_z);
    float ledPreviewPointSizeGl() const;

    void UpdateGizmoPosition();
    void NotifyControllerTransformChanged();
    bool IsGizmoDragging() const;
    /** Gizmo tool, as GizmoMode (move / rotate / scale ...): the card's Move / Size / Turn
        buttons set it, and GizmoModeChanged tells the card when W / E / R change it. */
    void SetGizmoMode(int mode);
    int GizmoModeValue() const;

    void AddControllerToSelection(int index);
    void RemoveControllerFromSelection(int index);
    void ClearSelection();
    bool IsControllerSelected(int index) const;
    const std::vector<int>& GetSelectedControllers() const { return selected_controller_indices; }
    int                     GetSelectedControllerIndex() const { return selected_controller_idx; }
    int                     GetSelectedReferencePointIndex() const { return selected_ref_point_idx; }
    int                     GetSelectedDisplayPlaneIndex() const { return selected_display_plane_idx; }
    int                     GetSelectedScenePropIndex() const { return selected_scene_prop_idx_; }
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

    /** Register W/E/R/Q/F/Home/etc. on shortcut_scope (dialog or tab column); call once after embed. */
    void installViewportKeyboardShortcuts(QWidget* shortcut_scope = nullptr);
    void emitGizmoDragCompleted();

signals:
    void ControllerSelected(int index);
    void ControllerPositionChanged(int index, float x, float y, float z);
    void ControllerRotationChanged(int index, float x, float y, float z);
    void ControllerDeleteRequested(int index);
    void ReferencePointSelected(int index);
    void ReferencePointPositionChanged(int index, float x, float y, float z);
    void DisplayPlaneSelected(int index);
    void ScenePropSelected(int index);
    void ScenePropPositionChanged(int index, float x, float y, float z);
    void ScenePropRotationChanged(int index, float x, float y, float z);
    void DisplayPlanePositionChanged(int index, float x, float y, float z);
    void DisplayPlaneRotationChanged(int index, float x, float y, float z);
    void RoomViewportSelected(bool selected);
    /** Emitted when the effect-volume gizmo finishes a drag (stack index). */
    void EffectVolumeChanged(int stack_index);
    void GizmoModeChanged(int mode);
    /** Each step of a gizmo drag (any object). Panels refresh their numbers from the selection. */
    void GizmoDragMoved();
    /** Grid snap turned on or off (Q, the tool strip, or Grid Settings). */
    void GridSnapChanged(bool enabled);
    /** The view can draw again (unfrozen, or on a new graphics device): bake its overlay again. */
    void ViewportPaintingResumed();

protected:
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
    void focusInEvent(QFocusEvent *event) override;

private:
    void focusSelectionFromKeyboard();
    void resetCameraFromKeyboard();
    void clearCameraDragState();
    void clearSceneObjectSelection();
    void resetRoomPreviewSpin();
    void clampRoomTurntablePitch();
    void applyViewportClickPick(int gl_win_x, int gl_win_y);
    void showGizmoModeFeedback();
    void selectRoomViewport();
    void deselectRoomViewport();
    bool hasRoomPreviewRotation() const;
    void getRoomVolumeAabb(Vector3D& box_min, Vector3D& box_max) const;
    void getRoomTurntablePivot(float& pivot_x, float& pivot_y, float& pivot_z) const;
    ViewportMat4 roomTurntableMatrix() const;
    bool buildPickRay(int win_x, int win_y, Ray3D& ray);
    bool pickRoomVolume(const Ray3D& ray);
    void DrawRoomViewportSelection();
    void applyGizmoMoveMode();
    void applyGizmoRotateMode();
    void applyGizmoScaleMode();
    void applyGizmoSkewMode();
    void applyGizmoFreeroamMode();
    void toggleGridSnapFromKeyboard();
    void tryDeleteSelectedFromKeyboard();
    void showSelectionContextMenu(const QPoint& global_pos);
    bool hasViewportSelectionForContextMenu() const;
    bool viewportCanFrameSelection() const;
    bool hasDeletableControllerSelection() const;
    GridExtents GetRoomExtents() const;
    void DrawGrid();
    void DrawRoomFloor();
    void DrawRoomWalls();
    void DrawReferencePoints();
    void DrawEffectVolume();
    void drawGizmo();
    /** Longest half-extent of the active gizmo target in grid units (0 = screen-constant). */
    float selectedObjectGizmoRadius() const;
    void syncGizmoScreenScale();
    void DrawAxes();
    /** Put the wall names, turn readout and tool name where the camera now sees them. */
    void refreshLabels();
    int viewportFramebufferWidth(int logical_w) const;
    int viewportFramebufferHeight(int logical_h) const;
    ViewportFrame BuildViewportFrame() const;
    void syncPickMatricesFromFrame(const ViewportFrame& frame);
    /** Rebuild pick caches from CPU matrices. */
    void computePickMatricesFallback();
    /** Camera view only (no room turntable) — pan/orbit axes. */
    void loadPickMatrices(float modelview[16], float projection[16], int viewport[4]);
    /** Same modelview used to draw controllers/planes/gizmo (view * turntable). */
    void loadScenePickMatrices(float modelview[16], float projection[16], int viewport[4]);
    void loadPickViewport(int viewport[4]);
    void drawScene();
    struct ControllerDrawCache;
    void collectLedVertices(ControllerTransform* ctrl, const ControllerDrawCache& cache);
    ControllerDrawCache& controllerDrawCache(ControllerTransform* ctrl, int selection_state);
    void RebuildFloorGridCache(const GridExtents& extents);
    void RebuildRoomShellCache(const GridExtents& extents);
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
    bool AnyDisplayPlaneWantsScreenPreview() const;
    bool PlaneWantsScreenPreview(DisplayPlane3D* plane) const;
    bool PlaneWantsCalibrationPattern(DisplayPlane3D* plane) const;

    int PickController(const Ray3D& ray);
    int PickReferencePoint(const Ray3D& ray);
    int PickDisplayPlane(const Ray3D& ray);
    int PickSceneProp(const Ray3D& ray);
    bool RayBoxIntersect(const Ray3D& ray,
                        const Vector3D& box_min, const Vector3D& box_max, float& distance);
    bool RaySphereIntersect(const Ray3D& ray,
                           const Vector3D& sphere_center, float sphere_radius, float& distance);

    void CalculateControllerBounds(const ControllerTransform* ctrl, Vector3D& min_bounds, Vector3D& max_bounds) const;
    Vector3D GetControllerCenter(const ControllerTransform* ctrl) const;
    Vector3D GetControllerSize(const ControllerTransform* ctrl) const;

    Vector3D TransformLocalToWorld(const Vector3D& local_pos, const Transform3D& transform);

    std::vector<std::unique_ptr<ControllerTransform>>*  controller_transforms;
    int                                                  selected_controller_idx;
    std::vector<int>                                     selected_controller_indices;

    int     grid_x;
    int     grid_y;
    int     grid_z;
    bool    grid_snap_enabled;
    bool    rotate_snap_enabled_ = false;
    float   grid_scale_mm;
    float   grid_line_mm_ = 10.0f;   /* floor grid line spacing and snap step, in mm */

    float   room_width;
    float   room_depth;
    float   room_height;
    bool    use_manual_room_dimensions;

    std::vector<std::unique_ptr<VirtualReferencePoint3D>>* reference_points;
    std::vector<std::unique_ptr<DisplayPlane3D>>* display_planes;
    std::vector<std::unique_ptr<SceneProp3D>>* scene_props_ = nullptr;
    int                                     selected_display_plane_idx;
    int                                     selected_scene_prop_idx_ = -1;
    int                                     selected_ref_point_idx;
    bool                                    effect_volume_active_ = false;
    EffectVolume3D                          effect_volume_{};
    std::unique_ptr<GridContext3D>          effect_volume_grid_;
    bool                                    show_screen_preview;
    bool                                    effect_render_owns_preview_uploads_ = false;
    bool                                    show_calibration_pattern;
    bool                                    show_room_guide_labels_ = true;
    bool                                    show_room_grid_overlay;
    float                                   room_grid_brightness;
    float                                   room_grid_point_size;
    int                                     room_grid_step;
    bool                                    room_grid_overlay_use_bounds;
    float                                   room_grid_overlay_min_x, room_grid_overlay_max_x;
    float                                   room_grid_overlay_min_y, room_grid_overlay_max_y;
    float                                   room_grid_overlay_min_z, room_grid_overlay_max_z;
    /** The newest frame of each captured screen shown on a display plane. */
    struct ScreenPicture
    {
        ViewportRenderer::Texture texture;
        std::uint64_t frame_id = 0;
    };
    std::map<std::string, ScreenPicture>    screen_pictures_;
    QTimer*                                 screen_preview_refresh_timer;
    std::function<void()>                   screen_preview_tick_cb;

    PerPlaneFlagQuery                       per_plane_preview_query;
    PerPlaneFlagQuery                       per_plane_calibration_pattern_query;

    float   camera_distance;
    float   camera_yaw;
    float   camera_pitch;
    float   camera_target_x;
    float   camera_target_y;
    float   camera_target_z;

    bool    dragging_rotate;
    bool    dragging_pan;
    bool    dragging_grab;
    bool    dragging_room_turntable;
    bool    room_viewport_selected_;
    float   room_turntable_yaw_deg;
    float   room_turntable_pitch_deg;
    /** Captured while drawing: picking must match the drawn pixels. */
    bool    pick_matrices_valid_ = false;
    float   pick_view_modelview_[16] = {};
    float   pick_scene_modelview_[16] = {};
    float   pick_projection_[16] = {};
    int     pick_viewport_[4] = {0, 0, 1, 1};
    QPoint  last_mouse_pos;
    QPoint  click_start_pos;

    Gizmo3D gizmo;
    GizmoAxis last_gizmo_hover_axis;
    QTimer  gizmo_mode_feedback_timer_;
    bool    viewport_keyboard_shortcuts_installed_ = false;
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
    /** Cluster every lit LED into at most a few hundred lights; returns the light count. */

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
        Vector3D min_bounds{};
        Vector3D max_bounds{};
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

    float   cached_floor_grid_max_x;
    float   cached_floor_grid_max_z;
    std::vector<float> led_vertices_;   /* one device at a time, kept to reuse its memory */
};

#endif
