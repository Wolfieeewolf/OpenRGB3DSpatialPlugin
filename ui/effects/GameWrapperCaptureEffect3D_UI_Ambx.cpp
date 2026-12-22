// SPDX-License-Identifier: GPL-2.0-or-later
// amBX parts of the Game wrapper panel: Live radars, the Lights table, the Feel tab.

#include "GameWrapperCaptureEffect3D.h"
#include "Game/AmbxHapticsOutput.h"
#include "GameWrapperCaptureWidgets.h"
#include "EffectSliderRow.h"
#include "PluginCard.h"
#include "PluginTheme.h"
#include "ControllerDisplayUtils.h"
#include "GameWrapperCaptureEffect3D_UI_Helpers.h"
#include "SpatialLighting/SpatialLightingSceneProvider.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace
{

/** Signature of the placed controller list; rows rebuild only when it changes. */
QString AmbxPinListSignature()
{
    QString sig;
    SpatialLightingSceneProvider* provider = SpatialLightingSceneProvider::instance();
    const std::vector<std::unique_ptr<ControllerTransform>>* list =
        provider ? provider->controllers() : nullptr;
    if(!list)
    {
        return sig;
    }
    for(const std::unique_ptr<ControllerTransform>& t : *list)
    {
        sig += QString::fromStdString(GameWrapperCapture::AmbxPinKey(t.get())) + QLatin1Char('\n');
    }
    return sig;
}

struct ZoneOpt
{
    const char* label;
    int cell;
};
const ZoneOpt kZones[] = {
    {"Auto", -1}, {"N", 1}, {"NE", 2}, {"E", 5}, {"SE", 8}, {"S", 7},
    {"SW", 6}, {"W", 3}, {"NW", 0}, {"Centre", 4}};

QString ZoneLabel(int cell)
{
    for(const ZoneOpt& z : kZones)
    {
        if(z.cell == cell)
            return QString::fromLatin1(z.label);
    }
    return QStringLiteral("Auto");
}

void SetMuted(QLabel* label)
{
    QPalette pal = label->palette();
    pal.setColor(QPalette::WindowText, PluginTheme::MutedText(pal));
    label->setPalette(pal);
}

/* Compass cells NW0 N1 NE2 / W3 C4 E5 / SW6 S7 SE8: the west column is left, the east column
   right, the centre column both (as AmbxHapticsOutput drives the kit). */
constexpr int kLeft[3] = {0, 3, 6};
constexpr int kRight[3] = {2, 5, 8};
constexpr int kCentre[3] = {1, 4, 7};

float SideMax(const std::array<float, 9>& v, const int (&side)[3])
{
    float m = 0.f;
    for(int i = 0; i < 3; ++i)
        m = std::max({m, v[(std::size_t)side[i]], v[(std::size_t)kCentre[i]]});
    return m;
}

} // namespace


void GameWrapperCaptureEffect3D::RebuildAmbxPinRows()
{
    if(!ambx_pins_layout_)
        return;
    const QString sig = AmbxPinListSignature();
    if(sig == ambx_pins_sig_ && ambx_pins_layout_->count() > 0)
        return;
    ambx_pins_sig_ = sig;
    while(QLayoutItem* item = ambx_pins_layout_->takeAt(0))
    {
        if(item->widget())
            item->widget()->deleteLater();
        delete item;
    }

    SpatialLightingSceneProvider* provider = SpatialLightingSceneProvider::instance();
    const std::vector<std::unique_ptr<ControllerTransform>>* list =
        provider ? provider->controllers() : nullptr;
    if(!list || list->empty())
    {
        QLabel* empty = new QLabel(QStringLiteral("No lights placed in the room yet."), ambx_pins_host_);
        empty->setWordWrap(true);
        SetMuted(empty);
        ambx_pins_layout_->addWidget(empty);
        if(ambx_lights_card_)
            ambx_lights_card_->setStatus(QString(), PluginTheme::Status::Off);
        return;
    }

    QStringList labels;
    for(std::size_t i = 0; i < list->size(); ++i)
        labels << ControllerDisplay::FormatControllerTransformLabel((*list)[i].get(), (int)i);
    const QStringList names = GameWrapperCaptureUi::LightNames(labels);

    int index = 0;
    int shown = 0;
    for(const std::unique_ptr<ControllerTransform>& t : *list)
    {
        const std::string key = GameWrapperCapture::AmbxPinKey(t.get());
        const int my_index = index++;
        if(key.empty())
            continue;
        GameWrapperCapture::AmbxPin pin;
        const std::map<std::string, GameWrapperCapture::AmbxPin>::const_iterator found =
            capture_settings_.ambx_pins.find(key);
        if(found != capture_settings_.ambx_pins.end())
            pin = found->second;
        const QString name = names.value(my_index);

        /* One line per light: on / name · zone · brightness · expand. The pin editor opens under it. */
        QWidget* row = new QWidget(ambx_pins_host_);
        QVBoxLayout* row_l = new QVBoxLayout(row);
        row_l->setContentsMargins(0, 0, 0, 0);
        row_l->setSpacing(2);
        QHBoxLayout* line = new QHBoxLayout();
        line->setSpacing(8);
        QCheckBox* use = new QCheckBox(row);
        use->setText(use->fontMetrics().elidedText(name, Qt::ElideRight, 220));
        use->setChecked(pin.enabled);
        use->setToolTip(QStringLiteral("%1\nLight it in amBX games.").arg(name));
        use->setAccessibleName(QStringLiteral("Use %1 in amBX games").arg(name));
        use->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        QLabel* zone_text = new QLabel(row);
        QLabel* bright_text = new QLabel(row);
        SetMuted(zone_text);
        SetMuted(bright_text);
        bright_text->setMinimumWidth(bright_text->fontMetrics().horizontalAdvance(QStringLiteral("100%")));
        bright_text->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        QToolButton* expand = new QToolButton(row);
        expand->setAutoRaise(true);
        expand->setCheckable(true);
        expand->setArrowType(Qt::RightArrow);
        expand->setToolTip(QStringLiteral("Pin this light to a place or dim it"));
        expand->setAccessibleName(QStringLiteral("Edit %1").arg(name));
        line->addWidget(use, 1);
        line->addWidget(zone_text);
        line->addWidget(bright_text);
        line->addWidget(expand);
        row_l->addLayout(line);

        QWidget* detail = new QWidget(row);
        QVBoxLayout* detail_l = new QVBoxLayout(detail);
        detail_l->setContentsMargins(24, 0, 0, 6);
        detail_l->setSpacing(4);
        QHBoxLayout* zone_line = new QHBoxLayout();
        QLabel* zone_caption = new QLabel(QStringLiteral("Place"), detail);
        QComboBox* zone = new QComboBox(detail);
        for(const ZoneOpt& z : kZones)
            zone->addItem(QString::fromLatin1(z.label), z.cell);
        zone->setCurrentIndex(std::max(0, zone->findData(pin.zone)));
        zone->setToolTip(QStringLiteral("Auto follows the light's place in the room; a compass point pins it there."));
        zone->setAccessibleName(QStringLiteral("amBX place for %1").arg(name));
        zone_caption->setBuddy(zone);
        zone_line->addWidget(zone_caption);
        zone_line->addWidget(zone, 1);
        detail_l->addLayout(zone_line);
        EffectSliderRow* bright = new EffectSliderRow(detail);
        bright->setCaptionText(QStringLiteral("Brightness"));
        bright->setSuffix(QStringLiteral(" %"));
        bright->configure(0, 100, pin.brightness,
                          EffectSpinOverSliderTip(QStringLiteral("Brightness of this light in amBX games")));
        detail_l->addWidget(bright);
        QPushButton* reset = new QPushButton(QStringLiteral("Back to auto"), detail);
        reset->setToolTip(QStringLiteral("On, Auto place, full brightness"));
        detail_l->addWidget(reset, 0, Qt::AlignLeft);
        detail->hide();
        row_l->addWidget(detail);

        auto show_state = [use, zone, bright, zone_text, bright_text, reset]() {
            const bool on = use->isChecked();
            const int b = bright->spinBox() ? bright->spinBox()->value() : 100;
            zone_text->setText(on ? zone->currentText() : QStringLiteral("Off"));
            bright_text->setText(on ? QStringLiteral("%1%").arg(b) : QString());
            zone->setEnabled(on);
            bright->setEnabled(on);
            reset->setEnabled(!(on && zone->currentData().toInt() == -1 && b == 100));
        };
        show_state();

        auto apply = [this, key, use, zone, bright, show_state]() {
            GameWrapperCapture::AmbxPin p;
            p.enabled = use->isChecked();
            p.zone = zone->currentData().toInt();
            p.brightness = bright->spinBox() ? bright->spinBox()->value() : 100;
            show_state();
            if(p.IsDefault())
                capture_settings_.ambx_pins.erase(key);
            else
                capture_settings_.ambx_pins[key] = p;
            emit ParametersChanged();
        };
        QObject::connect(use, &QCheckBox::toggled, this, apply);
        QObject::connect(zone, QOverload<int>::of(&QComboBox::currentIndexChanged), this, apply);
        if(QSpinBox* spin = bright->spinBox())
            QObject::connect(spin, QOverload<int>::of(&QSpinBox::valueChanged), this, apply);
        QObject::connect(reset, &QPushButton::clicked, this, [use, zone, bright, apply]() {
            {
                QSignalBlocker b1(use);
                QSignalBlocker b2(zone);
                use->setChecked(true);
                zone->setCurrentIndex(0);
            }
            if(QSpinBox* spin = bright->spinBox())
            {
                QSignalBlocker b3(spin);
                spin->setValue(100);
            }
            bright->syncSliderValue(100);
            apply();
        });
        QObject::connect(expand, &QToolButton::toggled, detail, [expand, detail](bool open) {
            expand->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
            detail->setVisible(open);
        });

        row->setContextMenuPolicy(Qt::CustomContextMenu);
        QObject::connect(row, &QWidget::customContextMenuRequested, row, [row, use, zone, reset](const QPoint& pos) {
            QMenu menu(row);
            QAction* toggle = menu.addAction(use->isChecked() ? QStringLiteral("Turn off for amBX")
                                                              : QStringLiteral("Turn on for amBX"));
            QObject::connect(toggle, &QAction::triggered, use, [use]() { use->toggle(); });
            menu.addSeparator();
            for(int i = 0; i < zone->count(); ++i)
            {
                const int idx = i;
                QAction* za = menu.addAction(zone->itemText(idx));
                za->setEnabled(use->isChecked());
                QObject::connect(za, &QAction::triggered, zone, [zone, idx]() { zone->setCurrentIndex(idx); });
            }
            menu.addSeparator();
            QAction* back = menu.addAction(QStringLiteral("Back to auto"));
            back->setEnabled(reset->isEnabled());
            QObject::connect(back, &QAction::triggered, reset, &QPushButton::click);
            menu.exec(row->mapToGlobal(pos));
        });

        ambx_pins_layout_->addWidget(row);
        ++shown;
    }
    if(ambx_lights_card_)
    {
        ambx_lights_card_->setStatus(shown == 1 ? QStringLiteral("1 light") : QStringLiteral("%1 lights").arg(shown),
                                     PluginTheme::Status::Off);
    }
}


void GameWrapperCaptureEffect3D::MountAmbxLane(QWidget* host)
{
    QVBoxLayout* host_l = host ? qobject_cast<QVBoxLayout*>(host->layout()) : nullptr;
    if(!host_l || ambx_compass_[0])
        return;

    PluginCard* card = new PluginCard(host);
    card->setTitle(QStringLiteral("Room"));
    card->setSubtitle(QStringLiteral("Top, middle and bottom of the room; N is the wall in front of you"));
    card->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    QWidget* radars = new QWidget(card);
    QHBoxLayout* radar_row = new QHBoxLayout(radars);
    radar_row->setContentsMargins(0, 0, 0, 0);
    radar_row->setSpacing(4);
    static const char* kBandNames[3] = {"Top", "Middle", "Bottom"};
    for(int band = 0; band < 3; ++band)
    {
        ambx_compass_[band] = new AmbxCompassPreview(radars);
        ambx_compass_[band]->setBandLabel(QString::fromLatin1(kBandNames[band]));
        ambx_compass_[band]->setToolTip(
            QStringLiteral("%1 of the room. C is the Spatial Anchor; N is the wall in front of you.")
                .arg(QString::fromLatin1(kBandNames[band])));
        radar_row->addWidget(ambx_compass_[band], 1);
    }
    card->body()->addWidget(radars);

    QWidget* outputs = new QWidget(card);
    QHBoxLayout* out_row = new QHBoxLayout(outputs);
    out_row->setContentsMargins(0, 0, 0, 0);
    out_row->setSpacing(4);
    ambx_fan_meter_ = new AmbxFanMeter(outputs);
    ambx_rumble_meter_ = new AmbxRumbleMeter(outputs);
    out_row->addWidget(ambx_fan_meter_, 1);
    out_row->addWidget(ambx_rumble_meter_, 1);
    card->body()->addWidget(outputs);

    host_l->addWidget(card);
}


void GameWrapperCaptureEffect3D::MountFeelTab(QWidget* host)
{
    QVBoxLayout* host_l = host ? qobject_cast<QVBoxLayout*>(host->layout()) : nullptr;
    if(!host_l || feel_amb_)
        return;

    feel_none_ = new QLabel(QString(), host);
    feel_none_->setWordWrap(true);
    SetMuted(feel_none_);
    host_l->addWidget(feel_none_);

    feel_amb_ = new QWidget(host);
    QVBoxLayout* amb_l = new QVBoxLayout(feel_amb_);
    amb_l->setContentsMargins(0, 0, 0, 0);
    amb_l->setSpacing(6);

    PluginCard* wind = new PluginCard(feel_amb_);
    wind->setTitle(QStringLiteral("Wind"));
    wind->setSubtitle(QStringLiteral("What the game asks the fans for"));
    wind->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    feel_wind_ = new AmbxSideMeter(QStringLiteral("Fans"), wind);
    wind->body()->addWidget(feel_wind_);
    amb_l->addWidget(wind);

    PluginCard* rumble = new PluginCard(feel_amb_);
    rumble->setTitle(QStringLiteral("Rumble"));
    rumble->setSubtitle(QStringLiteral("What the game asks the rumbler for"));
    rumble->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    feel_rumble_ = new AmbxSideMeter(QStringLiteral("Rumble"), rumble);
    rumble->body()->addWidget(feel_rumble_);
    amb_l->addWidget(rumble);
    host_l->addWidget(feel_amb_);

    PluginCard* outputs = new PluginCard(host);
    outputs->setTitle(QStringLiteral("Outputs"));
    outputs->setSubtitle(QStringLiteral("amBX fans and wrist rumbler"));
    outputs->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    feel_kit_hint_ = new QLabel(outputs);
    feel_kit_hint_->setWordWrap(true);
    SetMuted(feel_kit_hint_);
    outputs->body()->addWidget(feel_kit_hint_);
    for(int i = 0; i < AmbxHapticsOutput::kOutputCount; ++i)
    {
        const QString name = QString::fromLatin1(AmbxHapticsOutput::kOutputName[i]);
        const bool fan = i == AmbxHapticsOutput::LeftFan || i == AmbxHapticsOutput::RightFan;
        QWidget* row = new QWidget(outputs);
        QVBoxLayout* row_l = new QVBoxLayout(row);
        row_l->setContentsMargins(0, 4, 0, 0);
        row_l->setSpacing(2);
        QHBoxLayout* line = new QHBoxLayout();
        line->setSpacing(8);
        QLabel* caption = new QLabel(name, row);
        QComboBox* spot = new QComboBox(row);
        for(const ZoneOpt& z : kZones)
            if(z.cell >= 0)
                spot->addItem(QString::fromLatin1(z.label), z.cell);
        spot->addItem(QStringLiteral("Anywhere"), AmbxHapticsOutput::kSpotAnywhere);
        spot->addItem(QStringLiteral("Off"), AmbxHapticsOutput::kSpotOff);
        spot->setToolTip(fan ? QStringLiteral("Where this fan stands around you (N is the screen). It blows for wind "
                                              "from that side. Anywhere: for all wind.")
                             : QStringLiteral("Which side of you this rumbler is on (N is the screen). It shakes for "
                                              "what happens in that half of the room. Anywhere: for everything."));
        spot->setAccessibleName(QStringLiteral("Place of the %1").arg(name.toLower()));
        caption->setBuddy(spot);
        line->addWidget(caption);
        line->addWidget(spot, 1);
        row_l->addLayout(line);
        EffectSliderRow* strength = new EffectSliderRow(row);
        strength->setCaptionText(QStringLiteral("Strength"));
        strength->setSuffix(QStringLiteral(" %"));
        strength->configure(0, 100, AmbxHapticsOutput::GetPlace(i).strength,
                            EffectSpinOverSliderTip(QStringLiteral("100 % plays exactly what the game asks for")));
        row_l->addWidget(strength);
        outputs->body()->addWidget(row);
        feel_outputs_.push_back({spot, strength});

        auto apply = [this, i, spot, strength]() {
            AmbxHapticsOutput::Place p;
            p.spot = spot->currentData().toInt();
            p.strength = strength->spinBox() ? strength->spinBox()->value() : 100;
            AmbxHapticsOutput::SetPlace(i, p);
            strength->setEnabled(p.spot != AmbxHapticsOutput::kSpotOff);
            emit ParametersChanged();
        };
        connect(spot, QOverload<int>::of(&QComboBox::currentIndexChanged), this, apply);
        if(QSpinBox* spin = strength->spinBox())
            connect(spin, QOverload<int>::of(&QSpinBox::valueChanged), this, apply);
    }
    ShowFeelPlaces();
    host_l->addWidget(outputs);
    feel_kit_card_ = outputs;

    GameLightingBridge::LightingSnapshot none;
    RefreshFeelTab(none, false);
}


/** Put the outputs' saved places and strengths in the rows, without applying them again. */
void GameWrapperCaptureEffect3D::ShowFeelPlaces()
{
    for(std::size_t i = 0; i < feel_outputs_.size(); ++i)
    {
        const AmbxHapticsOutput::Place p = AmbxHapticsOutput::GetPlace((int)i);
        const FeelOutputRow& row = feel_outputs_[i];
        const QSignalBlocker block_spot(row.spot);
        row.spot->setCurrentIndex(row.spot->findData(p.spot));
        if(QSpinBox* spin = row.strength->spinBox())
        {
            const QSignalBlocker block_spin(spin);
            spin->setValue(p.strength);
        }
        row.strength->syncSliderValue(p.strength);
        row.strength->setEnabled(p.spot != AmbxHapticsOutput::kSpotOff);
    }
}

void GameWrapperCaptureEffect3D::RefreshFeelTab(const GameLightingBridge::LightingSnapshot& snap, bool ambx_live)
{
    if(!feel_amb_)
        return;
    feel_none_->setVisible(!ambx_live);
    {
        const QString none = snap.source.empty() ? QStringLiteral("Wind and rumble show here while an amBX game plays.")
                                                 : QStringLiteral("This game sends no wind or rumble. amBX games do.");
        if(feel_none_->text() != none)
            feel_none_->setText(none);
    }
    feel_amb_->setVisible(ambx_live);

    if(ambx_live && snap.has_ambx_aux)
    {
        feel_wind_->setLevels(SideMax(snap.ambx_fan, kLeft), SideMax(snap.ambx_fan, kRight), QString());
        float best = 0.f;
        std::uint8_t wave = 0;
        for(int i = 0; i < 9; ++i)
        {
            if(snap.ambx_rumble[(std::size_t)i] > best)
            {
                best = snap.ambx_rumble[(std::size_t)i];
                wave = snap.has_ambx_waveforms ? snap.ambx_rumble_wave[(std::size_t)i] : 0;
            }
        }
        feel_rumble_->setLevels(SideMax(snap.ambx_rumble, kLeft), SideMax(snap.ambx_rumble, kRight),
                                QString::fromUtf8(AmbxWaveformLabel(wave)));
    }
    else
    {
        feel_wind_->clear();
        feel_rumble_->clear();
    }

    const bool kit = AmbxHapticsOutput::HasKit();
    if(feel_kit_card_)
        feel_kit_card_->setStatus(kit ? QStringLiteral("Connected") : QStringLiteral("Not found"),
                                  kit ? PluginTheme::Status::Active : PluginTheme::Status::Off);
    const QString hint = kit ? QStringLiteral("Your amBX kit's fans and wrist rumbler follow the game.")
                             : QStringLiteral("No amBX kit with fans and a rumbler found.");
    if(feel_kit_hint_->text() != hint)
        feel_kit_hint_->setText(hint);
}
