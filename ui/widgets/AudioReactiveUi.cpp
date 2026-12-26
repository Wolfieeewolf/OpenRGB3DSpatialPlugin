// SPDX-License-Identifier: GPL-2.0-or-later

#include "AudioReactiveUi.h"
#include "AudioReactiveCommon.h"
#include "EffectUiRows.h"
#include "EffectUiSync.h"

#include <QComboBox>
#include <QSlider>
#include <cmath>

/* SyncSettings finds the rows by these names. */
static constexpr const char* kLowRow = "audioLowRow";
static constexpr const char* kHighRow = "audioHighRow";
static constexpr const char* kSmoothingRow = "audioSmoothingRow";
static constexpr const char* kFalloffRow = "audioFalloffRow";
static constexpr const char* kBoostRow = "audioBoostRow";
static constexpr const char* kSpreadRow = "audioSpreadRow";
static constexpr const char* kDecayRow = "audioDecayRow";
static constexpr const char* kRoleRow = "audioRoleRow";
static constexpr const char* kWaveRow = "audioWaveRow";
static constexpr const char* kColorRow = "audioColorRow";

static QString Hertz(int v)
{
    return QStringLiteral("%1 Hz").arg(v);
}

static QString Percent(int v)
{
    return QStringLiteral("%1%").arg(v);
}

static QString Hundredths(int v)
{
    return QString::number(v / 100.0, 'f', 2);
}

static QString Times(int v)
{
    return Hundredths(v) + QLatin1Char('x');
}

static int InHundredths(float value)
{
    return (int)std::lround(value * 100.0f);
}

static EffectSliderRow* AppendHundredthsRow(QVBoxLayout* layout, const char* name, const QString& caption, int min, int max,
                                            float* value, QString (*format)(int), const QString& tooltip, QObject* owner,
                                            const std::function<void()>& on_changed)
{
    EffectSliderRow* row = EffectUiRows::AppendSliderRow(layout, caption, min, max, InHundredths(*value), tooltip);
    row->setObjectName(QLatin1String(name));
    row->setValueLabelMinimumWidth(44);
    row->bindValueChanged(owner, [value](int v) { *value = v / 100.0f; }, format, on_changed);
    return row;
}

static EffectSliderRow* AppendHertzRow(QVBoxLayout* layout, const char* name, const QString& caption, int* value,
                                       const QString& tooltip, QObject* owner, const std::function<void()>& on_changed)
{
    EffectSliderRow* row = EffectUiRows::AppendSliderRow(layout, caption, 20, 20000, *value, tooltip);
    row->setObjectName(QLatin1String(name));
    row->setValueLabelMinimumWidth(56);
    row->bindValueChanged(owner, [value](int v) { *value = v; }, Hertz, on_changed);
    return row;
}

/** The entries in the order of the enum. */
static QComboBox* AppendChoiceRow(QVBoxLayout* layout, const char* name, const QString& caption, const QStringList& entries,
                                  int current, const QString& tooltip)
{
    EffectLabeledComboRow* row = EffectUiRows::AppendComboRow(layout, caption);
    row->setObjectName(QLatin1String(name));
    row->combo()->addItems(entries);
    row->combo()->setCurrentIndex(current);
    row->combo()->setToolTip(tooltip);
    return row->combo();
}

void AudioReactiveUi::AppendListenSection(QVBoxLayout* layout, AudioReactiveSettings3D& cfg, QObject* owner,
                                          const std::function<void()>& on_changed)
{
    EffectUiRows::AppendSectionBody(layout, QStringLiteral("Listen"));
    QComboBox* const role = AppendChoiceRow(
        layout, kRoleRow, QStringLiteral("Role:"),
        {QStringLiteral("Low — kick / bass punch"), QStringLiteral("Mid — voice / melody"),
         QStringLiteral("High — sparkle / notes"), QStringLiteral("Mixed — full overview")},
        (int)cfg.register_role,
        QStringLiteral("What this effect listens for. Sets the feel and a starting range; "
                       "you can still refine Low/High Hz below."));
    EffectSliderRow* const low = AppendHertzRow(
        layout, kLowRow, QStringLiteral("Low Hz:"), &cfg.low_hz,
        QStringLiteral("Lower edge of the frequency band that drives this effect."), owner, on_changed);
    EffectSliderRow* const high = AppendHertzRow(
        layout, kHighRow, QStringLiteral("High Hz:"), &cfg.high_hz,
        QStringLiteral("Upper edge of the frequency band that drives this effect."), owner, on_changed);

    /* Each pushes the other along. */
    QSlider* const low_slider = low->slider();
    QSlider* const high_slider = high->slider();
    QObject::connect(low_slider, &QSlider::valueChanged, high_slider, [high_slider](int v) {
        high_slider->setValue(std::max(v, high_slider->value()));
    });
    QObject::connect(high_slider, &QSlider::valueChanged, low_slider, [low_slider](int v) {
        low_slider->setValue(std::min(v, low_slider->value()));
    });

    QWidget* const host = layout->parentWidget();
    QObject::connect(role, &QComboBox::currentIndexChanged, owner, [&cfg, host, on_changed](int index) {
        ApplyAudioRegisterRole(cfg, (AudioRegisterRole)index);
        AudioReactiveUi::SyncSettings(host, cfg);
        on_changed();
    });
}

void AudioReactiveUi::AppendWaveSection(QVBoxLayout* layout, AudioReactiveSettings3D& cfg, QObject* owner,
                                        const std::function<void()>& on_changed)
{
    EffectUiRows::AppendSectionBody(layout, QStringLiteral("Wave"));
    QComboBox* const wave = AppendChoiceRow(
        layout, kWaveRow, QStringLiteral("Beat wave:"),
        {QStringLiteral("Classic wave (layered pulse)"), QStringLiteral("Flash on beat, then expanding ring"),
         QStringLiteral("Expanding ring on beat (no flash)"), QStringLiteral("Flash on beat only (no ring)"),
         QStringLiteral("Off-beat expanding ring (delayed)"), QStringLiteral("Flash, then clearing wave outward")},
        (int)cfg.beat_wave_mode,
        QStringLiteral("Classic = layered shockwave pulse (recommended). The others use an expanding ring, a room "
                       "flash, a delayed ring or a clearing wave."));
    QObject::connect(wave, &QComboBox::currentIndexChanged, owner, [&cfg, on_changed](int index) {
        cfg.beat_wave_mode = (AudioBeatWaveMode)index;
        on_changed();
    });
    AppendHundredthsRow(layout, kSpreadRow, QStringLiteral("Wave spread:"), 25, 800, &cfg.wave_spread, Percent,
                        QStringLiteral("How far and fast the pulse travels outward (works with Speed). Higher = the wave "
                                       "reaches the room edge sooner."),
                        owner, on_changed);
    AppendHundredthsRow(layout, kDecayRow, QStringLiteral("Wave fade:"), 12, 800, &cfg.wave_decay, Percent,
                        QStringLiteral("How quickly each beat pulse dims after the hit. Higher = faster to black."),
                        owner, on_changed);
    AppendHundredthsRow(layout, kFalloffRow, QStringLiteral("Ring sharpness:"), 20, 500, &cfg.falloff, Hundredths,
                        QStringLiteral("Width of each outward-moving ring. Higher = thinner ring, more space between beats."),
                        owner, on_changed);
}

void AudioReactiveUi::AppendFeelSection(QVBoxLayout* layout, AudioReactiveSettings3D& cfg, QObject* owner,
                                        const std::function<void()>& on_changed, const FeelOptions& options)
{
    EffectUiRows::AppendSectionBody(layout, QStringLiteral("Feel"));
    AppendHundredthsRow(layout, kSmoothingRow, options.beats ? QStringLiteral("Trigger lag:") : QStringLiteral("Motion lag:"),
                        0, 99, &cfg.smoothing, Hundredths,
                        options.beats
                            ? QStringLiteral("How sticky the beat detector is (higher = fewer false triggers). "
                                             "Different from Decay on the Audio Input panel.")
                            : QStringLiteral("How quickly this effect follows the band (higher = calmer). "
                                             "Different from Decay on the Audio Input panel."),
                        owner, on_changed);
    if(!options.edge_label.isEmpty())
    {
        AppendHundredthsRow(layout, kFalloffRow, options.edge_label, 20, 500, &cfg.falloff, Hundredths, options.edge_tip,
                            owner, on_changed);
    }
    AppendHundredthsRow(layout, kBoostRow, QStringLiteral("Effect sensitivity:"), 25, 500, &cfg.peak_boost, Times,
                        QStringLiteral("How strongly this effect reacts to its band. Amplitude on the Audio Input panel "
                                       "sets the level for all of them."),
                        owner, on_changed);
}

void AudioReactiveUi::AppendColorSection(QVBoxLayout* layout, AudioReactiveSettings3D& cfg, QObject* owner,
                                         const std::function<void()>& on_changed)
{
    EffectUiRows::AppendSectionBody(layout, QStringLiteral("Colour"));
    QComboBox* const color = AppendChoiceRow(
        layout, kColorRow, QStringLiteral("Pulse colour:"),
        {QStringLiteral("Cycle per beat"), QStringLiteral("Same colour every pulse"),
         QStringLiteral("Hue along ring / position"), QStringLiteral("Follow notes (ColorChord)")},
        (int)cfg.pulse_color_mode,
        QStringLiteral("What picks a pulse's colour. With Colours on Rainbow the hues run through the room. "
                       "Follow notes: each note has its own hue, or its own place in your colours."));
    QObject::connect(color, &QComboBox::currentIndexChanged, owner, [&cfg, on_changed](int index) {
        cfg.pulse_color_mode = (AudioPulseColorMode)index;
        on_changed();
    });
}

void AudioReactiveUi::SyncSettings(QWidget* host, const AudioReactiveSettings3D& cfg)
{
    EffectUiSync::setSliderValue(host, kLowRow, cfg.low_hz, Hertz);
    EffectUiSync::setSliderValue(host, kHighRow, cfg.high_hz, Hertz);
    EffectUiSync::setSliderValue(host, kSmoothingRow, InHundredths(cfg.smoothing), Hundredths);
    EffectUiSync::setSliderValue(host, kFalloffRow, InHundredths(cfg.falloff), Hundredths);
    EffectUiSync::setSliderValue(host, kBoostRow, InHundredths(cfg.peak_boost), Times);
    EffectUiSync::setSliderValue(host, kSpreadRow, InHundredths(cfg.wave_spread), Percent);
    EffectUiSync::setSliderValue(host, kDecayRow, InHundredths(cfg.wave_decay), Percent);
    EffectUiSync::setComboIndex(host, kRoleRow, (int)cfg.register_role);
    EffectUiSync::setComboIndex(host, kWaveRow, (int)cfg.beat_wave_mode);
    EffectUiSync::setComboIndex(host, kColorRow, (int)cfg.pulse_color_mode);
}
