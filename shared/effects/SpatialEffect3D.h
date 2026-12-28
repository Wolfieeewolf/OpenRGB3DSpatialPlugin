// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SPATIALEFFECT3D_H
#define SPATIALEFFECT3D_H

#include <QWidget>
#include <QLabel>
#include <QSlider>
#include <QComboBox>
#include <QHBoxLayout>
#include <QPushButton>

#include <QString>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

#include "Colors.h"
#include "LEDPosition3D.h"
#include "SpatialEffectTypes.h"
#include "GridSpaceUtils.h"
#include "LightSmoothing.h"
#include "SpatialRoom/SpatialRoomTypes.h"
#include "RoomSpatialLightingUi.h"
#include "EffectStratumBlend.h"
#include "FollowMusic.h"
#include "gpu/GpuField.h"
#include "StripPatternSurface.h"
#include <nlohmann/json.hpp>

namespace EffectLayer { class Lights; }
struct ControllerTransform;
class StratumBandPanel;
class StripKernelColormapPanel;

struct GridContext3D
{
    float min_x, max_x;
    float min_y, max_y;
    float min_z, max_z;
    float width, height, depth;
    float center_x, center_y, center_z;
    float grid_scale_mm;

    /** What the Spatial Anchors "Middle of the room", "Middle of my lights" and "Middle of this layer's
     *  lights" mean here; the middle until set. */
    Vector3D room_centre;
    Vector3D mapped_lights;
    Vector3D zone_centre;

    /** Places of the lights this is for, spread evenly over all of them, so that effects can go where the
     *  lights are. Empty: not known. */
    static constexpr std::size_t kLightSpots = 32;
    std::vector<Vector3D> light_spots;
    /** How fine a pattern those lights can show: 1 for a keyboard or a strip, less when there are few. */
    float light_fineness = 1.0f;

    float Longest() const { return std::max({width, height, depth}); }

    /** Which running frame this is. 0, or kPreviewSequence and up: a single preview picture. */
    uint64_t render_sequence = 0;
    static constexpr uint64_t kPreviewSequence = 1ULL << 62;
    bool IsPreview() const { return render_sequence == 0 || render_sequence >= kPreviewSequence; }

    GridContext3D(float minX,
                  float maxX,
                  float minY,
                  float maxY,
                  float minZ,
                  float maxZ,
                  float scale_mm = DEFAULT_GRID_SCALE_MM)
        : min_x(minX), max_x(maxX),
          min_y(minY), max_y(maxY),
          min_z(minZ), max_z(maxZ),
          grid_scale_mm(scale_mm)
    {
        width = max_x - min_x;
        height = max_y - min_y;
        depth = max_z - min_z;

        center_x = (min_x + max_x) / 2.0f;
        center_y = (min_y + max_y) / 2.0f;
        center_z = (min_z + max_z) / 2.0f;
        room_centre = mapped_lights = zone_centre = {center_x, center_y, center_z};
    }
};

struct EffectGridAxisHalfExtents
{
    float hw;
    float hh;
    float hd;
};

/** Half-extents for origin-local GPU UV: each axis reaches the farther face of the grid, times Scale
 *  (how much of it the effect fills). */
inline EffectGridAxisHalfExtents MakeEffectGpuAtlasHalfExtents(const GridContext3D& grid,
                                                              const Vector3D& origin,
                                                              float normalized_scale)
{
    const float s = std::max(0.05f, normalized_scale);
    float hw = std::max(std::fabs(origin.x - grid.min_x), std::fabs(origin.x - grid.max_x)) * s;
    float hh = std::max(std::fabs(origin.y - grid.min_y), std::fabs(origin.y - grid.max_y)) * s;
    float hd = std::max(std::fabs(origin.z - grid.min_z), std::fabs(origin.z - grid.max_z)) * s;
    if(hw < 1e-6f)
    {
        hw = 1.0f;
    }
    if(hh < 1e-6f)
    {
        hh = 1.0f;
    }
    if(hd < 1e-6f)
    {
        hd = 1.0f;
    }
    return {hw, hh, hd};
}

/** The Sampling slider: snaps a point to a coarser lattice (resolution_pct < 100). */
void ApplySpatialSamplingQuantization(float& x, float& y, float& z,
                                      const GridContext3D& grid,
                                      unsigned int resolution_pct);

/* --- Spatial coordinate contract (single source of truth) ---
 *
 * ROOM UV — RoomPlace, worldToP01 in resources/shaders/layers/layer.glsl:
 *   Maps world position into the active GridContext3D AABB [0,1]^3 (front-left floor = 0,0,0 →
 *   right / ceiling / back = 1,1,1). Target zone bounds change that AABB. Only for looks of the
 *   walls, floor and ceiling (Surface Ambient): `sample: room`. The Scale box still cuts them off.
 *
 * ORIGIN-LOCAL UV — VolumePlace for the lights, FillOverlayVolumeFrame + worldToP01 for the shaders:
 *   Relative to GetEffectOriginGrid(); 0.5 = Spatial Anchor hub. X→right, Y→up, Z→back.
 *   Half-extents are origin → farthest *active grid* face, multiplied by Scale (occupancy in the
 *   room; 100% Scale = 1.0) and per-axis Effect scale; gizmo rotation and shear on top. What is
 *   outside that box, or the volume shape in it, is unlit — do not clamp onto its faces (that is
 *   the four-quadrant artifact). Size is feature size (ring width, etc.) via u_params, not
 *   occupancy. Patterns use the same box, so their bands track the look.
 *   Action RoomBox field clips have no effect instance: EffectGpuAtlasUvFromGrid /
 *   SampleGpuVolumeOriginLocal01 around the clip origin, with clip size as Scale — see
 *   Action::RoomGridFieldUv.
 *
 * HEIGHT BANDS — resources/shaders/layers/bands.glsl:
 *   Room Y with the anchor at 0.5 (floor / middle / ceiling).
 *
 * Anchor resolution: GetEffectOriginGrid(grid) only. Target zone bounds change grid, not a
 * second origin path. Do not reintroduce room-UV origin packing for GPU volumes.
 * REF_MODE_LED_CENTROID ("Mapped lights") = baked equal-weight centre of controllers (fixed
 * hub like room box / world origin). Tightens focus onto desk clusters in a large room;
 * does not chase devices while they move through the field.
 *
 * --- Slider feel (shared by every effect) ---
 * Defaults: Speed / Frequency / Detail = 0 (no motion, no flashing).
 *   Size 100 = 100% feature size. Scale 100 = 100% occupancy.
 * Speed 0–200: GetMotionHz(). 0 stops all time-based motion. 100 ≈ 0.42 Hz,
 *   200 ≈ 1.06 Hz. CalculateProgress(t) is elapsed cycles (t * GetMotionHz).
 *   Do not add constant floors (0.02/0.05/0.35) that keep animating at Speed 0.
 * Frequency 0–200: GetColorCycleHz() for hue/palette scroll (~0.11 Hz at 100).
 *   Frequency 0 stops hue cycling. GetNormalizedFrequency() for spatial density.
 * Size 0–200: GetNormalizedSize() is 1.0 at 100 (feature size, not occupancy).
 * Scale 1–200: occupancy only. 100 = fill the grid from the Spatial Anchor.
 *   Never mix Scale into Size/zoom/tile math.
 */

/** Unit UV along a grid axis; not clamped — anchors may sit outside the LED AABB. */
inline float GridAxisToUnitUnclamped(float value, float min_v, float max_v)
{
    float range = max_v - min_v;
    if(range <= 1e-5f)
    {
        return 0.5f;
    }
    return (value - min_v) / range;
}

/** Canonical origin-local atlas UV. Grid X=right, Y=up, Z=back. No axis flips.
 *  Inverse in GLSL: `l = p01 * 2.0 - 1.0; pos = l * vec3(hw,hh,hd)` (offset from anchor).
 *  Unclamped so wave origins / samples outside occupancy stay in the same space. */
inline void EffectGpuAtlasUvFromGrid(float x, float y, float z,
                                     const Vector3D& origin,
                                     const EffectGridAxisHalfExtents& e,
                                     float* u, float* v, float* w)
{
    const float hw = std::max(e.hw, 1e-5f);
    const float hh = std::max(e.hh, 1e-5f);
    const float hd = std::max(e.hd, 1e-5f);
    *u = 0.5f + 0.5f * (x - origin.x) / hw;
    *v = 0.5f + 0.5f * (y - origin.y) / hh;
    *w = 0.5f + 0.5f * (z - origin.z) / hd;
}

/** Canonical GPU volume atlas lookup. Pair with GLSL `l = p01 * 2.0 - 1.0`.
 *  Returns false outside the scaled effect box — leave those LEDs unlit. */
inline bool SampleGpuVolumeOriginLocal01(float x, float y, float z,
                                         const GridContext3D& grid,
                                         const Vector3D& origin,
                                         float normalized_scale,
                                         float* c1, float* c2, float* c3)
{
    EffectGridAxisHalfExtents e = MakeEffectGpuAtlasHalfExtents(grid, origin, normalized_scale);
    float u = 0.0f, v = 0.0f, w = 0.0f;
    EffectGpuAtlasUvFromGrid(x, y, z, origin, e, &u, &v, &w);
    constexpr float kEps = 1e-4f;
    if(u < -kEps || u > 1.0f + kEps || v < -kEps || v > 1.0f + kEps || w < -kEps || w > 1.0f + kEps)
    {
        return false;
    }
    *c1 = std::max(0.0f, std::min(1.0f, u));
    *c2 = std::max(0.0f, std::min(1.0f, v));
    *c3 = std::max(0.0f, std::min(1.0f, w));
    return true;
}

inline float EffectGridMedianOfHalfExtents(const EffectGridAxisHalfExtents& e)
{
    float extents[3] = {e.hw, e.hh, e.hd};
    std::sort(extents, extents + 3);
    const float med = extents[1];
    const float max_e = extents[2];
    constexpr float kDominantAxisFraction = 0.2f;
    return std::max(med, kDominantAxisFraction * max_e);
}

struct EffectInfo3D
{
    const char* effect_name;
    const char* category;

    bool show_speed_control = true;
    bool show_brightness_control = true;
    bool show_frequency_control = true;
    bool show_detail_control = true;
    bool show_size_control = true;
    bool show_fps_control = true;
    bool show_color_controls = true;
    bool show_surface_control = true;
    bool show_path_axis_control = false;
    bool show_thickness_control = false;
    bool show_edge_fade_control = false;
    bool show_count_control = false;
    bool show_plane_control = false;
    bool show_room_layout_control = false;
    bool show_room_output_control = true;
    bool supports_height_bands = false;
    /** The effect knows where it starts (a screen, a key): the stack's Spatial Anchor leaves it alone. */
    bool keeps_own_origin = false;
    /** Has the Music card: Follow music. */
    bool can_follow_music = false;
};

class SpatialEffect3D;

namespace MinecraftGame {
void ApplyFabricGameEffectChrome(SpatialEffect3D* effect);
}

class SpatialEffect3D : public QWidget
{
    Q_OBJECT

public:
    enum EffectBoundsMode
    {
        BOUNDS_MODE_GLOBAL = 0,
        BOUNDS_MODE_TARGET_ZONE = 1,
        BOUNDS_MODE_LIGHTS = 2 /* automatic: round the lights it is for, tuned to how close together they are */
    };

    /** Hard volume shape for occupancy clip + gizmo wireframe (tight fit, no exterior buffer). */
    enum EffectVolumeShape
    {
        VOLUME_SHAPE_BOX = 0,
        VOLUME_SHAPE_SPHERE = 1,
        VOLUME_SHAPE_CYLINDER = 2,
        VOLUME_SHAPE_CONE = 3,
        VOLUME_SHAPE_TETRA = 4
    };

    explicit SpatialEffect3D(QWidget* parent = nullptr);
    virtual ~SpatialEffect3D();

    virtual EffectInfo3D GetEffectInfo() const = 0;
    virtual void SetupCustomUI(QWidget* parent) = 0;
    /** The lights one effect colours in one frame. */
    struct LightSet
    {
        struct Light
        {
            const ControllerTransform* device = nullptr;
            int                        index  = 0; /* on the device, of */
            int                        count  = 0;
        };
        std::vector<float> points; /* x, y, z each, where the effect samples */
        std::vector<Light> lights;
    };
    /** The lights are drawn on the GPU, all at once, by the same shader that draws the effect's layer on
     *  the room grid (TryFillGpuRoomGridOverlayLayer). */
    /** Ask for this frame's colour of every light. All layers ask before the first one takes, so
     *  that they share one trip to the GPU. canvas: the lights of a relay's emitters on their own
     *  canvas, a second set in the same frame. */
    virtual void AskLights(const LightSet& set, float time, const GridContext3D& grid, bool canvas);
    /** The colours of the set that was asked for last. */
    virtual std::vector<RGBColor> TakeLights(const LightSet& set, bool canvas);

    /** Before the rest of a frame. */
    void StartFrame(float time, const GridContext3D& grid) { follow_music_.Next(time, grid.IsPreview()); }
    /** The effect's own time in this frame, for everything below that takes one. */
    float FrameTime(float time) const { return follow_music_.Time(time); }
    bool FollowsMusic() const { return follow_music_.on; }

    /** Once-per-frame GPU field prepare (program bind / uniforms for true point eval). */
    virtual void PrepareGpuFields(float /*time_sec*/, const GridContext3D& /*grid*/) {}

    /** Fill the shared overlay frame (anchor, rotation, shear, per-axis half-extents, shape,
        room box, brightness), so that every engine's layer lies in the same box. Call from TryFillGpuRoomGridOverlayLayer. */
    void FillOverlayVolumeFrame(struct GpuRoomGridOverlayLayer& out, const GridContext3D& grid);

    /** GPU room-grid overlay layer (atlas + world→p01 + finish). Default: unsupported. */
    virtual bool TryFillGpuRoomGridOverlayLayer(struct GpuRoomGridOverlayLayer& /*out*/,
                                                const GridContext3D& /*grid*/,
                                                float /*time_sec*/)
    {
        return false;
    }

    /** The Sampling slider: where the effect looks for a light that is here. */
    void SnapToSampling(float& x, float& y, float& z, const GridContext3D& grid) const;
    virtual bool UsesSpatialSamplingQuantization() const { return true; }

    void CreateCommonEffectControls(QWidget* parent);
    void MountSettingsUi(QWidget* parent, SpatialEffectSettingsLayout layout);
    virtual void ApplyControlVisibility();

    virtual void SetSpeed(unsigned int speed) { effect_speed = speed; }
    unsigned int GetSpeed() const { return effect_speed; }
    unsigned int GetTargetFPS() const { return effect_fps; }

    void SetBrightness(unsigned int brightness) { effect_brightness = brightness; }
    unsigned int GetBrightness() const { return effect_brightness; }

    void SetColors(const std::vector<RGBColor>& colors);
    const std::vector<RGBColor>& GetColors() const { return colors; }
    bool GetRainbowMode() const { return color_source_ == ColorSourceRainbow; }

    /** Color source: Look (authored), Custom (user stops), Rainbow. */
    enum ColorSource : int { ColorSourceLook = 0, ColorSourceCustom = 1, ColorSourceRainbow = 2 };
    void SetColorSource(int source);
    int GetColorSource() const { return color_source_; }
    /** Material style: 0 = Flat/Basic, 1 = Rich/Masterpiece. Both stay first-class. */
    void SetMaterialRich(int rich);
    int GetMaterialRich() const { return material_rich_; }
    void SetColorHueShiftDeg(float deg);
    float GetColorHueShiftDeg() const { return color_hue_shift_deg_; }
    void SetColorSatMul(float mul);
    float GetColorSatMul() const { return color_sat_mul_; }
    /** Snapshot authored Look stops (FolderVolume colors: / effect defaults). */
    void SetLookColors(const std::vector<RGBColor>& look);
    void ResetColorsToLook();
    /** Palette for finish packing — Look/Custom stops; empty when Rainbow. */
    std::vector<RGBColor> GetFinishPaletteColors() const;
    /** Rich Custom: densify thin stop lists for smoother ramp sampling. Flat uses stops as-is. */
    static void EnrichPaletteForRich(std::vector<RGBColor>& stops, int target_stops = 6);

    void SetFrequency(unsigned int frequency);
    void SetDetail(unsigned int detail);
    float GetScaledDetail() const;
    unsigned int GetSmoothing() const { return effect_smoothing; }
    unsigned int GetSamplingResolution() const { return effect_sampling_resolution; }
    unsigned int CombineMediaSampling(unsigned int local_detail_percent) const;

    void SetReferenceMode(ReferenceMode mode) { reference_mode = mode; }
    int GetPathAxis() const { return effect_path_axis; }
    int GetBandThickness() const { return (int)effect_band_thickness; }
    int GetEdgeFade() const { return (int)effect_edge_fade; }
    int GetInstanceCount() const { return (int)effect_instance_count; }
    int GetPlane() const { return effect_plane; }
    int GetRoomLayout() const { return GetEffectInfo().show_room_layout_control ? effect_room_layout : 0; }
    int GetSurfaceMask() const { return effect_surface_mask; }
    void SetSurfaceMaskFlag(int flag, bool enabled);
    Vector3D GetReferencePointGrid(const GridContext3D& grid) const;
    virtual bool IsPointOnActiveSurface(float x, float y, float z, const GridContext3D& grid) const;
    ReferenceMode GetReferenceMode() const { return reference_mode; }
    void SetCustomReferencePoint(const Vector3D& point) { custom_reference_point = point; }

    /** Moves Brightness (and Speed, when the effect uses it) out of "Motion and pattern" into a
        new widget for the top of the layer card. Hides that section if nothing else is left in it.
        Returns nullptr when the effect has no shared controls. */
    QWidget* TakeQuickControls(QWidget* parent);

    /** Short state for the layer card's chip ("Mod linked", "Capturing"). level: 0 off, 1 active,
        2 warning, 3 error (PluginTheme::Status). Empty text: the card shows Running / Stopped.
        While nothing plays the card adds "not started" to an active one. */
    virtual QString CardStatusText(int& level) const { level = 0; return QString(); }

    QWidget* GetCustomSettingsHost() const { return custom_effect_settings_host; }

    int GetStratumLayoutMode() const { return effect_stratum_layout_mode; }
    const EffectStratumBlend::BandTuningPct& GetStratumTuning() const { return effect_stratum_tuning_; }

    bool UseEffectStripColormap() const { return effect_strip_cmap_on; }
    int GetEffectStripColormapKernel() const { return effect_strip_cmap_kernel; }
    float GetEffectStripColormapRepeats() const { return effect_strip_cmap_rep; }
    int GetEffectStripColormapUnfold() const { return effect_strip_cmap_unfold; }
    float GetEffectStripColormapDirectionDeg() const { return effect_strip_cmap_dir; }
    /** 0 = Pattern palette, 1 = Effect Look/Custom/Rainbow (+ Hue/Sat + Flat/Rich). */
    int GetEffectStripColormapColorFrom() const { return effect_strip_cmap_color_from_; }
    bool UseEffectStripColormapEffectColors() const
    {
        return effect_strip_cmap_on && effect_strip_cmap_color_from_ != 0;
    }

    /** Once a frame: the pattern's kernel, while "Pattern" is what colours the effect. */
    void PreparePattern(float time_sec, const GridContext3D& grid);
    /** Room grid: the pattern as a picture of the effect's box, for a layer with pattern_on. */
    void AddPatternPicture(struct GpuRoomGridOverlayLayer& layer, bool exact);

    float GetRotationYaw() const { return effect_rotation_yaw; }
    float GetRotationPitch() const { return effect_rotation_pitch; }
    float GetRotationRoll() const { return effect_rotation_roll; }
    void SetRotationDegrees(float yaw_deg, float pitch_deg, float roll_deg)
    {
        effect_rotation_yaw = yaw_deg;
        effect_rotation_pitch = pitch_deg;
        effect_rotation_roll = roll_deg;
    }

    void SetAxisScalePercents(unsigned int sx, unsigned int sy, unsigned int sz)
    {
        effect_scale_x = std::clamp(sx, 1u, 400u);
        effect_scale_y = std::clamp(sy, 1u, 400u);
        effect_scale_z = std::clamp(sz, 1u, 400u);
    }

    void SetOffsetPercents(int ox, int oy, int oz)
    {
        effect_offset_x = std::clamp(ox, -100, 100);
        effect_offset_y = std::clamp(oy, -100, 100);
        effect_offset_z = std::clamp(oz, -100, 100);
    }

    void SetOccupancyScalePercent(unsigned int pct)
    {
        effect_scale = std::clamp(pct, 1u, 200u);
    }

    float GetShearXY() const { return effect_shear_xy; }
    float GetShearXZ() const { return effect_shear_xz; }
    float GetShearYZ() const { return effect_shear_yz; }
    void SetShear(float xy, float xz, float yz)
    {
        effect_shear_xy = std::clamp(xy, -2.0f, 2.0f);
        effect_shear_xz = std::clamp(xz, -2.0f, 2.0f);
        effect_shear_yz = std::clamp(yz, -2.0f, 2.0f);
    }

    RGBColor PostProcessColorGrid(RGBColor color) const;
    /** The room grid's share of the same: Output and Surfaces. */
    void FillOverlayOutput(GpuRoomGridOverlayLayer& out, const GridContext3D& grid) const;
    float OutputGain() const;
    float OutputGamma() const;

    Vector3D GetEffectOriginGrid(const GridContext3D& grid) const;

    SpatialRoom::SpatialRoomOutputRole GetRoomOutputRole() const { return effect_room_output_role_; }
    const std::vector<int>& roomEmitterControllerIndices() const { return effect_emitter_controller_indices_; }
    void setRoomEmitterControllerIndex(int index, bool enabled);
    void setRoomReceiverControllerIndex(int index, bool enabled);
    bool isRoomEmitterController(int index) const;
    bool isRoomReceiverController(int index) const;
    /** A device left the scene: the ones after it moved up. */
    void ControllerErased(int index);
    bool appliesRoomOutputToController(int controller_index) const;
    const RoomSpatialLightingUi::RoomSpatialLightParams& roomRelayParams() const { return effect_room_relay_params_; }

    bool UseZoneGrid() const { return effect_bounds_mode == (int)BOUNDS_MODE_TARGET_ZONE; }
    /** A box the user drew in the room stays where it is. */
    bool UseLightsGrid() const
    {
        return effect_bounds_mode == (int)BOUNDS_MODE_LIGHTS && !effect_volume_tools_unlocked && !HasVolumeWorldOrigin();
    }
    int GetEffectBoundsMode() const { return effect_bounds_mode; }
    void SetEffectBoundsMode(int mode) { effect_bounds_mode = std::clamp(mode, (int)BOUNDS_MODE_GLOBAL, (int)BOUNDS_MODE_LIGHTS); }

    int GetVolumeShape() const { return effect_volume_shape; }
    void SetVolumeShape(int shape)
    {
        effect_volume_shape = std::clamp(shape, (int)VOLUME_SHAPE_BOX, (int)VOLUME_SHAPE_TETRA);
    }

    /**
     * When false (default), volume placement tools stay locked: standard fill-grid
     * feel, geometry rotation sliders still work, shear/custom shapes ignored for eval.
     * When true, gizmo TRS/shear/shape are live.
     */
    bool GetVolumeToolsUnlocked() const { return effect_volume_tools_unlocked; }
    void SetVolumeToolsUnlocked(bool unlocked)
    {
        effect_volume_tools_unlocked = unlocked;
        if(!unlocked)
        {
            effect_volume_world_origin_valid_ = false;
        }
    }

    /** Absolute gizmo origin while volume tools are unlocked (ignores anchor+offset fight). */
    void SetVolumeWorldOrigin(float x, float y, float z)
    {
        effect_volume_world_origin_ = {x, y, z};
        effect_volume_world_origin_valid_ = true;
    }
    /** Drop baked gizmo origin so the next SeedUnlocked / FromEffect follows Spatial Anchor again. */
    void ClearVolumeWorldOrigin()
    {
        effect_volume_world_origin_valid_ = false;
    }
    bool HasVolumeWorldOrigin() const
    {
        return effect_volume_tools_unlocked && effect_volume_world_origin_valid_;
    }

    /** Half-extents matching the gizmo OBB / volume clip (grid units). */
    void GetVolumeHalfExtents(const GridContext3D& grid, float& hx, float& hy, float& hz) const;

    virtual nlohmann::json SaveSettings() const;
    virtual void LoadSettings(const nlohmann::json& settings);
    /** LoadSettings for saved data: a damaged value is skipped and the rest still loads, never throws. */
    void ApplySavedSettings(const nlohmann::json& settings);

    void RefreshRoomOutputControllerLists();
    void ConnectStackRoomOutputPanel(class EffectRoomOutputPanel* panel,
                                     const std::function<void()>& on_changed,
                                     const std::function<QString(int)>& transform_label = {});
    void DisconnectStackRoomOutputPanel();

signals:
    void ParametersChanged();

protected:
    /** For AskLights: the layer the lights show. Default: the room grid's. */
    virtual bool FillLightsLayer(struct GpuRoomGridOverlayLayer& out, const GridContext3D& grid, float time_sec)
    {
        return TryFillGpuRoomGridOverlayLayer(out, grid, time_sec);
    }
    /** For AskLights: four numbers about each light for the shader (LIGHT_OR in layer.glsl), if it
     *  wants any. */
    virtual std::vector<float> DescribeLights(const LightSet& /*set*/, const GridContext3D& /*grid*/, float /*time_sec*/)
    {
        return {};
    }
    /** A layer's shader at a set of lights. Each `slot` is an answer of its own; nothing asked, or
     *  not possible: empty. */
    void AskLayerAtLights(const struct GpuRoomGridOverlayLayer& layer, const std::vector<float>& points,
                          const std::vector<float>& about, int slot);
    QByteArray TakeLayerAtLights(int slot);

    void SetControlGroupVisibility(QSlider* slider, const QString& label_text, bool visible);
    /** Show or hide one shared control by its `global:` name (detail, size, thickness, edge, count, path, plane). */
    void ShowCommonControl(const std::string& name, bool visible);
    void RefreshAdvancedSectionVisibility();

    friend void MinecraftGame::ApplyFabricGameEffectChrome(SpatialEffect3D* effect);

    QWidget*            effect_controls_group = nullptr;
    QWidget*            custom_effect_settings_host = nullptr;
    QSlider*            speed_slider = nullptr;
    QSlider*            brightness_slider = nullptr;
    QSlider*            frequency_slider = nullptr;
    QSlider*            thickness_slider = nullptr;
    QSlider*            edge_fade_slider = nullptr;
    QSlider*            count_slider = nullptr;
    QSlider*            detail_slider = nullptr;
    QSlider*            size_slider = nullptr;
    QSlider*            fps_slider = nullptr;

    QSlider*            intensity_slider = nullptr;
    QSlider*            sharpness_slider = nullptr;
    QSlider*            smoothing_slider = nullptr;
    QSlider*            sampling_resolution_slider = nullptr;

    QWidget*            color_controls_group = nullptr;
    QWidget*            color_pattern_settings_host = nullptr;
    QWidget*            band_modulation_settings_host = nullptr;
    QComboBox*          color_source_combo = nullptr;
    QComboBox*          color_style_combo = nullptr;
    QPushButton*        reset_look_button = nullptr;
    class EffectDoubleSliderRow* color_hue_row_ = nullptr;
    class EffectDoubleSliderRow* color_sat_row_ = nullptr;

    QWidget*            colour_block_widget_ = nullptr;
    QLabel*             colour_section_caption_ = nullptr;
    QWidget*            color_buttons_widget = nullptr;
    QHBoxLayout*        color_buttons_layout = nullptr;
    QWidget*            hue_palette_widget_ = nullptr;
    QHBoxLayout*        hue_palette_layout_ = nullptr;
    QPushButton*        add_color_button = nullptr;
    QPushButton*        remove_color_button = nullptr;
    std::vector<QPushButton*> color_buttons;
    std::vector<QPushButton*> hue_palette_buttons_;
    std::vector<RGBColor> colors{COLOR_RED, COLOR_BLUE};
    std::vector<RGBColor> look_colors_;
    int                 color_source_ = ColorSourceCustom;
    int                 material_rich_ = 1; /* default Rich; Flat remains one click away */
    float               color_hue_shift_deg_ = 0.0f;
    float               color_sat_mul_ = 1.0f;

    FollowMusic         follow_music_;
    QWidget*            follow_music_section = nullptr;

    unsigned int        effect_speed = 0;
    unsigned int        effect_brightness = 100;
    unsigned int        effect_frequency = 0;
    unsigned int        effect_band_thickness = 15;
    unsigned int        effect_edge_fade = 0;
    unsigned int        effect_instance_count = 12;
    unsigned int        effect_detail = 0;
    unsigned int        effect_size = 100;
    unsigned int        effect_scale = 100;
    int                 effect_bounds_mode = (int)BOUNDS_MODE_GLOBAL;
    unsigned int        effect_fps = 30;
    unsigned int        effect_intensity = 100;
    unsigned int        effect_sharpness = 0;
    unsigned int        effect_smoothing = 0;
    LightSmoothing      light_smoothing_[2]; /* the room's lights and a relay's emitters */
    /* Where each light's samples start in what was asked for last, and their end. The same two sets. */
    std::vector<std::size_t> light_samples_[2];
    float               fineness_ = 1.0f; /* TuneToLights */
    unsigned int        effect_sampling_resolution = 100;
    unsigned int        effect_scale_x = 100;
    unsigned int        effect_scale_y = 100;
    unsigned int        effect_scale_z = 100;

    float               effect_rotation_yaw = 0.0f;
    float               effect_rotation_pitch = 0.0f;
    float               effect_rotation_roll = 0.0f;

    float               effect_shear_xy = 0.0f;
    float               effect_shear_xz = 0.0f;
    float               effect_shear_yz = 0.0f;
    int                 effect_volume_shape = (int)VOLUME_SHAPE_BOX;
    bool                effect_volume_tools_unlocked = false;
    Vector3D            effect_volume_world_origin_{};
    bool                effect_volume_world_origin_valid_ = false;

    int                 effect_path_axis = 1;
    int                 effect_plane = 1;
    int                 effect_room_layout = 0; /* RoomLayout::Mode */
    int                 effect_surface_mask = SURF_ALL;

    int                 effect_offset_x = 0;
    int                 effect_offset_y = 0;
    int                 effect_offset_z = 0;

    class EffectSurfacesPanel* surfaces_group = nullptr;
    QWidget*            surfaces_section = nullptr;
    QWidget*            output_shaping_section = nullptr;
    QWidget*            colors_patterns_section = nullptr;
    QWidget*            band_modulation_section = nullptr;
    QWidget*            effect_specific_section = nullptr;
    QWidget*            motion_section = nullptr;
    QWidget*            effect_advanced_section = nullptr;
    class EffectRoomOutputPanel* room_output_panel_ = nullptr;

    SpatialRoom::SpatialRoomOutputRole effect_room_output_role_ = SpatialRoom::SpatialRoomOutputRole::Direct;
    RoomSpatialLightingUi::RoomSpatialLightParams effect_room_relay_params_{};
    std::vector<int> effect_emitter_controller_indices_;
    std::vector<int> effect_receiver_controller_indices_;

    QComboBox*          path_axis_combo = nullptr;
    QComboBox*          plane_combo = nullptr;
    QComboBox*          room_layout_combo = nullptr;

    ReferenceMode       reference_mode = REF_MODE_BOX_CENTER;
    Vector3D            custom_reference_point = {0.0f, 0.0f, 0.0f};

    void AddWidgetToParent(QWidget* w, QWidget* container);
    QWidget* CustomSettingsPanelWidget() const;
    void SyncColorControlVisibilityForPatternMode();
    /** Live Hue/Sat preview strip — recolors with sliders; never mutates stored stops. */
    void RefreshHuePaletteSwatches();
    static RGBColor PreviewColorWithHueSat(RGBColor c, float hue_deg, float sat_mul);
    void EnsureHeightBandsPanel();
    void LoadEffectStratumSettings(const nlohmann::json& settings);
    void SaveEffectStratumSettings(nlohmann::json& j) const;
    void SyncEffectStratumPanelFromModel();
    void EnsureStripColormapPanel();
    void LoadEffectStripColormapSettings(const nlohmann::json& settings);
    void SaveEffectStripColormapSettings(nlohmann::json& j) const;
    void SyncEffectStripColormapPanelFromModel();

    int effect_stratum_layout_mode = 0;
    EffectStratumBlend::BandTuningPct effect_stratum_tuning_{};
    StratumBandPanel* effect_stratum_panel = nullptr;

    bool effect_strip_cmap_on = false;
    int effect_strip_cmap_kernel = 0;
    float effect_strip_cmap_rep = 4.0f;
    int effect_strip_cmap_unfold = StripPatternSurface::AroundWalls;
    float effect_strip_cmap_dir = 0.0f;
    int effect_strip_cmap_color_from_ = 0; /* 0 Pattern palette, 1 Effect colors */
    StripKernelColormapPanel* effect_strip_cmap_panel = nullptr;
    GpuField pattern_field_{GpuField::Kind::Volume};
    int pattern_field_kernel_ = -1; /* the one in it */

    RGBColor GetRainbowColor(float hue) const;
    RGBColor GetColorAtPosition(float position) const;
    /** Speed curve that drives motion: gentle 0..100 (0..~0.39), then steeper to 5x Speed 100
        at 200 (~1.96). Not clamped to 1 — use GetSpeed01() where a 0..1 range is required. */
    float GetNormalizedSpeed() const;
    /** Speed mapped to 0..1 for consumers that clamp (Reactive wave speed, the `motion` token). */
    float GetSpeed01() const;
    float GetNormalizedFrequency() const;
    /** Each frame, before Detail and Size are read: larger and simpler shapes where there are few lights. */
    void TuneToLights(const GridContext3D& grid) { fineness_ = UseLightsGrid() ? grid.light_fineness : 1.0f; }
    float GetNormalizedDetail() const;
    float GetNormalizedSize() const;
    float GetNormalizedScale() const;

    /** Speed slider → animation rate in cycles/sec. Speed 100 ≈ 0.42 Hz. */
    float GetMotionHz() const;
    /** GetMotionHz() at Speed 100 — the reference that makes GetMotionSeconds() real seconds. */
    static float MotionHzAtSpeed100();
    /** Shader `u_time` in every engine: Speed-scaled seconds. Equals wall-clock seconds at
        Speed 100, 0 at Speed 0, scales with GetMotionHz() in between (Shadertoy iTime). */
    float GetMotionSeconds(float time) const { return time * GetMotionHz() / MotionHzAtSpeed100(); }
    /** GetColorCycleHz() at Frequency 100. */
    static float ColorCycleHzAtFrequency100();
    /** Frequency-scaled seconds for hue/palette scroll: wall seconds at Frequency 100, 0 at 0. */
    float GetColorCycleSeconds(float time) const { return time * GetColorCycleHz() / ColorCycleHzAtFrequency100(); }
    /** Colors and patterns: which colours a pattern gives. The effect is the shape, the pattern is the
     *  colour. Leaves pattern_on false when no pattern is active. */
    void FillOverlayPattern(struct GpuRoomGridOverlayLayer& out) const;
    /** Height bands, for the kinds of layer that have them (layers/bands.glsl). */
    void FillOverlayBands(struct GpuRoomGridOverlayLayer& out, float time) const;
    /** Frequency slider → hue/palette cycle rate. Frequency 100 ≈ 0.11 Hz. */
    float GetColorCycleHz() const;
    /** Elapsed motion cycles: time * GetMotionHz(). */
    float CalculateProgress(float time) const;

    /** World-space delta from origin → volume-local (inverse rotation + unshear). */
    Vector3D VolumeWorldDeltaToLocal(float dx, float dy, float dz) const;
    /** The box's proportions, and where the lights and the room's corners are in it, for a field's shader. */
    void DescribeRoom(GpuField& field, const GridContext3D& grid, int room_layout) const;
    /** From the room to 0..1 in the effect's box (rotation, shear, half-extents). The box's shape, and so
     *  what is outside it, is up to layer.glsl. */
    GpuField::Place VolumePlace(const GridContext3D& grid) const;
    static Vector3D PlaceOf(const GpuField::Place& place, const Vector3D& p);
    /** From the room to 0..1 in the room: front-left floor is 0. */
    static GpuField::Place RoomPlace(const GridContext3D& grid);

private slots:
    void OnParameterChanged();
    void OnColorSourceChanged();
    void OnColorStyleChanged();
    void OnResetLookClicked();
    void SyncColorSourceUi();
    void ShowColorsContextMenu(const QPoint& pos);
    void OnEffectStratumBandChanged();
    void OnEffectStripColormapChanged();
    void OnAddColorClicked();
    void OnRemoveColorClicked();
    void OnColorButtonClicked();
    void EditColorStopAt(int index);

private:
    void CreateColorControls();
    /** Rows of the effect's own on the Colour tab. */
    virtual void AddColorRows(QVBoxLayout* /*layout*/) {}
    void ConnectCommonEffectControlSignals();
    void CreateColorButton(RGBColor color);
    void RemoveLastColorButton();
    std::vector<std::unique_ptr<EffectLayer::Lights>> layer_lights_; /* one per slot */
};

#endif
