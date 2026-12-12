// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef LEDVIEWPORT3D_H
#define LEDVIEWPORT3D_H

#include <QOpenGLWidget>
#include <QOpenGLFunctions_4_1_Core>
#include <QPointF>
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
#include "VirtualController3D.h"
#include "DisplayPlane3D.h"
#include "SceneProp3D.h"
#include "viewport/ViewportMath.h"
#include "viewport/GlProgram.h"
#include "viewport/MeshBatch.h"
#include "GpuRoomGridOverlay.h"

class QFocusEvent;
class QHideEvent;
class QKeyEvent;
class QMouseEvent;
class QResizeEvent;
class QPainter;
class QShowEvent;
class QShortcut;
class QWheelEvent;
class QWidget;

class LEDViewport3D : public QOpenGLWidget, protected QOpenGLFunctions_4_1_Core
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
    void UploadDisplayPlaneCaptureTexturesDuringEffectTick();
    void SetShowScreenPreview(bool show);
    /** When true, effect tick uploads plane textures; stop the independent preview timer. */
    void SetEffectRenderOwnsScreenPreviewUploads(bool owns);
    void SetScreenPreviewTickCallback(std::function<void()> cb) { screen_preview_tick_cb = std::move(cb); }
    void SetShowCalibrationPattern(bool show) { show_calibration_pattern = show; update(); }
    void ClearDisplayPlaneTextures();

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
    /** Drop viewport-owned atlas uploads (CPU fallback / pattern / reactive). Borrowed handoffs are not owned. */
    void releaseOwnedOverlayAtlasTextures();
    void applyPendingOverlayLayers();
    unsigned int fillOverlayTexture(size_t& slot_index, int w, int h, unsigned int internal_format,
                                    unsigned int format, unsigned int type, const void* data,
                                    int filter, int unpack_alignment);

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
    /** Offscreen volume pool can share this context — idle overlay bake may retry. */
    void HostGlContextReady();
    /** Tab/viewport unfreeze: re-bake overlay that was skipped while paints were gated. */
    void ViewportPaintingResumed();

protected:
    void initializeGL() override;
    void paintGL() override;
    void resizeGL(int w, int h) override;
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
    void drawUnlitBatch(const MeshBatch& batch,
                        MeshBatch::Primitive primitive,
                        float line_width,
                        float alpha,
                        const ViewportMat4* model = nullptr);
    void drawUnlitPoints(const MeshBatch& batch,
                         float point_size,
                         float alpha,
                         const ViewportMat4& model);
    void drawTexturedBatch(const MeshBatch& batch,
                           unsigned int texture_id,
                           float alpha,
                           const ViewportMat4* model = nullptr);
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
    void drawGizmoMeshPass(const GizmoDrawMesh& mesh, const ViewportMat4& model, bool has_tris);
    /** Longest half-extent of the active gizmo target in grid units (0 = screen-constant). */
    float selectedObjectGizmoRadius() const;
    void syncGizmoScreenScale();
    void DrawAxes();
    void paintRoomGuideLabels(QPainter& painter,
                              const float modelview[16],
                              const float projection[16],
                              const int viewport[4]) const;
    void paintRotateReadout(QPainter& painter,
                            const float modelview[16],
                            const float projection[16],
                            const int viewport[4]) const;
    void paintGizmoModeToast(QPainter& painter) const;
    int viewportFramebufferWidth(int logical_w) const;
    int viewportFramebufferHeight(int logical_h) const;
    void paintViewportText2D();
    bool ensureGlCurrent() const;
    ViewportFrame BuildViewportFrame() const;
    void syncPickMatricesFromFrame(const ViewportFrame& frame);
    /** Rebuild pick caches from CPU matrices (no glGet). */
    void computePickMatricesFallback();
    /** Camera view only (no room turntable) — pan/orbit axes. */
    void loadPickMatrices(float modelview[16], float projection[16], int viewport[4]);
    /** Same modelview used to draw controllers/planes/gizmo (view * turntable). */
    void loadScenePickMatrices(float modelview[16], float projection[16], int viewport[4]);
    void loadPickViewport(int viewport[4]);
    void paintGlScene();
    void sealOpaqueAlpha();
    void prepareForQtPainterInPaintGl();
    void initViewportShaderPrograms();
    void destroyViewportGlResources();
    void abandonViewportGlHandles();
    struct ControllerDrawCache;
    size_t populateLedDrawBuffers(ControllerTransform* ctrl, const ControllerDrawCache& cache);
    ControllerDrawCache& controllerDrawCache(ControllerTransform* ctrl, int selection_state);
    void RebuildFloorGridCache(const GridExtents& extents);
    void RebuildRoomShellCache(const GridExtents& extents);
    void DrawControllers();
    void DrawLEDs(ControllerTransform* ctrl, const ViewportMat4& model, const ControllerDrawCache& cache);
    void DrawUserFigure();
    void DrawRoomBoundary();
    void DrawRoomGridOverlay();
    void getRoomGridOverlayExtents(float& min_x, float& max_x, float& min_y, float& max_y, float& min_z, float& max_z) const;
    void GetRoomGridOverlayDimensions(int* out_nx, int* out_ny, int* out_nz) const;
    void GetRoomGridOverlaySamplePosition(int ix, int iy, int iz, float& x, float& y, float& z) const;
    void DrawDisplayPlanes();
    void DrawSceneProps();
    void DrawLightBlockerLayers();
    void UpdateDisplayPlaneTextures();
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
    std::vector<float>                      room_grid_overlay_positions;
    std::vector<float>                      room_grid_overlay_interleaved_;
    int                                     room_grid_overlay_last_nx;
    int                                     room_grid_overlay_last_ny;
    int                                     room_grid_overlay_last_nz;
    int                                     room_grid_overlay_last_step;
    float                                   room_grid_overlay_last_ext_[6] = {}; /* extents the lattice was built for */
    bool                                    room_grid_overlay_use_bounds;
    float                                   room_grid_overlay_min_x, room_grid_overlay_max_x;
    float                                   room_grid_overlay_min_y, room_grid_overlay_max_y;
    float                                   room_grid_overlay_min_z, room_grid_overlay_max_z;
    struct DisplayPlaneTexUploadState
    {
        std::uint64_t frame_id = 0;
        int width = 0;
        int height = 0;
    };
    /* Three textures per screen, used in turn (like the overlay textures): a new screen frame
       never goes into the texture the GPU may still be drawing from. */
    static constexpr int kDisplayPlaneTexTurns = 3;
    struct DisplayPlaneTexSet
    {
        GLuint tex[kDisplayPlaneTexTurns] = {};
        int width[kDisplayPlaneTexTurns] = {};
        int height[kDisplayPlaneTexTurns] = {};
        int turn = 0;
    };
    void deleteDisplayPlaneTexSet(DisplayPlaneTexSet& set);
    std::map<std::string, DisplayPlaneTexSet> display_plane_textures;
    std::map<std::string, DisplayPlaneTexUploadState> display_plane_tex_upload_state;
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
    /** Captured during paintGlScene before QPainter — pick must match drawn pixels. */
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
    int     room_grid_overlay_uploaded_lit_ = -1; /* lattice colour last uploaded (-1 = none) */
    /* UpdateColors (the effect loop, every frame) redraws at most this often; the last frame is
       always drawn. Interaction redraws (update()) are not limited. */
    static constexpr qint64 kColorsRedrawGapMs = 33;
    qint64  colors_redraw_last_ms_ = 0;
    bool    colors_redraw_pending_ = false;

    GlProgram gl_prog_unlit_color_;
    GlProgram gl_prog_unlit_point_;
    GlProgram gl_prog_volume_atlas_point_;
    GlProgram gl_prog_real_light_point_;
    int   room_grid_overlay_mode_ = 0;
    float real_light_reach_mm_ = 600.0f;
    float room_exposure_ = 1.0f;
    /* Three light textures used in turn (like the overlay textures): a refill never goes into
       the one the GPU may still be drawing from. */
    static constexpr int kRealLightTexTurns = 3;
    unsigned int real_light_tex_[kRealLightTexTurns] = {};
    int real_light_tex_rows_[kRealLightTexTurns] = {};
    int real_light_turn_ = 0;
    std::vector<float> real_light_texels_;
    std::vector<float> real_light_uploaded_; /* what real_light_tex_[real_light_turn_] holds */
    /** Cluster every lit LED into at most a few hundred lights; returns the light count. */
    int buildRealLightTexels(float reach_units);
    /** Real light pass over the room-grid points (room_grid_overlay_batch_ already uploaded). */
    void drawRealLightOverlay();
    /** Push KindScreenMirror per-plane uniforms (u_sm_*) for the bound overlay program. */
    void UploadScreenMirrorOverlayUniforms(const GpuRoomGridOverlayLayer& layer);
    std::vector<GpuRoomGridOverlayLayer> gpu_room_grid_overlay_layers_;
    /** Viewport-owned overlay uploads only (not borrowed SpatialOverlayHandoff ids). */
    struct OverlayTexSlot
    {
        unsigned int id = 0;
        int w = 0;
        int h = 0;
        unsigned int internal_format = 0;
    };
    /* Three textures per slot, used in turn (slot * kOverlayTexTurns + turn): an upload never
       goes into the texture the GPU may still be drawing from, which made the driver wait for
       the GPU (tens of ms per redraw while a game keeps it busy). */
    static constexpr size_t              kOverlayTexTurns = 3;
    std::vector<OverlayTexSlot>          overlay_tex_pool_;
    size_t                               overlay_tex_turn_ = 0;
    std::vector<GpuRoomGridOverlayLayer> pending_overlay_layers_;
    bool                                 overlay_layers_dirty_ = false;
    GlProgram gl_prog_textured_unlit_;
    bool      viewport_shader_programs_ok_ = false;
    MeshBatch floor_fill_batch_;
    MeshBatch floor_grid_batch_;
    MeshBatch floor_border_batch_;
    MeshBatch room_sel_lines_batch_;
    MeshBatch room_sel_fill_batch_;
    MeshBatch axes_lines_batch_;
    MeshBatch axes_heads_batch_;
    MeshBatch room_boundary_batch_;
    MeshBatch room_walls_batch_;
    MeshBatch controller_faces_batch_;
    MeshBatch controller_edges_batch_;
    MeshBatch controller_leds_batch_;
    MeshBatch controller_indicator_batch_;

    /* Per device: box, outline, top marker and LED sample positions, rebuilt only when its layout
       or selection changes (they were rebuilt and re-uploaded for every device on every redraw;
       per frame only the LED colours change). */
    struct ControllerDrawCache
    {
        std::uint64_t key = 0;
        int selection_state = -1;
        Vector3D min_bounds{};
        Vector3D max_bounds{};
        std::vector<ControllerLayout3D::ViewportStripDrawSample> strip_samples;
        std::unique_ptr<MeshBatch> faces;
        std::unique_ptr<MeshBatch> edges;
        std::unique_ptr<MeshBatch> indicator;
        std::unique_ptr<MeshBatch> leds;
        float face_alpha = 0.10f;
        float edge_width = 1.25f;
    };
    std::map<const ControllerTransform*, ControllerDrawCache> controller_draw_cache_;
    void releaseControllerDrawCache(bool gl_alive);
    MeshBatch room_grid_overlay_batch_;
    MeshBatch display_plane_batch_;
    MeshBatch scene_prop_faces_batch_;
    MeshBatch scene_prop_edges_batch_;
    struct ScenePropMeshGpu
    {
        std::unique_ptr<MeshBatch> batch;
        unsigned int version = 0;
    };
    std::map<int, ScenePropMeshGpu> scene_prop_mesh_gpu_; /* imported models, one GPU buffer each */
    std::vector<MeshBatch> gizmo_line_batches_; /* one per line width in the gizmo mesh */
    MeshBatch gizmo_tris_batch_;
    MeshBatch effect_volume_lines_batch_;
    float     room_boundary_cached_max_x_ = -1.0f;
    float     room_boundary_cached_max_y_ = -1.0f;
    float     room_boundary_cached_max_z_ = -1.0f;

    float   cached_floor_grid_max_x;
    float   cached_floor_grid_max_z;
    std::vector<float> cached_floor_grid_interleaved_;
    std::vector<float> led_draw_interleaved_;
};

#endif
