// SPDX-License-Identifier: GPL-2.0-or-later

#include "Minecraft/MinecraftGame.h"

#include "DisplayPlane3D.h"
#include "DisplayPlaneManager.h"
#include "EffectUiRows.h"
#include "MinecraftStatusCard.h"
#include "PluginCardSection.h"
#include "PluginUiUtils.h"
#include "SpatialEffect3D.h"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>

namespace MinecraftGame
{

static void WireChildWidgetsToParametersChanged(QWidget* root, const std::function<void()>& on_changed)
{
    for(QCheckBox* cb : root->findChildren<QCheckBox*>())
    {
        QObject::connect(cb, &QCheckBox::toggled, root, [on_changed](bool) { on_changed(); });
    }
    for(QSpinBox* sp : root->findChildren<QSpinBox*>())
    {
        QObject::connect(sp, &QSpinBox::valueChanged, root, [on_changed](int) { on_changed(); });
    }
    for(QComboBox* combo : root->findChildren<QComboBox*>())
    {
        QObject::connect(combo, &QComboBox::currentIndexChanged, root, [on_changed](int) { on_changed(); });
    }
}

static EffectSliderRow* AddSliderRow(QVBoxLayout* layout,
                                     QWidget* panel,
                                     const QString& caption,
                                     int min,
                                     int max,
                                     int value,
                                     const std::function<void(int)>& apply,
                                     const QString& unit = QString())
{
    EffectSliderRow* row = EffectUiRows::AppendSliderRow(layout, caption, min, max, value);
    row->spinBox()->setSuffix(unit);
    row->bindValueChanged(panel, apply, nullptr);
    return row;
}

static EffectSliderRow* AddPctSlider(QVBoxLayout* layout, QWidget* panel, const QString& caption, float* v)
{
    return AddSliderRow(layout,
                        panel,
                        caption,
                        0,
                        100,
                        (int)std::lround(std::clamp(*v, 0.0f, 1.0f) * 100.0f),
                        [v](int x) { *v = std::clamp(x / 100.0f, 0.0f, 1.0f); },
                        QStringLiteral("%"));
}

static QComboBox* AddComboRow(QVBoxLayout* layout, const QString& caption)
{
    EffectLabeledComboRow* row = EffectUiRows::AppendComboRow(layout, caption);
    QComboBox* combo = row->combo();
    /* Long entries (display names) must not force the panel wider than the dock. */
    combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    combo->setMinimumContentsLength(8);
    combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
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
    row->bindValueChanged(panel, apply);
}

static void AddCheckRow(QVBoxLayout* layout,
                        QWidget* panel,
                        const QString& text,
                        bool checked,
                        const std::function<void(bool)>& apply)
{
    EffectUiRows::AppendCheckRow(layout, text, checked)->bindToggled(panel, apply);
}

/** Which way a unit's LEDs run, for everything shown per strip. */
static void AddStripDirectionRows(QVBoxLayout* layout, QWidget* panel, Settings& s)
{
    QComboBox* const axis = AddComboRow(layout, QStringLiteral("Strip axis"));
    axis->addItem(QStringLiteral("Auto (longest span)"));
    axis->addItem(QStringLiteral("Along X"));
    axis->addItem(QStringLiteral("Along Y"));
    axis->addItem(QStringLiteral("Along Z"));
    axis->setCurrentIndex(std::clamp(s.health_strip_axis, 0, 3));
    axis->setToolTip(QStringLiteral("Which way along the room the LEDs of one heart or unit are filled. "
                                    "Auto takes the direction your lights stretch the furthest."));
    QObject::connect(axis, &QComboBox::currentIndexChanged, panel,
                     [&s](int idx) { s.health_strip_axis = idx; });
    AddCheckRow(layout, panel, QStringLiteral("Invert strip direction"), s.health_strip_invert,
                [&s](bool v) { s.health_strip_invert = v; });
}

static QWidget* CreateSettingsWidget(QWidget* parent, Settings& s, std::uint32_t channels)
{
    QWidget* const panel = new QWidget(parent);
    QVBoxLayout* const content_layout = new QVBoxLayout(panel);
    content_layout->setContentsMargins(0, 0, 0, 0);

    QVBoxLayout* vitals_layout = content_layout;
    if(HasChannel(channels, ChHealth) || HasChannel(channels, ChHunger) || HasChannel(channels, ChAir) || HasChannel(channels, ChDurability))
    {
        vitals_layout = EffectUiRows::AppendSectionBody(content_layout, QStringLiteral("Vitals"));
        PluginCardSection::SetTabFor(vitals_layout->parentWidget(), QObject::tr("Game"));
    }
    if(HasChannel(channels, ChHealth))
    {
        AddCheckRow(vitals_layout, panel, QStringLiteral("One heart per stretch of strip"), s.health_per_heart_strip,
                    [&s](bool v) { s.health_per_heart_strip = v; });

        AddCheckRow(vitals_layout, panel, QStringLiteral("Use LED order (any controller)"), s.health_per_heart_indexed,
                    [&s](bool v) { s.health_per_heart_indexed = v; });

        AddSpinRow(vitals_layout,
                   panel,
                   QStringLiteral("LEDs per heart"),
                   1,
                   32,
                   std::clamp(s.health_leds_per_heart, 1, 32),
                   [&s](int v) { s.health_leds_per_heart = std::clamp(v, 1, 32); });
        AddStripDirectionRows(vitals_layout, panel, s);
    }
    else if(HasChannel(channels, ChHunger) || HasChannel(channels, ChAir) || HasChannel(channels, ChDurability))
    {
        AddSpinRow(vitals_layout,
                   panel,
                   QStringLiteral("LEDs per unit"),
                   1,
                   32,
                   s.health_leds_per_heart,
                   [&s](int v) { s.health_leds_per_heart = v; },
                   QStringLiteral("How many LEDs show one unit (food, breath bubble, durability point)."));
        AddStripDirectionRows(vitals_layout, panel, s);
    }
    const QString strip_ref = HasChannel(channels, ChHealth)
        ? QStringLiteral(" (uses strip/index settings above)")
        : QStringLiteral(" (uses strip axis above)");

    if(HasChannel(channels, ChHunger))
    {
        AddCheckRow(vitals_layout, panel,
                    QStringLiteral("Per-strip hunger") + strip_ref,
                    s.hunger_per_strip,
                    [&s](bool v) { s.hunger_per_strip = v; });
        AddPctSlider(vitals_layout, panel, QStringLiteral("Hunger gradient strength"), &s.hunger_mix);
    }
    if(HasChannel(channels, ChAir))
    {
        AddCheckRow(vitals_layout, panel,
                    QStringLiteral("Per-strip air") + strip_ref,
                    s.air_per_strip,
                    [&s](bool v) { s.air_per_strip = v; });
        AddPctSlider(vitals_layout, panel, QStringLiteral("Air gradient strength"), &s.air_mix);
    }
    if(HasChannel(channels, ChDurability))
    {
        AddCheckRow(vitals_layout, panel,
                    QStringLiteral("Per-strip durability") + strip_ref,
                    s.durability_per_strip,
                    [&s](bool v) { s.durability_per_strip = v; });
        AddPctSlider(vitals_layout, panel, QStringLiteral("Item durability gradient strength"), &s.durability_mix);
    }

    if(HasChannel(channels, ChDamage))
    {
        QVBoxLayout* damage_layout = EffectUiRows::AppendSectionBody(content_layout, QStringLiteral("Damage"));
        PluginCardSection::SetTabFor(damage_layout->parentWidget(), QObject::tr("Game"));
        AddPctSlider(damage_layout, panel, QStringLiteral("Directional hit (vs uniform)"), &s.damage_directional_mix);
        AddSliderRow(damage_layout, panel, QStringLiteral("Damage direction sharpness"), 50, 500, (int)std::lround(s.damage_dir_sharpness * 100.0f),
                     [&s](int x) { s.damage_dir_sharpness = std::clamp(x / 100.0f, 0.5f, 5.0f); },
                     QStringLiteral("%"));
        AddSliderRow(damage_layout, panel, QStringLiteral("Damage flash decay (ms)"), 100, 900, (int)std::lround(std::clamp(s.damage_flash_decay_s, 0.10f, 0.90f) * 1000.0f),
                     [&s](int x) { s.damage_flash_decay_s = std::clamp(x / 1000.0f, 0.10f, 0.90f); });
        AddPctSlider(damage_layout, panel, QStringLiteral("Damage flash strength"), &s.damage_flash_strength);
    }

    if(HasChannel(channels, ChRoomAmbilight))
    {
        QVBoxLayout* colour_layout = EffectUiRows::AppendSectionBody(content_layout, QStringLiteral("Game colours"));
        PluginCardSection::SetTabFor(colour_layout->parentWidget(), QObject::tr("Colour"));
        AddPctSlider(colour_layout, panel, QStringLiteral("Colour boost"), &s.room_ambilight_colour_boost)
            ->setToolTip(QStringLiteral(
                "Gives pale colours their full colour back without making them darker. Minecraft's sky is a very pale "
                "blue that LEDs show as white. 0% = exactly the game's colours; clouds and snow stay white."));

        QVBoxLayout* room_layout = EffectUiRows::AppendSectionBody(content_layout, QStringLiteral("Picture"));
        QLabel* hint = new QLabel(
            QStringLiteral("Set this effect's origin to a reference point at your eye height."), panel);
        hint->setToolTip(QStringLiteral(
            "Place a reference point where your head is when you play and set this effect's 3D origin there. "
            "The room turns with the player: room +X = look right, +Y = up, straight ahead = the room's front "
            "(-Z) or, with Facing, toward the screen you play on."));
        hint->setWordWrap(true);
        PluginUiApplyMutedSecondaryLabel(hint);
        room_layout->addWidget(hint);
        QComboBox* facing = AddComboRow(room_layout, QStringLiteral("Facing"));
        facing->setToolTip(QStringLiteral(
            "Which way is straight ahead in the game. Room front: the room's -Z wall. Toward a display: "
            "from your reference point to that screen's centre (use the screen you play on, e.g. an "
            "angled side monitor)."));
        facing->addItem(QStringLiteral("Room front (-Z)"), -2);
        for(DisplayPlane3D* p : DisplayPlaneManager::instance()->GetDisplayPlanes())
        {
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
        QObject::connect(facing, &QComboBox::currentIndexChanged, panel, [&s, facing](int idx) {
            if(idx <= 0)
            {
                s.room_ambilight_facing = 0;
                return;
            }
            s.room_ambilight_facing = 1;
            s.room_ambilight_facing_display_id = facing->itemData(idx).toInt();
        });
        AddPctSlider(room_layout, panel, QStringLiteral("Real distance"), &s.room_ambilight_real_distance)
            ->setToolTip(QStringLiteral(
                "Puts the game in your room at its real size, 1 block = 1 metre: walls, ground and torches light up "
                "where they are, air stays dark, and the sky and far view show at the ceiling. "
                "0% = every light shows what the game has in its direction, however far away."));
        /* LED colours come from six pictures the game draws around the player. */
        QComboBox* size = AddComboRow(room_layout, QStringLiteral("Picture size"));
        size->setToolTip(QStringLiteral(
            "Size of each of the six pictures the game draws around you (one per frame, in turn). "
            "Bigger = finer detail for dense LEDs; costs more GPU time per frame."));
        for(int px : {32, 64, 96, 128, 192, 256, 384, 512, 768, 1024, 1536, 2048})
        {
            size->addItem(QStringLiteral("%1 \u00D7 %1").arg(px), px);
        }
        size->setCurrentIndex(size->findData(s.room_ambilight_six_view_size));
        QObject::connect(size, &QComboBox::currentIndexChanged, panel, [&s, size](int idx) {
            if(idx >= 0)
            {
                s.room_ambilight_six_view_size = size->itemData(idx).toInt();
            }
        });
        QComboBox* read = AddComboRow(room_layout, QStringLiteral("Read-back size"));
        read->setToolTip(QStringLiteral(
            "Each picture is averaged down to this on the graphics card before it is copied back, so only a "
            "little data leaves the GPU and every LED gets a smooth average of its spot. Larger than the "
            "picture size has no effect. 256 suits most setups; higher only helps very dense LEDs."));
        for(int px : {64, 128, 256, 512, 1024})
        {
            read->addItem(QStringLiteral("%1 \u00D7 %1").arg(px), px);
        }
        read->setCurrentIndex(read->findData(s.room_ambilight_six_view_read));
        QObject::connect(read, &QComboBox::currentIndexChanged, panel, [&s, read](int idx) {
            if(idx >= 0)
            {
                s.room_ambilight_six_view_read = read->itemData(idx).toInt();
            }
        });
    }

    return panel;
}

QWidget* CreateEffectWidget(QWidget* parent,
                            Settings& settings,
                            std::uint32_t channels,
                            const std::function<void()>& on_changed)
{
    QWidget* w = new QWidget(parent);
    QVBoxLayout* layout = new QVBoxLayout(w);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    /* Status first: connected?, vitals, what Room Ambilight is doing, rates, a short log. */
    PluginCardSection* status = new PluginCardSection(QObject::tr("Status"), w);
    status->setTab(QObject::tr("Game"));
    MinecraftStatusCard* status_card = new MinecraftStatusCard(status);
    status->body()->addWidget(status_card);
    QObject::connect(status_card, &MinecraftStatusCard::summaryChanged, status, &PluginCardSection::setSummary);
    layout->addWidget(status);

    QWidget* settings_widget = CreateSettingsWidget(w, settings, channels);
    layout->addWidget(settings_widget);
    WireChildWidgetsToParametersChanged(settings_widget, on_changed);

    return w;
}

void ApplyFabricGameEffectChrome(SpatialEffect3D* effect)
{
    effect->SetControlGroupVisibility(effect->speed_slider, QStringLiteral("Speed:"), false);
    effect->SetControlGroupVisibility(effect->frequency_slider, QStringLiteral("Frequency:"), false);
    effect->SetControlGroupVisibility(effect->detail_slider, QStringLiteral("Detail:"), false);
    effect->SetControlGroupVisibility(effect->size_slider, QStringLiteral("Pattern size:"), false);

    effect->SetControlGroupVisibility(effect->brightness_slider, QStringLiteral("Brightness:"), true);
    effect->SetControlGroupVisibility(effect->intensity_slider, QStringLiteral("Intensity:"), false);
    effect->SetControlGroupVisibility(effect->sharpness_slider, QStringLiteral("Sharpness:"), false);

    effect->surfaces_section->setVisible(false);
    /* Game looks don't use the colour stops, pattern kernels or height bands. */
    effect->colors_patterns_section->setVisible(false);
    effect->band_modulation_section->setVisible(false);
    /* The game panel brings its own sections; no "Effect-specific settings" wrapper. */
    if(PluginCardSection* wrapper = qobject_cast<PluginCardSection*>(effect->effect_specific_section))
    {
        wrapper->setFlat(true);
    }

    effect->RefreshAdvancedSectionVisibility();
}

}
