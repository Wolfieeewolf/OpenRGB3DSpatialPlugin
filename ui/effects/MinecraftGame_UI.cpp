// SPDX-License-Identifier: GPL-2.0-or-later

#include "Minecraft/MinecraftGame.h"

#include "DisplayPlane3D.h"
#include "DisplayPlaneManager.h"
#include "EffectUiRows.h"
#include "MinecraftStatusCard.h"
#include "PluginCardSection.h"
#include "PluginUiUtils.h"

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

/** One colour or a bar, and which way the bar runs. */
static void AddVitalRows(QVBoxLayout* layout, QWidget* panel, Settings& s)
{
    QComboBox* const as = AddComboRow(layout, QObject::tr("Show as"));
    as->addItems({QObject::tr("One colour"), QObject::tr("Bar across the room"), QObject::tr("Bar on each device")});
    as->setToolTip(QObject::tr("One colour: every light changes from full to empty. Bar across the room: one big bar over all "
                               "your lights. Bar on each device: every keyboard, strip or fan has its own bar."));
    as->setCurrentIndex(s.vital_as);

    QComboBox* const axis = AddComboRow(layout, QObject::tr("Bar runs"));
    axis->addItems({QObject::tr("The longest way"), QObject::tr("Left to right"), QObject::tr("Floor to ceiling"),
                    QObject::tr("Front to back")});
    axis->setCurrentIndex(s.bar_axis);
    QObject::connect(axis, &QComboBox::currentIndexChanged, panel, [&s](int now) { s.bar_axis = now; });

    EffectCheckRow* const reversed = EffectUiRows::AppendCheckRow(layout, QObject::tr("Start from the other end"), s.bar_reversed);
    reversed->bindToggled(panel, [&s](bool on) { s.bar_reversed = on; });

    const std::function<void(int)> show = [axis, reversed](int now) {
        axis->parentWidget()->setEnabled(now == VitalBarInRoom);
        reversed->setEnabled(now != VitalOneColour);
    };
    show(s.vital_as);
    QObject::connect(as, &QComboBox::currentIndexChanged, panel, [&s, show](int now) {
        s.vital_as = now;
        show(now);
    });
}

static QWidget* CreateSettingsWidget(QWidget* parent, Settings& s, Shows shows)
{
    QWidget* const panel = new QWidget(parent);
    QVBoxLayout* const content_layout = new QVBoxLayout(panel);
    content_layout->setContentsMargins(0, 0, 0, 0);

    if(shows == Shows::Damage)
    {
        QVBoxLayout* damage_layout = EffectUiRows::AppendSectionBody(content_layout, QObject::tr("Damage"));
        PluginCardSection::SetTabFor(damage_layout->parentWidget(), QObject::tr("Game"));
        AddPctSlider(damage_layout, panel, QObject::tr("Strength"), &s.damage_flash_strength)
            ->setToolTip(QObject::tr("How red a hit turns your lights. Hard hits always show more than small ones."));
        AddSliderRow(damage_layout, panel, QObject::tr("Fade out"), 100, 900, (int)std::lround(s.damage_flash_decay_s * 1000.0f),
                     [&s](int x) { s.damage_flash_decay_s = x / 1000.0f; }, QStringLiteral(" ms"));
        EffectSliderRow* const side = AddPctSlider(damage_layout, panel, QObject::tr("From the hit's side"), &s.damage_directional_mix);
        side->setToolTip(QObject::tr("How much stronger the red is on the side the hit came from. 0% = the whole room alike."));
        EffectSliderRow* const focus = AddSliderRow(damage_layout, panel, QObject::tr("Focus"), 50, 500,
                                                    (int)std::lround(s.damage_dir_sharpness * 100.0f),
                                                    [&s](int x) { s.damage_dir_sharpness = x / 100.0f; }, QStringLiteral("%"));
        focus->setToolTip(QObject::tr("Higher keeps the red closer to where the hit came from."));
        focus->setEnabled(s.damage_directional_mix > 0.0f);
        QObject::connect(side->spinBox(), &QSpinBox::valueChanged, focus, [focus](int now) { focus->setEnabled(now > 0); });
    }
    else if(shows != Shows::RoomAmbilight)
    {
        QVBoxLayout* vital_layout = EffectUiRows::AppendSectionBody(content_layout, QObject::tr("Look"));
        PluginCardSection::SetTabFor(vital_layout->parentWidget(), QObject::tr("Game"));
        AddVitalRows(vital_layout, panel, s);
    }
    else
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
                            Shows shows,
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

    QWidget* settings_widget = CreateSettingsWidget(w, settings, shows);
    layout->addWidget(settings_widget);
    WireChildWidgetsToParametersChanged(settings_widget, on_changed);

    return w;
}

}
