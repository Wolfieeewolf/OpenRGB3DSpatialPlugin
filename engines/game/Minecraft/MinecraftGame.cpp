// SPDX-License-Identifier: GPL-2.0-or-later

#include "MinecraftGame.h"
#include "MinecraftGameSettings.h"
#include "GameTelemetryStatusPanel.h"
#include "MinecraftStatusCard.h"
#include "PluginUiUtils.h"
#include "SpatialBasisUtils.h"
#include "SpatialEffect3D.h"
#include "RoomSampleMapping.h"
#include "Game/RoomSampleConfigPublisher.h"
#include "Game/RoomSampleFrameProtocol.h"
#include "Game/RoomSampleFrameShmReader.h"
#include "Game/GameTelemetryBridge.h"
#include "GridSpaceUtils.h"
#include "GpuRoomGridOverlay.h"
#include "DisplayPlaneManager.h"
#include "DisplayPlane3D.h"

#include <QCheckBox>
#include <QComboBox>
#include "EffectUiRows.h"
#include "ui_MinecraftGameSettingsScroll.h"
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QScrollArea>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <mutex>

namespace MinecraftGame
{

namespace
{
thread_local int tls_led_index = -1;
thread_local int tls_led_count = 0;
}

void SetRenderSampleIndexContext(int led_index, int led_count)
{
    tls_led_index = led_index;
    tls_led_count = led_count;
}

void ClearRenderSampleIndexContext()
{
    tls_led_index = -1;
    tls_led_count = 0;
}

int GetRenderSampleIndex()
{
    return tls_led_index;
}

int GetRenderSampleCount()
{
    return tls_led_count;
}

void WireChildWidgetsToParametersChanged(QWidget* root, const std::function<void()>& on_changed)
{
    if(!root || !on_changed)
    {
        return;
    }
    for(QCheckBox* cb : root->findChildren<QCheckBox*>())
    {
        QObject::connect(cb, &QCheckBox::toggled, root, [on_changed](bool) { on_changed(); });
    }
    for(QSlider* sl : root->findChildren<QSlider*>())
    {
        QObject::connect(sl, &QSlider::valueChanged, root, [on_changed](int) { on_changed(); });
    }
    for(QSpinBox* sp : root->findChildren<QSpinBox*>())
    {
        QObject::connect(sp, QOverload<int>::of(&QSpinBox::valueChanged), root, [on_changed](int) { on_changed(); });
    }
    for(QComboBox* combo : root->findChildren<QComboBox*>())
    {
        QObject::connect(combo, QOverload<int>::of(&QComboBox::currentIndexChanged), root, [on_changed](int) { on_changed(); });
    }
}

static void AddSliderRow(QVBoxLayout* layout,
                         QWidget* panel,
                         const QString& caption,
                         int min,
                         int max,
                         int value,
                         const std::function<void(int)>& apply,
                         const std::function<QString(int)>& format,
                         const QString& tooltip = QString())
{
    EffectSliderRow* row = EffectUiRows::AppendSliderRow(layout, caption, min, max, value, tooltip);
    if(row)
    {
        /* The spin box already shows the value: no repeat after the slider. A unit the format
           adds (e.g. "%") goes on the spin box instead. */
        if(format && row->spinBox())
        {
            const QString number = QString::number(max);
            const QString shown = format(max);
            if(shown.startsWith(number) && shown.size() > number.size())
            {
                row->spinBox()->setSuffix(shown.mid(number.size()));
            }
        }
        row->bindValueChanged(panel, apply, nullptr);
    }
}

static void AddPctSlider(QVBoxLayout* layout, QWidget* panel, const QString& caption, float* v)
{
    AddSliderRow(layout,
                 panel,
                 caption,
                 0,
                 100,
                 (int)std::lround(std::clamp(*v, 0.0f, 1.0f) * 100.0f),
                 [v](int x) { *v = std::clamp(x / 100.0f, 0.0f, 1.0f); },
                 [](int x) { return QString::number(x) + QStringLiteral("%"); });
}

static QComboBox* AddComboRow(QVBoxLayout* layout, const QString& caption)
{
    EffectLabeledComboRow* row = EffectUiRows::AppendComboRow(layout, caption);
    QComboBox* combo = row ? row->combo() : nullptr;
    if(combo)
    {
        /* Long entries (display names) must not force the panel wider than the dock. */
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(8);
        combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }
    return combo;
}

static void AddSpinRow(QVBoxLayout* layout,
                       QWidget* panel,
                       const QString& caption,
                       int min,
                       int max,
                       int value,
                       const std::function<void(int)>& apply,
                       const QString& tooltip = QString())
{
    EffectLabeledSpinRow* row = EffectUiRows::AppendSpinRow(layout, caption, min, max, value, tooltip);
    if(row)
    {
        row->bindValueChanged(panel, apply);
    }
}

static QString McLabel(const char* utf8)
{
    return QString::fromUtf8(utf8);
}

static void AddCheckRow(QVBoxLayout* layout,
                        QWidget* panel,
                        const QString& text,
                        bool checked,
                        const std::function<void(bool)>& apply,
                        const QString& tooltip = QString())
{
    EffectCheckRow* row = EffectUiRows::AppendCheckRow(layout, text, checked, tooltip);
    if(row)
    {
        row->bindToggled(panel, apply);
    }
}

static void AddCheckRow(QVBoxLayout* layout,
                        QWidget* panel,
                        const char* utf8_text,
                        bool checked,
                        const std::function<void(bool)>& apply,
                        const QString& tooltip = QString())
{
    AddCheckRow(layout, panel, McLabel(utf8_text), checked, apply, tooltip);
}

unsigned long long NowMs()
{
    return (unsigned long long)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

RGBColor LerpColor(RGBColor a, RGBColor b, float t)
{
    t = std::clamp(t, 0.0f, 1.0f);
    const int ar = (int)(a & 0xFF);
    const int ag = (int)((a >> 8) & 0xFF);
    const int ab = (int)((a >> 16) & 0xFF);
    const int br = (int)(b & 0xFF);
    const int bg = (int)((b >> 8) & 0xFF);
    const int bb = (int)((b >> 16) & 0xFF);
    const int rr = (int)(ar + (br - ar) * t);
    const int rg = (int)(ag + (bg - ag) * t);
    const int rb = (int)(ab + (bb - ab) * t);
    return (RGBColor)((rb << 16) | (rg << 8) | rr);
}

RGBColor BlendLedTemporal(RGBColor previous, RGBColor current, unsigned int smoothing_pct)
{
    const float retention = std::clamp(smoothing_pct / 100.0f, 0.0f, 1.0f);
    if(retention <= 1.0e-4f)
    {
        return current;
    }
    // Global slider 0–100 → keep up to ~88% of the previous frame (soft, not sluggish).
    const float keep = retention * 0.88f;
    return LerpColor(current, previous, keep);
}

static bool ch(std::uint32_t mask, std::uint32_t bit) { return (mask & bit) != 0u; }

static float ComputeRoomToWorldScale(const GridContext3D& grid, float blocks_per_m)
{
    const float bpm = std::max(0.05f, blocks_per_m);
    const float mm_per_block = 1000.0f / bpm;
    const float grid_mm = SafeGridScaleMm(grid.grid_scale_mm);
    const float grid_units_per_block = mm_per_block / grid_mm;
    if(grid_units_per_block < 1e-3f)
    {
        return 0.18f;
    }
    return 1.0f / grid_units_per_block;
}

const GameTelemetryBridge::TelemetrySnapshot& PrepareRenderFrame(const GridContext3D& grid,
                                                                 const Settings& settings,
                                                                 std::uint32_t channels,
                                                                 float origin_x,
                                                                 float origin_y,
                                                                 float origin_z)
{
    struct FrameState
    {
        std::uint64_t prepared_sequence = UINT64_MAX;
        bool room_config_published = false;
    };
    static thread_local FrameState state;
    static thread_local GameTelemetryBridge::TelemetrySnapshot snapshot;

    const bool preview_pass = (grid.render_sequence == 0);
    const bool new_frame = preview_pass || state.prepared_sequence != grid.render_sequence;

    if(new_frame)
    {
        RoomSampleFrameShmReader::TryApplyLatest();
        if(!preview_pass)
        {
            state.prepared_sequence = grid.render_sequence;
        }
        state.room_config_published = false;
    }

    /* Once per update, not per LED (it locks and copies; every LED of one update sees the same frame). */
    if(new_frame)
    {
        snapshot = GameTelemetryBridge::GetTelemetrySnapshot();
    }

    if(ch(channels, ChRoomAmbilight) && !state.room_config_published)
    {
        const float blocks_per_m =
            snapshot.has_player_blocks_per_m ? snapshot.player_blocks_per_m : 1.0f;
        const float room_scale = ComputeRoomToWorldScale(grid, blocks_per_m);
        RoomSampleConfigPublisher::PublishIfNeeded(grid, settings, origin_x, origin_y, origin_z, room_scale);
        state.room_config_published = true;
    }

    return snapshot;
}

static bool ComputeNormalizedSampleVector(float grid_x,
                                          float grid_y,
                                          float grid_z,
                                          float origin_x,
                                          float origin_y,
                                          float origin_z,
                                          float& out_x,
                                          float& out_y,
                                          float& out_z)
{
    return SpatialBasisUtils::NormalizeDirection(
        grid_x - origin_x, grid_y - origin_y, grid_z - origin_z, out_x, out_y, out_z);
}

static float ComputeDirectionalFactorFullPose(const GameTelemetryBridge::TelemetrySnapshot& t,
                                              float dir_x,
                                              float dir_y,
                                              float dir_z,
                                              float grid_x,
                                              float grid_y,
                                              float grid_z,
                                              float origin_x,
                                              float origin_y,
                                              float origin_z,
                                              float mix,
                                              float sharpness,
                                              float min_factor)
{
    if(!t.has_player_pose || mix <= 1e-4f)
    {
        return 1.0f;
    }

    SpatialBasisUtils::BasisVectors basis = SpatialBasisUtils::BuildOrthonormalBasis(t.forward_x,
                                                                                      t.forward_y,
                                                                                      t.forward_z,
                                                                                      t.up_x,
                                                                                      t.up_y,
                                                                                      t.up_z);

    float ldx, ldy, ldz;
    if(!SpatialBasisUtils::NormalizeDirection(dir_x, dir_y, dir_z, ldx, ldy, ldz))
    {
        return 1.0f;
    }
    float lx, ly, lz;
    SpatialBasisUtils::ToLocal(basis, ldx, ldy, ldz, lx, ly, lz);

    float ox, oy, oz;
    if(!ComputeNormalizedSampleVector(grid_x, grid_y, grid_z, origin_x, origin_y, origin_z, ox, oy, oz))
    {
        return 1.0f;
    }
    const float signed_align = std::clamp(ox * lx + oy * ly + oz * lz, -1.0f, 1.0f);
    const float hemi = 0.5f * (signed_align + 1.0f);
    const float shaped = std::pow(std::clamp(hemi, 0.0f, 1.0f), std::max(0.5f, sharpness));
    return (1.0f - mix) + mix * (min_factor + (1.0f - min_factor) * shaped);
}
static int ResolveHealthStripAxis(const GridContext3D& grid, int axis_in)
{
    if(axis_in >= 1 && axis_in <= 3)
    {
        return axis_in;
    }
    if(grid.width >= grid.height && grid.width >= grid.depth)
    {
        return 1;
    }
    if(grid.height >= grid.depth)
    {
        return 2;
    }
    return 3;
}

static bool HealthStripMappingUsable(const GridContext3D& grid, int axis_in)
{
    const int axis = ResolveHealthStripAxis(grid, axis_in);
    const float span = (axis == 1) ? grid.width : (axis == 2 ? grid.height : grid.depth);
    return span > 1e-4f;
}

static float HealthStripBrightnessAlongSlots(float fill_end, float total_slots, float u01)
{
    if(total_slots < 1e-4f)
    {
        return 0.0f;
    }
    const float u = std::clamp(u01, 0.0f, 1.0f);
    float center;
    if(total_slots <= 1.0f)
    {
        center = 0.5f * total_slots;
    }
    else
    {
        center = 0.5f + u * (total_slots - 1.0f);
    }
    const float lo = center - 0.5f;
    const float hi = center + 0.5f;
    const float overlap = std::max(0.0f, std::min(hi, fill_end) - std::max(lo, 0.0f));
    const float width = hi - lo;
    if(width < 1e-6f)
    {
        return 0.0f;
    }
    return std::clamp(overlap / width, 0.0f, 1.0f);
}

static float HealthStripBrightnessIndexedLed(float fill_end, float total_slots, int led_index, int led_count, bool invert)
{
    if(led_count <= 0 || total_slots < 1e-4f)
    {
        return 0.0f;
    }
    const float n = (float)led_count;
    const float hw_lo = (float)led_index / n;
    const float hw_hi = (float)(led_index + 1) / n;
    float su_lo = invert ? (1.0f - hw_hi) : hw_lo;
    float su_hi = invert ? (1.0f - hw_lo) : hw_hi;
    if(su_lo > su_hi)
    {
        std::swap(su_lo, su_hi);
    }
    float lo = su_lo * total_slots;
    float hi = su_hi * total_slots;
    if(lo > hi)
    {
        std::swap(lo, hi);
    }
    const float overlap = std::min(hi, fill_end) - lo;
    const float width = hi - lo;
    if(width < 1e-6f)
    {
        return 0.0f;
    }
    return std::clamp(overlap / width, 0.0f, 1.0f);
}

static float HealthStripCoord01(float gx, float gy, float gz, const GridContext3D& grid, int axis_in, bool invert)
{
    const int axis = ResolveHealthStripAxis(grid, axis_in);
    float span = 1.0f;
    float pos = 0.0f;
    if(axis == 1)
    {
        span = grid.width;
        pos = gx - grid.min_x;
    }
    else if(axis == 2)
    {
        span = grid.height;
        pos = gy - grid.min_y;
    }
    else
    {
        span = grid.depth;
        pos = gz - grid.min_z;
    }
    if(span < 1e-6f)
    {
        return 0.5f;
    }
    float u = std::clamp(pos / span, 0.0f, 1.0f);
    if(invert)
    {
        u = 1.0f - u;
    }
    return u;
}

QWidget* CreateSettingsWidget(QWidget* parent,
                              Settings& s,
                              std::uint32_t channels)
{
    QScrollArea* scroll = new QScrollArea(parent);
    scroll->setWidgetResizable(true);
    Ui::MinecraftGameSettingsScroll scroll_ui;
    scroll_ui.setupUi(scroll);
    QVBoxLayout* content_layout = scroll_ui.contentLayout;
    QWidget* panel = scroll_ui.scrollContents;

    QVBoxLayout* vitals_layout = content_layout;
    if(ch(channels, ChHealth) || ch(channels, ChHunger) || ch(channels, ChAir) || ch(channels, ChDurability))
    {
        if(QVBoxLayout* body = EffectUiRows::AppendCollapsibleSectionBody(content_layout, QStringLiteral("Vitals")))
        {
            vitals_layout = body;
        }
    }
    if(ch(channels, ChHealth))
    {
        AddCheckRow(vitals_layout, panel, "Per-heart strip (each heart uses LEDs along layout axis)", s.health_per_heart_strip,
                    [&s](bool v) { s.health_per_heart_strip = v; });

        AddCheckRow(vitals_layout, panel, "Index strip mode (works on any controller; uses LED order)", s.health_per_heart_indexed,
                    [&s](bool v) { s.health_per_heart_indexed = v; });

        AddSpinRow(vitals_layout,
                   panel,
                   QStringLiteral("LEDs per heart"),
                   1,
                   32,
                   std::clamp(s.health_leds_per_heart, 1, 32),
                   [&s](int v) { s.health_leds_per_heart = std::clamp(v, 1, 32); });
        QComboBox* axis_combo = AddComboRow(vitals_layout, QStringLiteral("Heart strip axis"));
        axis_combo->addItem(QStringLiteral("Auto (longest span)"));
        axis_combo->addItem(QStringLiteral("Along X"));
        axis_combo->addItem(QStringLiteral("Along Y"));
        axis_combo->addItem(QStringLiteral("Along Z"));
        axis_combo->setCurrentIndex(std::clamp(s.health_strip_axis, 0, 3));
        axis_combo->setToolTip(
            QStringLiteral(
                "Which room axis maps one heart's LED strip when Per-heart strip is on. "
                "Auto picks the longest layout span."));
        axis_combo->setItemData(0, QStringLiteral("Pick X, Y, or Z by largest LED span in the layout."), Qt::ToolTipRole);
        axis_combo->setItemData(1, QStringLiteral("Strip runs with increasing X along the strip."), Qt::ToolTipRole);
        axis_combo->setItemData(2, QStringLiteral("Strip runs with increasing Y along the strip."), Qt::ToolTipRole);
        axis_combo->setItemData(3, QStringLiteral("Strip runs with increasing Z along the strip."), Qt::ToolTipRole);
        QObject::connect(axis_combo, QOverload<int>::of(&QComboBox::currentIndexChanged), panel, [&s](int idx) { s.health_strip_axis = std::clamp(idx, 0, 3); });
        AddCheckRow(vitals_layout, panel, QStringLiteral("Invert strip direction"), s.health_strip_invert,
                    [&s](bool v) { s.health_strip_invert = v; });

    }
    // Strip axis / invert / slots controls are shared across all per-strip channels.
    // When the Health channel is not present the controls above are not shown, so render
    // them here once so standalone Hunger / Air / Durability effects can be configured.
    const bool has_health_controls = ch(channels, ChHealth);
    const bool has_non_health_per_strip =
        ch(channels, ChHunger) || ch(channels, ChAir) || ch(channels, ChDurability);
    if(!has_health_controls && has_non_health_per_strip)
    {
        AddSpinRow(vitals_layout,
                   panel,
                   QStringLiteral("Strip slots per unit"),
                   1,
                   32,
                   std::clamp(s.health_leds_per_heart, 1, 32),
                   [&s](int v) { s.health_leds_per_heart = std::clamp(v, 1, 32); },
                   QStringLiteral("How many LEDs span one game unit (food level, breath bubble, durability point). "
                                  "Same field as 'LEDs per heart' when Health is stacked on the same controller."));
        if(QComboBox* axis_combo = AddComboRow(vitals_layout, QStringLiteral("Strip axis")))
        {
            axis_combo->addItem(QStringLiteral("Auto (longest span)"));
            axis_combo->addItem(QStringLiteral("Along X"));
            axis_combo->addItem(QStringLiteral("Along Y"));
            axis_combo->addItem(QStringLiteral("Along Z"));
            axis_combo->setCurrentIndex(std::clamp(s.health_strip_axis, 0, 3));
            axis_combo->setToolTip(
                QStringLiteral("Which room axis maps each game unit's LEDs when Per-strip is on. "
                               "Auto picks the longest layout span."));
            QObject::connect(axis_combo, QOverload<int>::of(&QComboBox::currentIndexChanged), panel,
                             [&s](int idx) { s.health_strip_axis = std::clamp(idx, 0, 3); });
        }
        AddCheckRow(vitals_layout, panel, QStringLiteral("Invert strip direction"), s.health_strip_invert,
                    [&s](bool v) { s.health_strip_invert = v; });
    }

    const QString strip_ref = has_health_controls
        ? QStringLiteral(" (uses strip/index settings above)")
        : QStringLiteral(" (uses strip axis above)");

    if(ch(channels, ChHunger))
    {
        AddCheckRow(vitals_layout, panel,
                    QStringLiteral("Per-strip hunger") + strip_ref,
                    s.hunger_per_strip,
                    [&s](bool v) { s.hunger_per_strip = v; });
        AddPctSlider(vitals_layout, panel, QStringLiteral("Hunger gradient strength"), &s.hunger_mix);
    }
    if(ch(channels, ChAir))
    {
        AddCheckRow(vitals_layout, panel,
                    QStringLiteral("Per-strip air") + strip_ref,
                    s.air_per_strip,
                    [&s](bool v) { s.air_per_strip = v; });
        AddPctSlider(vitals_layout, panel, QStringLiteral("Air gradient strength"), &s.air_mix);
    }
    if(ch(channels, ChDurability))
    {
        AddCheckRow(vitals_layout, panel,
                    QStringLiteral("Per-strip durability") + strip_ref,
                    s.durability_per_strip,
                    [&s](bool v) { s.durability_per_strip = v; });
        AddPctSlider(vitals_layout, panel, QStringLiteral("Item durability gradient strength"), &s.durability_mix);
    }

    if(ch(channels, ChDamage))
    {
        QVBoxLayout* damage_layout = content_layout;
        if(QVBoxLayout* body = EffectUiRows::AppendCollapsibleSectionBody(content_layout, QStringLiteral("Damage")))
        {
            damage_layout = body;
        }
        AddPctSlider(damage_layout, panel, QStringLiteral("Directional hit (vs uniform)"), &s.damage_directional_mix);
        AddSliderRow(damage_layout, panel, QStringLiteral("Damage direction sharpness"), 50, 400, (int)std::lround(s.damage_dir_sharpness * 100.0f),
                     [&s](int x) { s.damage_dir_sharpness = std::clamp(x / 100.0f, 0.5f, 5.0f); },
                     [](int x) { return QString::number(x) + QStringLiteral("%"); });
        AddSliderRow(damage_layout, panel, QStringLiteral("Damage flash decay (ms)"), 100, 900, (int)std::lround(std::clamp(s.damage_flash_decay_s, 0.10f, 0.90f) * 1000.0f),
                     [&s](int x) { s.damage_flash_decay_s = std::clamp(x / 1000.0f, 0.10f, 0.90f); },
                     [](int x) { return QString::number(x); });
        AddPctSlider(damage_layout, panel, QStringLiteral("Damage flash strength"), &s.damage_flash_strength);
    }

    if(ch(channels, ChRoomAmbilight))
    {
        QVBoxLayout* room_layout = content_layout;
        if(QVBoxLayout* body = EffectUiRows::AppendCollapsibleSectionBody(content_layout, QStringLiteral("Room Ambilight")))
        {
            room_layout = body;
        }
        QLabel* hint = new QLabel(
            QStringLiteral("Set this effect's origin to a reference point at your eye height."), panel);
        hint->setToolTip(QStringLiteral(
            "Place a reference point where your head is when you play and set this effect's 3D origin there. "
            "The room turns with the player: room +X = look right, +Y = up, straight ahead = the room's front "
            "(-Z) or, with Facing, toward the screen you play on."));
        hint->setWordWrap(true);
        PluginUiApplyMutedSecondaryLabel(hint);
        room_layout->addWidget(hint);
        if(QComboBox* facing = AddComboRow(room_layout, QStringLiteral("Facing")))
        {
            facing->setToolTip(QStringLiteral(
                "Which way is straight ahead in the game. Room front: the room's -Z wall. Toward a display: "
                "from your reference point to that screen's centre (use the screen you play on, e.g. an "
                "angled side monitor)."));
            facing->addItem(QStringLiteral("Room front (-Z)"), -2);
            for(DisplayPlane3D* p : DisplayPlaneManager::instance()->GetDisplayPlanes())
            {
                if(!p)
                {
                    continue;
                }
                QString label = QString::fromStdString(p->GetName());
                if(!p->GetCaptureLabel().empty())
                {
                    label += QStringLiteral(" \u2014 ") + QString::fromStdString(p->GetCaptureLabel());
                }
                facing->addItem(QStringLiteral("Toward %1").arg(label), p->GetId());
            }
            int sel = 0;
            if(s.room_ambilight_facing == 1)
            {
                for(int i = 1; i < facing->count(); i++)
                {
                    if(s.room_ambilight_facing_display_id < 0 || facing->itemData(i).toInt() == s.room_ambilight_facing_display_id)
                    {
                        sel = i;
                        break;
                    }
                }
            }
            facing->setCurrentIndex(sel);
            QObject::connect(facing, QOverload<int>::of(&QComboBox::currentIndexChanged), panel, [&s, facing](int idx) {
                if(idx <= 0)
                {
                    s.room_ambilight_facing = 0;
                    return;
                }
                s.room_ambilight_facing = 1;
                s.room_ambilight_facing_display_id = facing->itemData(idx).toInt();
            });
        }
        AddCheckRow(room_layout,
                    panel,
                    QStringLiteral("Front from the game picture"),
                    s.room_ambilight_screen_capture,
                    [&s](bool v) { s.room_ambilight_screen_capture = v; },
                    QStringLiteral("LEDs whose direction is on screen take their colour from what the game "
                                   "actually draws (lighting, sky, particles, shader packs), every frame. LEDs "
                                   "beside and behind you keep the ray sampler. Needs mod 0.10 or newer."));
        AddSliderRow(room_layout,
                     panel,
                     QStringLiteral("Picture edge blend"),
                     0,
                     50,
                     (int)std::lround(std::clamp(s.room_ambilight_screen_edge, 0.0f, 0.5f) * 100.0f),
                     [&s](int x) { s.room_ambilight_screen_edge = std::clamp(x / 100.0f, 0.0f, 0.5f); },
                     [](int x) { return QStringLiteral("%1%").arg(x); },
                     QStringLiteral("How much of the screen, from each edge, fades from the picture to the ray "
                                    "colours, so the join does not show."));
        if(QComboBox* res = AddComboRow(room_layout, QStringLiteral("Picture resolution")))
        {
            res->setToolTip(QStringLiteral(
                "Width the game picture is shrunk to before it is read back. Higher = finer detail on dense "
                "LED displays (wallpaper, matrices); single strips barely change. Cost grows with the area "
                "(1280 wide reads 1.3 MB per frame)."));
            for(int w : {96, 192, 320, 480, 640, 960, 1280})
            {
                res->addItem(QStringLiteral("%1 \u00D7 %2").arg(w).arg((int)std::lround(w * 9.0 / 16.0)), w);
            }
            int sel = 2;
            for(int i = 0; i < res->count(); i++)
            {
                if(res->itemData(i).toInt() == s.room_ambilight_screen_width)
                {
                    sel = i;
                }
            }
            res->setCurrentIndex(sel);
            QObject::connect(res, QOverload<int>::of(&QComboBox::currentIndexChanged), panel, [&s, res](int idx) {
                if(idx >= 0)
                {
                    s.room_ambilight_screen_width = res->itemData(idx).toInt();
                }
            });
        }
        AddSliderRow(room_layout,
                     panel,
                     QStringLiteral("View distance"),
                     0,
                     64,
                     std::clamp(s.room_ambilight_view_distance, 0, 64),
                     [&s](int x) { s.room_ambilight_view_distance = std::clamp(x, 0, 64); },
                     [](int x) { return x == 0 ? QStringLiteral("Room only") : QStringLiteral("%1 blocks").arg(x); },
                     QStringLiteral("How far the LED rays look (1 block = 1 m). The room is 1:1 with the game, so "
                                    "without this the rays stop at your walls; further shows trees and hills past "
                                    "them. Rays stop at the first solid block, so most stay short: up to about 16 "
                                    "costs about the same as before."));
        AddSliderRow(room_layout,
                     panel,
                     QStringLiteral("Cubemap face size"),
                     32,
                     512,
                     std::clamp(s.room_ambilight_cubemap_face_size, 32, 512),
                     [&s](int x) { s.room_ambilight_cubemap_face_size = std::clamp(x, 32, 512); },
                     [](int x) { return QString::number(x); },
                     QStringLiteral("Resolution per cubemap face (default 128). Only mapped LED directions "
                                    "are raycast — face size no longer allocates a dense face² buffer. "
                                    "256–512 sharpens aiming for small props; cost stays LED-count driven."));
        if(QComboBox* tex_combo = AddComboRow(room_layout, QStringLiteral("Texture quality (UV)")))
        {
            tex_combo->addItem(QStringLiteral("64 — Fast"), 64);
            tex_combo->addItem(QStringLiteral("128 — Light"), 128);
            tex_combo->addItem(QStringLiteral("256 — Balanced"), 256);
            tex_combo->addItem(QStringLiteral("512 — HQ"), 512);
            tex_combo->addItem(QStringLiteral("720 — HD-ish"), 720);
            tex_combo->addItem(QStringLiteral("1024 — Ultra"), 1024);
            tex_combo->addItem(QStringLiteral("1080 — Full HD"), 1080);
            tex_combo->addItem(QStringLiteral("2048 — 2K"), 2048);
            tex_combo->addItem(QStringLiteral("4096 — 4K (fast PCs)"), 4096);
            tex_combo->setToolTip(
                QStringLiteral("Block texture sample resolution in Minecraft. Higher = less blocky / more "
                               "photo-like grain on LEDs. Uses more RAM and async decode time — 2K/4K can hitch "
                               "on slower machines. Animated textures (fire) use a capped fraction of this size."));
            const int want = RoomSampleFrameProtocol::SnapUvTextureDim(s.room_ambilight_texture_uv_dim);
            for(int i = 0; i < tex_combo->count(); i++)
            {
                if(tex_combo->itemData(i).toInt() == want)
                {
                    tex_combo->setCurrentIndex(i);
                    break;
                }
            }
            QObject::connect(tex_combo, QOverload<int>::of(&QComboBox::currentIndexChanged), panel,
                             [&s, tex_combo](int idx) {
                                 if(idx < 0)
                                 {
                                     return;
                                 }
                                 s.room_ambilight_texture_uv_dim =
                                     RoomSampleFrameProtocol::SnapUvTextureDim(tex_combo->itemData(idx).toInt());
                             });
        }
    }

    return scroll;
}

QWidget* CreateEffectWidget(QWidget* parent,
                            const QString& title,
                            Settings& settings,
                            std::uint32_t channels,
                            QWidget* telemetry_owner,
                            const std::function<void()>& on_changed)
{
    QGroupBox* w = new QGroupBox(title, parent);
    QVBoxLayout* layout = new QVBoxLayout(w);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(8);

    /* Status first: connected?, vitals, what Room Ambilight is doing, rates, a short log. */
    layout->addWidget(new MinecraftStatusCard(w));

    QWidget* settings_widget = CreateSettingsWidget(w, settings, channels);
    if(settings_widget)
    {
        layout->addWidget(settings_widget);
        WireChildWidgetsToParametersChanged(settings_widget, on_changed);
    }

    (void)telemetry_owner; /* connection details now live on the status card */
    return w;
}

static RGBColor ApplyDamageFlashChannel(RGBColor in_color,
                                        const GameTelemetryBridge::TelemetrySnapshot& t,
                              float grid_x,
                              float grid_y,
                              float grid_z,
                              float origin_x,
                              float origin_y,
                              float origin_z,
                                        const Settings& s)
{
    if(!t.has_damage_event || t.damage_received_ms == 0)
    {
        return in_color;
    }
    const unsigned long long now = NowMs();
    const unsigned long long elapsed_ms = (now > t.damage_received_ms) ? (now - t.damage_received_ms) : 0;
    const float decay_ms = std::max(100.0f, s.damage_flash_decay_s * 1000.0f);
    const float damage_t = std::clamp(1.0f - (elapsed_ms / decay_ms), 0.0f, 1.0f);
    if(damage_t <= 0.0f)
    {
        return in_color;
    }
    const float damage_strength = std::clamp(t.damage_amount / 20.0f, 0.0f, 1.0f);
    float flash_mix = std::clamp(s.damage_flash_strength * damage_t * (0.2f + 0.8f * damage_strength), 0.0f, 1.0f);
    if(s.damage_directional_mix > 1e-4f && t.has_player_pose)
    {
        const float dir_factor = ComputeDirectionalFactorFullPose(t,
                                                                  t.damage_dir_x,
                                                                  t.damage_dir_y,
                                                                  t.damage_dir_z,
                                                                  grid_x,
                                                                  grid_y,
                                                                  grid_z,
                                                                  origin_x,
                                                                  origin_y,
                                                                  origin_z,
                                                                  std::clamp(s.damage_directional_mix, 0.0f, 1.0f),
                                                                  s.damage_dir_sharpness,
                                                                  0.10f);
        flash_mix = std::clamp(flash_mix * dir_factor, 0.0f, 1.0f);
    }
    return LerpColor(in_color, (RGBColor)0x000000FF, flash_mix);
}

RGBColor RenderColor(const GameTelemetryBridge::TelemetrySnapshot& t,
                     float grid_x,
                     float grid_y,
                     float grid_z,
                     float origin_x,
                     float origin_y,
                     float origin_z,
                     const GridContext3D& grid,
                     const Settings& s,
                     std::uint32_t channels)
{
    const RGBColor low_health = (RGBColor)0x000022FF;
    const RGBColor high_health = (RGBColor)0x0000FF22;
    const RGBColor low_hunger = (RGBColor)0x000020FF;
    const RGBColor high_hunger = (RGBColor)0x0000E0FF;
    const RGBColor low_air = (RGBColor)0x0000A0FF;
    const RGBColor high_air = (RGBColor)0x00FFC040;
    const RGBColor low_durability = (RGBColor)0x000000FF;
    const RGBColor high_durability = (RGBColor)0x0000FF60;
    RGBColor out = (RGBColor)0x00000000;
    const int lph = std::clamp(s.health_leds_per_heart, 1, 32);
    const bool have_indexed =
        s.health_per_heart_indexed && tls_led_count > 0 && tls_led_index >= 0 && tls_led_index < tls_led_count;
    const bool have_spatial =
        !s.health_per_heart_indexed && HealthStripMappingUsable(grid, s.health_strip_axis);
    const std::function<float(float, float)> strip_brightness_for = [&](float fill_end, float max_units) -> float {
        const float total_slots = max_units * (float)lph;
        if(total_slots < 0.01f || (!have_indexed && !have_spatial))
        {
            return -1.0f;
        }
        if(have_indexed)
        {
            return HealthStripBrightnessIndexedLed(fill_end, total_slots, tls_led_index, tls_led_count, s.health_strip_invert);
        }
        const float u = HealthStripCoord01(grid_x, grid_y, grid_z, grid, s.health_strip_axis, s.health_strip_invert);
        return HealthStripBrightnessAlongSlots(fill_end, total_slots, u);
    };

    if(ch(channels, ChHealth) && t.has_health_state && t.hearts_max > 1e-4f)
    {
        const float max_h = std::max(t.hearts_max, 1e-4f);
        const float cur_h = std::clamp(t.hearts, 0.0f, max_h);
        const float filled_norm = std::clamp(cur_h / max_h, 0.0f, 1.0f);
        const RGBColor health_bar_color = LerpColor(low_health, high_health, filled_norm);

        if(s.health_per_heart_strip)
        {
            const float br = strip_brightness_for(cur_h * (float)lph, max_h);
            if(br < 0.0f)
            {
                const float health_norm = (t.health_max > 0.01f) ? std::clamp(t.health / t.health_max, 0.0f, 1.0f) : filled_norm;
                out = LerpColor(low_health, high_health, health_norm);
            }
            else
            {
                if(br > 1e-3f)
                {
                    out = LerpColor((RGBColor)0x00000000, health_bar_color, br);
                }
                else
                {
                    out = (RGBColor)0x00000000;
                }
            }
        }
        else if(t.health_max > 0.01f)
        {
            const float health_norm = std::clamp(t.health / t.health_max, 0.0f, 1.0f);
            out = LerpColor(low_health, high_health, health_norm);
        }
    }
    if(ch(channels, ChHunger) && t.has_health_state && t.hunger_max > 0.01f)
    {
        const float hunger_norm = std::clamp(t.hunger / t.hunger_max, 0.0f, 1.0f);
        const RGBColor hunger_color = LerpColor(low_hunger, high_hunger, hunger_norm);
        if(s.hunger_per_strip)
        {
            const float br = strip_brightness_for(std::clamp(t.hunger, 0.0f, t.hunger_max) * (float)lph, t.hunger_max);
            const float mix = (br < 0.0f)
                ? std::clamp(s.hunger_mix, 0.0f, 1.0f)
                : std::clamp(br * s.hunger_mix, 0.0f, 1.0f);
            out = LerpColor(out, hunger_color, mix);
        }
        else
        {
            out = LerpColor(out, hunger_color, std::clamp(s.hunger_mix, 0.0f, 1.0f));
        }
    }
    if(ch(channels, ChAir) && t.has_health_state && t.air_max > 0.01f)
    {
        const float air_norm = std::clamp(t.air / t.air_max, 0.0f, 1.0f);
        const RGBColor air_color = LerpColor(low_air, high_air, air_norm);
        if(s.air_per_strip)
        {
            const float br = strip_brightness_for(std::clamp(t.air, 0.0f, t.air_max) * (float)lph, t.air_max);
            const float mix = (br < 0.0f)
                ? std::clamp(s.air_mix, 0.0f, 1.0f)
                : std::clamp(br * s.air_mix, 0.0f, 1.0f);
            out = LerpColor(out, air_color, mix);
        }
        else
        {
            out = LerpColor(out, air_color, std::clamp(s.air_mix, 0.0f, 1.0f));
        }
    }
    if(ch(channels, ChDurability) && t.has_health_state && t.has_item_durability && t.item_durability_max > 0.01f)
    {
        const float dura_norm = std::clamp(t.item_durability / t.item_durability_max, 0.0f, 1.0f);
        const RGBColor dura_color = LerpColor(low_durability, high_durability, dura_norm);
        if(s.durability_per_strip)
        {
            const float br = strip_brightness_for(std::clamp(t.item_durability, 0.0f, t.item_durability_max) * (float)lph, t.item_durability_max);
            const float mix = (br < 0.0f)
                ? std::clamp(s.durability_mix, 0.0f, 1.0f)
                : std::clamp(br * s.durability_mix, 0.0f, 1.0f);
            out = LerpColor(out, dura_color, mix);
        }
        else
        {
            out = LerpColor(out, dura_color, std::clamp(s.durability_mix, 0.0f, 1.0f));
        }
    }

    if(ch(channels, ChRoomAmbilight))
    {
        bool got_room_sample = false;
        RGBColor room_rgb = (RGBColor)0;

        // Room sample grid — true 1:1 per-LED game-world block colours.
        if(t.room_sample.has_frame)
        {
            room_rgb = RoomSampleMapping::SampleAtRoomGrid(t, grid_x, grid_y, grid_z, &got_room_sample);
        }

        // No sky/ambient fill while room viewport is active — air and open LOS stay dark on LEDs.
        if(got_room_sample)
        {
            out = room_rgb;
        }
    }

    if(ch(channels, ChDamage))
    {
        out = ApplyDamageFlashChannel(out, t, grid_x, grid_y, grid_z, origin_x, origin_y, origin_z, s);
    }

    return out;
}

/* KindMinecraft slot map (keep in sync with ViewportShaders minecraftColor):
 *  0  flags (1 strip usable, 2 invert, 4 directional damage), strip axis 1..3, health mode
 *  1  health colour (uniform / strip fallback)   2 health bar colour   3 health fill (end, slots)
 *  4..6  hunger / air / durability colour        7..9  (mix, per_strip, active)
 *  10..12 (fill end, total slots)                13 damage (flash, dir mix, sharpness)
 *  14 damage dir (player-local)                  15 cubemap origin    16 (scale, face size, has_frame)
 *  17 effect origin */
bool FillOverlayLayer(::GpuRoomGridOverlayLayer& out,
                      const GameTelemetryBridge::TelemetrySnapshot& t,
                      const GridContext3D& grid,
                      const Settings& s,
                      std::uint32_t channels,
                      float origin_x,
                      float origin_y,
                      float origin_z)
{
    auto set3 = [&out](int slot, float a, float b, float c) {
        out.mc[slot][0] = a;
        out.mc[slot][1] = b;
        out.mc[slot][2] = c;
    };
    auto setc = [&set3](int slot, RGBColor c) {
        set3(slot, (float)(c & 0xFF) / 255.0f, (float)((c >> 8) & 0xFF) / 255.0f, (float)((c >> 16) & 0xFF) / 255.0f);
    };
    for(auto& slot : out.mc)
    {
        slot[0] = slot[1] = slot[2] = 0.0f;
    }

    const float lph = (float)std::clamp(s.health_leds_per_heart, 1, 32);
    /* Index strip mode needs each LED's order — overlay points have none, so they take the
       same fallback the LEDs use when a strip cannot be mapped. */
    const bool usable = !s.health_per_heart_indexed && HealthStripMappingUsable(grid, s.health_strip_axis);
    int flags = (usable ? 1 : 0) | (s.health_strip_invert ? 2 : 0);

    int health_mode = 0;
    if(ch(channels, ChHealth) && t.has_health_state && t.hearts_max > 1e-4f)
    {
        const float max_h = std::max(t.hearts_max, 1e-4f);
        const float cur_h = std::clamp(t.hearts, 0.0f, max_h);
        const float filled_norm = std::clamp(cur_h / max_h, 0.0f, 1.0f);
        const RGBColor low_health = (RGBColor)0x000022FF;
        const RGBColor high_health = (RGBColor)0x0000FF22;
        if(s.health_per_heart_strip)
        {
            health_mode = 2;
            const float health_norm = (t.health_max > 0.01f) ? std::clamp(t.health / t.health_max, 0.0f, 1.0f) : filled_norm;
            setc(1, LerpColor(low_health, high_health, health_norm));
            setc(2, LerpColor(low_health, high_health, filled_norm));
            set3(3, cur_h * lph, max_h * lph, 0.0f);
        }
        else if(t.health_max > 0.01f)
        {
            health_mode = 1;
            setc(1, LerpColor(low_health, high_health, std::clamp(t.health / t.health_max, 0.0f, 1.0f)));
        }
    }

    struct Bar
    {
        bool active;
        bool per_strip;
        float mix;
        float value;
        float max;
        RGBColor lo;
        RGBColor hi;
    };
    const Bar bars[3] = {
        {ch(channels, ChHunger) && t.has_health_state && t.hunger_max > 0.01f, s.hunger_per_strip, s.hunger_mix,
         t.hunger, t.hunger_max, (RGBColor)0x000020FF, (RGBColor)0x0000E0FF},
        {ch(channels, ChAir) && t.has_health_state && t.air_max > 0.01f, s.air_per_strip, s.air_mix,
         t.air, t.air_max, (RGBColor)0x0000A0FF, (RGBColor)0x00FFC040},
        {ch(channels, ChDurability) && t.has_health_state && t.has_item_durability && t.item_durability_max > 0.01f,
         s.durability_per_strip, s.durability_mix, t.item_durability, t.item_durability_max,
         (RGBColor)0x000000FF, (RGBColor)0x0000FF60},
    };
    for(int i = 0; i < 3; ++i)
    {
        const Bar& b = bars[i];
        if(!b.active)
        {
            continue;
        }
        const float norm = std::clamp(b.value / b.max, 0.0f, 1.0f);
        setc(4 + i, LerpColor(b.lo, b.hi, norm));
        set3(7 + i, std::clamp(b.mix, 0.0f, 1.0f), b.per_strip ? 1.0f : 0.0f, 1.0f);
        set3(10 + i, std::clamp(b.value, 0.0f, b.max) * lph, b.max * lph, 0.0f);
    }

    if(ch(channels, ChDamage) && t.has_damage_event && t.damage_received_ms != 0)
    {
        const unsigned long long now = NowMs();
        const unsigned long long elapsed_ms = (now > t.damage_received_ms) ? (now - t.damage_received_ms) : 0;
        const float decay_ms = std::max(100.0f, s.damage_flash_decay_s * 1000.0f);
        const float damage_t = std::clamp(1.0f - (elapsed_ms / decay_ms), 0.0f, 1.0f);
        const float damage_strength = std::clamp(t.damage_amount / 20.0f, 0.0f, 1.0f);
        const float flash = (damage_t > 0.0f)
            ? std::clamp(s.damage_flash_strength * damage_t * (0.2f + 0.8f * damage_strength), 0.0f, 1.0f)
            : 0.0f;
        float lx = 0.0f, ly = 0.0f, lz = 0.0f;
        bool directional = false;
        if(flash > 0.0f && s.damage_directional_mix > 1e-4f && t.has_player_pose)
        {
            const SpatialBasisUtils::BasisVectors basis = SpatialBasisUtils::BuildOrthonormalBasis(
                t.forward_x, t.forward_y, t.forward_z, t.up_x, t.up_y, t.up_z);
            float ndx, ndy, ndz;
            if(SpatialBasisUtils::NormalizeDirection(t.damage_dir_x, t.damage_dir_y, t.damage_dir_z, ndx, ndy, ndz))
            {
                SpatialBasisUtils::ToLocal(basis, ndx, ndy, ndz, lx, ly, lz);
                directional = true;
            }
        }
        if(directional)
        {
            flags |= 4;
        }
        set3(13, flash, std::clamp(s.damage_directional_mix, 0.0f, 1.0f), std::max(0.5f, s.damage_dir_sharpness));
        set3(14, lx, ly, lz);
    }
    set3(0, (float)flags, (float)ResolveHealthStripAxis(grid, s.health_strip_axis), (float)health_mode);
    set3(17, origin_x, origin_y, origin_z);

    /* Room Ambilight cubemap: repack [ix][iy][face] → 2D rows (face * S + iy), cols ix. */
    const GameTelemetryBridge::RoomSampleFrameChannel& rs = t.room_sample;
    const bool room = ch(channels, ChRoomAmbilight) && rs.has_frame && rs.rgba && rs.texel_flats
        && RoomSampleFrameProtocol::IsCubemapLayout(rs.size_x, rs.size_y, rs.size_z, rs.flags);
    if(room)
    {
        const int S = rs.size_x;
        {
            /* The effect field shows the whole room, but the mod only traces the directions LEDs
               point in. Fill a small atlas so every direction takes the colour of the nearest LED
               direction (the region that LED "sees"). Which LED is nearest is worked out once
               per LED layout; each new frame is then a plain colour copy. LED colours themselves
               are untouched (they come from RoomSampleMapping on the CPU). */
            constexpr int A = 64;
            const std::size_t texels = (std::size_t)A * (std::size_t)A * 6u;
            static std::mutex atlas_mu;
            static std::vector<unsigned char> atlas;
            static std::vector<std::uint32_t> nearest; /* atlas texel -> index into this layout's LED texels */
            static std::size_t layout_key = 0;
            static unsigned int atlas_frame = 0;
            static bool atlas_valid = false;
            std::lock_guard<std::mutex> lock(atlas_mu);

            const std::vector<std::uint32_t>& flats = *rs.texel_flats;
            const std::vector<unsigned char>& cols = *rs.rgba;
            std::size_t key = (std::size_t)S * 1000003u + flats.size();
            for(std::uint32_t f : flats)
            {
                key = key * 31u + f;
            }
            if(key != layout_key || nearest.size() != texels)
            {
                layout_key = key;
                atlas_valid = false;
                nearest.assign(texels, 0u);
                std::vector<float> dirs(flats.size() * 3u);
                for(std::size_t li = 0; li < flats.size(); ++li)
                {
                    const std::size_t flat = flats[li];
                    const int face = (int)(flat % 6u);
                    const std::size_t t = flat / 6u;
                    const int iy = (int)(t % (std::size_t)S);
                    const int ix = (int)(t / (std::size_t)S);
                    RoomSampleFrameProtocol::CubemapUvToDirection(face, (ix + 0.5f) / (float)S, (iy + 0.5f) / (float)S,
                                                                  dirs[li * 3], dirs[li * 3 + 1], dirs[li * 3 + 2]);
                    const float len = std::sqrt(dirs[li * 3] * dirs[li * 3] + dirs[li * 3 + 1] * dirs[li * 3 + 1]
                                                + dirs[li * 3 + 2] * dirs[li * 3 + 2]);
                    if(len > 1e-6f)
                    {
                        dirs[li * 3] /= len;
                        dirs[li * 3 + 1] /= len;
                        dirs[li * 3 + 2] /= len;
                    }
                }
                for(int face = 0; face < 6 && !flats.empty(); ++face)
                {
                    for(int iy = 0; iy < A; ++iy)
                    {
                        for(int ix = 0; ix < A; ++ix)
                        {
                            float dx = 0.0f;
                            float dy = 0.0f;
                            float dz = 0.0f;
                            RoomSampleFrameProtocol::CubemapUvToDirection(face, (ix + 0.5f) / (float)A, (iy + 0.5f) / (float)A,
                                                                          dx, dy, dz);
                            const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
                            if(len > 1e-6f)
                            {
                                dx /= len;
                                dy /= len;
                                dz /= len;
                            }
                            float best = -2.0f;
                            std::uint32_t best_i = 0;
                            for(std::size_t li = 0; li < flats.size(); ++li)
                            {
                                const float d = dx * dirs[li * 3] + dy * dirs[li * 3 + 1] + dz * dirs[li * 3 + 2];
                                if(d > best)
                                {
                                    best = d;
                                    best_i = (std::uint32_t)li;
                                }
                            }
                            nearest[((std::size_t)face * A + (std::size_t)iy) * A + (std::size_t)ix] = best_i;
                        }
                    }
                }
            }
            if(!atlas_valid || atlas_frame != rs.frame_id || atlas.size() != texels * 4u)
            {
                atlas.assign(texels * 4u, 0);
                if(!flats.empty() && cols.size() >= flats.size() * 4u)
                {
                    for(std::size_t ti = 0; ti < texels; ++ti)
                    {
                        const std::size_t c = (std::size_t)nearest[ti] * 4u;
                        std::copy(cols.begin() + (std::ptrdiff_t)c, cols.begin() + (std::ptrdiff_t)(c + 4u),
                                  atlas.begin() + (std::ptrdiff_t)(ti * 4u));
                    }
                }
                atlas_frame = rs.frame_id;
                atlas_valid = true;
            }
            out.tex_w = A;
            out.tex_h = A * 6;
            out.atlas_rgba = atlas;
            set3(15, rs.effect_origin_x, rs.effect_origin_y, rs.effect_origin_z);
            set3(18, rs.heading_offset_deg, 0.0f, 0.0f);
            set3(16, std::clamp(rs.room_to_world_scale, 0.005f, 0.80f), (float)A, 1.0f);
        }
    }
    if(out.atlas_rgba.empty())
    {
        out.tex_w = 1;
        out.tex_h = 1;
        out.atlas_rgba.assign(4, 0);
    }
    return true;
}

void ApplyFabricGameEffectChrome(SpatialEffect3D* effect)
{
    if(!effect)
    {
        return;
    }
    effect->SetControlGroupVisibility(effect->speed_slider, effect->speed_label, QStringLiteral("Speed:"), false);
    effect->SetControlGroupVisibility(effect->frequency_slider, effect->frequency_label, QStringLiteral("Frequency:"), false);
    effect->SetControlGroupVisibility(effect->detail_slider, effect->detail_label, QStringLiteral("Detail:"), false);
    effect->SetControlGroupVisibility(effect->size_slider, effect->size_label, QStringLiteral("Size:"), false);
    effect->SetControlGroupVisibility(effect->scale_slider, effect->scale_label, QStringLiteral("Scale:"), false);

    effect->SetControlGroupVisibility(effect->brightness_slider, effect->brightness_label, QStringLiteral("Brightness:"), true);
    effect->SetControlGroupVisibility(effect->intensity_slider, effect->intensity_label, QStringLiteral("Intensity:"), false);
    effect->SetControlGroupVisibility(effect->sharpness_slider, effect->sharpness_label, QStringLiteral("Sharpness:"), false);

    if(effect->surfaces_section)
    {
        effect->surfaces_section->setVisible(false);
    }
    if(effect->geometry_section)
    {
        effect->geometry_section->setVisible(false);
    }
    if(effect->position_offset_group)
    {
        effect->position_offset_group->setVisible(false);
    }
    if(effect->edge_shape_group)
    {
        effect->edge_shape_group->setVisible(false);
    }
    if(effect->path_plane_group)
    {
        effect->path_plane_group->setVisible(false);
    }

    effect->RefreshAdvancedSectionVisibility();
}

}
