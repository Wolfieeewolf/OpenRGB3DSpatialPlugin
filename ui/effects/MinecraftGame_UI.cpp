// SPDX-License-Identifier: GPL-2.0-or-later

#include "Minecraft/MinecraftGame.h"

#include "DisplayPlane3D.h"
#include "DisplayPlaneManager.h"
#include "EffectUiRows.h"
#include "MinecraftStatusCard.h"
#include "PluginCardSection.h"
#include "PluginUiUtils.h"
#include "SpatialEffect3D.h"
#include "ui_MinecraftGameSettingsScroll.h"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QScrollArea>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>

namespace MinecraftGame
{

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
    if(HasChannel(channels, ChHealth) || HasChannel(channels, ChHunger) || HasChannel(channels, ChAir) || HasChannel(channels, ChDurability))
    {
        if(QVBoxLayout* body = EffectUiRows::AppendCollapsibleSectionBody(content_layout, QStringLiteral("Vitals")))
        {
            vitals_layout = body;
            PluginCardSection::SetTabFor(body->parentWidget(), QObject::tr("Game"));
        }
    }
    if(HasChannel(channels, ChHealth))
    {
        AddCheckRow(vitals_layout, panel, "One heart per stretch of strip", s.health_per_heart_strip,
                    [&s](bool v) { s.health_per_heart_strip = v; });

        AddCheckRow(vitals_layout, panel, "Use LED order (any controller)", s.health_per_heart_indexed,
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
    const bool has_health_controls = HasChannel(channels, ChHealth);
    const bool has_non_health_per_strip =
        HasChannel(channels, ChHunger) || HasChannel(channels, ChAir) || HasChannel(channels, ChDurability);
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
        QVBoxLayout* damage_layout = content_layout;
        if(QVBoxLayout* body = EffectUiRows::AppendCollapsibleSectionBody(content_layout, QStringLiteral("Damage")))
        {
            damage_layout = body;
            PluginCardSection::SetTabFor(body->parentWidget(), QObject::tr("Game"));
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

    if(HasChannel(channels, ChRoomAmbilight))
    {
        QVBoxLayout* room_layout = content_layout;
        if(QVBoxLayout* body = EffectUiRows::AppendCollapsibleSectionBody(content_layout, QStringLiteral("Picture")))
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
        /* LED colours come from six pictures the game draws around the player. */
        if(QComboBox* size = AddComboRow(room_layout, QStringLiteral("Picture size")))
        {
            size->setToolTip(QStringLiteral(
                "Size of each of the six pictures the game draws around you (one per frame, in turn). "
                "Bigger = finer detail for dense LEDs; costs more GPU time per frame."));
            for(int px : {32, 64, 96, 128, 192, 256, 384, 512, 768, 1024, 1536, 2048})
            {
                size->addItem(QStringLiteral("%1 \u00D7 %1").arg(px), px);
            }
            int sel = std::max(0, size->findData(512));
            for(int i = 0; i < size->count(); i++)
            {
                if(size->itemData(i).toInt() == s.room_ambilight_six_view_size)
                {
                    sel = i;
                }
            }
            size->setCurrentIndex(sel);
            QObject::connect(size, QOverload<int>::of(&QComboBox::currentIndexChanged), panel, [&s, size](int idx) {
                if(idx >= 0)
                {
                    s.room_ambilight_six_view_size = size->itemData(idx).toInt();
                }
            });
        }
        if(QComboBox* read = AddComboRow(room_layout, QStringLiteral("Read-back size")))
        {
            read->setToolTip(QStringLiteral(
                "Each picture is averaged down to this on the graphics card before it is copied back, so only a "
                "little data leaves the GPU and every LED gets a smooth average of its spot. Larger than the "
                "picture size has no effect. 256 suits most setups; higher only helps very dense LEDs."));
            for(int px : {64, 128, 256, 512, 1024})
            {
                read->addItem(QStringLiteral("%1 \u00D7 %1").arg(px), px);
            }
            int sel = 2;
            for(int i = 0; i < read->count(); i++)
            {
                if(read->itemData(i).toInt() == s.room_ambilight_six_view_read)
                {
                    sel = i;
                }
            }
            read->setCurrentIndex(sel);
            QObject::connect(read, QOverload<int>::of(&QComboBox::currentIndexChanged), panel, [&s, read](int idx) {
                if(idx >= 0)
                {
                    s.room_ambilight_six_view_read = read->itemData(idx).toInt();
                }
            });
        }
    }

    return scroll;
}

QWidget* CreateEffectWidget(QWidget* parent,
                            const QString& title,
                            Settings& settings,
                            std::uint32_t channels,
                            const std::function<void()>& on_changed)
{
    (void)title; /* the layer card shows the name */
    QWidget* w = new QWidget(parent);
    QVBoxLayout* layout = new QVBoxLayout(w);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    /* Status first: connected?, vitals, what Room Ambilight is doing, rates, a short log.
       Folded, its header still says how the link is doing. */
    PluginCardSection* status = new PluginCardSection(QObject::tr("Status"), w);
    status->setTab(QObject::tr("Game"));
    MinecraftStatusCard* status_card = new MinecraftStatusCard(status);
    status->body()->addWidget(status_card);
    QObject::connect(status_card, &MinecraftStatusCard::summaryChanged, status, &PluginCardSection::setSummary);
    layout->addWidget(status);

    QWidget* settings_widget = CreateSettingsWidget(w, settings, channels);
    if(settings_widget)
    {
        layout->addWidget(settings_widget);
        WireChildWidgetsToParametersChanged(settings_widget, on_changed);
    }

    return w;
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

    effect->SetControlGroupVisibility(effect->brightness_slider, effect->brightness_label, QStringLiteral("Brightness:"), true);
    effect->SetControlGroupVisibility(effect->intensity_slider, effect->intensity_label, QStringLiteral("Intensity:"), false);
    effect->SetControlGroupVisibility(effect->sharpness_slider, effect->sharpness_label, QStringLiteral("Sharpness:"), false);

    if(effect->surfaces_section)
    {
        effect->surfaces_section->setVisible(false);
    }
    /* Game looks don't use the colour stops, pattern kernels or height bands. */
    if(effect->colors_patterns_section)
    {
        effect->colors_patterns_section->setVisible(false);
    }
    if(effect->band_modulation_section)
    {
        effect->band_modulation_section->setVisible(false);
    }
    /* The game panel brings its own sections; no "Effect-specific settings" wrapper. */
    if(PluginCardSection* wrapper = qobject_cast<PluginCardSection*>(effect->effect_specific_section))
    {
        wrapper->setFlat(true);
    }

    effect->RefreshAdvancedSectionVisibility();
}

}
