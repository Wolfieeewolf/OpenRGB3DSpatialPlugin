// SPDX-License-Identifier: GPL-2.0-or-later

#include "AudioReactiveUi.h"
#include "AudioReactiveCommon.h"
#include "EffectUiRows.h"
#include "EffectUiSync.h"
#include "FollowMusic.h"

#include <QComboBox>
#include <QSlider>
#include <cmath>

/* SyncSettings finds the rows by these names. */
static constexpr const char* kLowRow = "audioLowRow";
static constexpr const char* kHighRow = "audioHighRow";
static constexpr const char* kSmoothingRow = "audioSmoothingRow";
static constexpr const char* kSharpnessRow = "audioSharpnessRow";
static constexpr const char* kBoostRow = "audioBoostRow";
static constexpr const char* kSpreadRow = "audioSpreadRow";
static constexpr const char* kDecayRow = "audioDecayRow";
static constexpr const char* kSourceRow = "audioSourceRow";
static constexpr const char* kColorRow = "audioColorRow";
static constexpr const char* kFollowRow = "followMusicRow";
static constexpr const char* kChangesRow = "followMusicChangesRow";
static constexpr const char* kStrengthRow = "followMusicStrengthRow";

/** In the order of AudioSource. */
static QStringList SourceTitles()
{
    return {QStringLiteral("Everything"), QStringLiteral("Drums"), QStringLiteral("Kick"), QStringLiteral("Snare / clap"),
            QStringLiteral("Hi-hats"), QStringLiteral("Bass"), QStringLiteral("Vocals"), QStringLiteral("Melody")};
}

static QString Hertz(int v)
{
    return QStringLiteral("%1 Hz").arg(v);
}

static QString Percent(int v)
{
    return QStringLiteral("%1%").arg(v);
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

void AudioReactiveUi::AppendMusicSection(QVBoxLayout* layout, AudioReactiveSettings3D& cfg, QObject* owner,
                                         const std::function<void()>& on_changed, const MusicRows& rows)
{
    EffectUiRows::AppendSectionBody(layout, QStringLiteral("Music"));
    if(rows.source)
    {
        QComboBox* const source = AppendChoiceRow(
            layout, kSourceRow, QStringLiteral("Listen to:"),
            SourceTitles(),
            (int)cfg.source,
            QStringLiteral("Which part of the music this effect follows. The mixer below shows what each part hears."));
        QObject::connect(source, &QComboBox::currentIndexChanged, owner, [&cfg, on_changed](int index) {
            cfg.source = (AudioSource)index;
            on_changed();
        });
    }
    if(rows.range)
    {
        EffectSliderRow* const low = AppendHertzRow(layout, kLowRow, QStringLiteral("From:"), &cfg.low_hz,
                                                    QStringLiteral("The lowest notes it shows."), owner, on_changed);
        EffectSliderRow* const high = AppendHertzRow(layout, kHighRow, QStringLiteral("Up to:"), &cfg.high_hz,
                                                     QStringLiteral("The highest notes it shows."), owner, on_changed);

        /* Each pushes the other along. */
        QSlider* const low_slider = low->slider();
        QSlider* const high_slider = high->slider();
        QObject::connect(low_slider, &QSlider::valueChanged, high_slider, [high_slider](int v) {
            high_slider->setValue(std::max(v, high_slider->value()));
        });
        QObject::connect(high_slider, &QSlider::valueChanged, low_slider, [low_slider](int v) {
            low_slider->setValue(std::min(v, low_slider->value()));
        });
    }
    AppendHundredthsRow(layout, kBoostRow, QStringLiteral("Sensitivity:"), 25, 500, &cfg.peak_boost, Percent,
                        QStringLiteral("How strongly this effect reacts to the music."), owner, on_changed);
    if(rows.lag)
    {
        AppendHundredthsRow(layout, kSmoothingRow, QStringLiteral("Calmness:"), 0, 99, &cfg.smoothing, Percent,
                            QStringLiteral("How slowly this effect follows the music."), owner, on_changed);
    }
}

void AudioReactiveUi::AppendWaveSection(QVBoxLayout* layout, AudioReactiveSettings3D& cfg, QObject* owner,
                                        const std::function<void()>& on_changed, bool sharpness)
{
    EffectUiRows::AppendSectionBody(layout, QStringLiteral("Wave"));
    AppendHundredthsRow(layout, kSpreadRow, QStringLiteral("Wave speed:"), 25, 800, &cfg.wave_spread, Percent,
                        QStringLiteral("How fast each beat travels, on top of Speed."), owner, on_changed);
    AppendHundredthsRow(layout, kDecayRow, QStringLiteral("Wave fade:"), 12, 800, &cfg.wave_decay, Percent,
                        QStringLiteral("How quickly each beat goes dark again."), owner, on_changed);
    if(sharpness)
    {
        AppendHundredthsRow(layout, kSharpnessRow, QStringLiteral("Wave sharpness:"), 20, 500, &cfg.sharpness, Percent,
                            QStringLiteral("Higher is a thinner wave, with more space between beats."), owner, on_changed);
    }
}

void AudioReactiveUi::AppendColorRow(QVBoxLayout* layout, AudioReactiveSettings3D& cfg, QObject* owner,
                                     const std::function<void()>& on_changed)
{
    QComboBox* const color = AppendChoiceRow(
        layout, kColorRow, QStringLiteral("Music picks:"),
        {QStringLiteral("Another colour with every beat"), QStringLiteral("Nothing, one colour"),
         QStringLiteral("Nothing, all colours at once"), QStringLiteral("A colour for every note")},
        (int)cfg.pulse_color_mode, QStringLiteral("How the music goes through your colours."));
    QObject::connect(color, &QComboBox::currentIndexChanged, owner, [&cfg, on_changed](int index) {
        cfg.pulse_color_mode = (AudioPulseColorMode)index;
        on_changed();
    });
}

/** The other rows are there only while it follows. */
static void ShowFollowRows(QWidget* host, bool on)
{
    for(const char* name : {kChangesRow, kStrengthRow})
    {
        if(QWidget* const row = host->findChild<QWidget*>(QLatin1String(name)))
        {
            row->setVisible(on);
        }
    }
}

void AudioReactiveUi::AppendFollowMusic(QVBoxLayout* layout, FollowMusic& follow, QObject* owner,
                                        const std::function<void()>& on_changed)
{
    QComboBox* const source = AppendChoiceRow(
        layout, kFollowRow, QStringLiteral("Follow music:"), QStringList{QStringLiteral("Off")} + SourceTitles(),
        follow.on ? (int)follow.source + 1 : 0,
        QStringLiteral("Let the music drive this effect, and which part of it. The mixer below shows what each part hears."));
    QComboBox* const changes = AppendChoiceRow(
        layout, kChangesRow, QStringLiteral("Music changes:"),
        {QStringLiteral("Movement and light"), QStringLiteral("Movement"), QStringLiteral("Light")}, follow.changes,
        QStringLiteral("Movement: it hurries on when the music is loud. It needs some Speed.\n"
                       "Light: it glows up with the music and dims in between."));
    EffectSliderRow* const strength = EffectUiRows::AppendSliderRow(
        layout, QStringLiteral("Strength:"), 0, 100, follow.strength, QStringLiteral("How much the music changes."));
    strength->setObjectName(QLatin1String(kStrengthRow));
    strength->setValueLabelMinimumWidth(44);
    strength->bindValueChanged(owner, [&follow](int v) { follow.strength = v; }, Percent, on_changed);

    QWidget* const host = layout->parentWidget();
    QObject::connect(source, &QComboBox::currentIndexChanged, owner, [&follow, host, on_changed](int index) {
        follow.on = index > 0;
        if(follow.on)
        {
            follow.source = (AudioSource)(index - 1);
        }
        ShowFollowRows(host, follow.on);
        on_changed();
    });
    QObject::connect(changes, &QComboBox::currentIndexChanged, owner, [&follow, on_changed](int index) {
        follow.changes = index;
        on_changed();
    });
    ShowFollowRows(host, follow.on);
}

void AudioReactiveUi::SyncFollowMusic(QWidget* host, const FollowMusic& follow)
{
    EffectUiSync::setComboIndex(host, kFollowRow, follow.on ? (int)follow.source + 1 : 0);
    EffectUiSync::setComboIndex(host, kChangesRow, follow.changes);
    EffectUiSync::setSliderValue(host, kStrengthRow, follow.strength, Percent);
    ShowFollowRows(host, follow.on);
}

void AudioReactiveUi::SyncSettings(QWidget* host, const AudioReactiveSettings3D& cfg)
{
    EffectUiSync::setSliderValue(host, kLowRow, cfg.low_hz, Hertz);
    EffectUiSync::setSliderValue(host, kHighRow, cfg.high_hz, Hertz);
    EffectUiSync::setSliderValue(host, kSmoothingRow, InHundredths(cfg.smoothing), Percent);
    EffectUiSync::setSliderValue(host, kSharpnessRow, InHundredths(cfg.sharpness), Percent);
    EffectUiSync::setSliderValue(host, kBoostRow, InHundredths(cfg.peak_boost), Percent);
    EffectUiSync::setSliderValue(host, kSpreadRow, InHundredths(cfg.wave_spread), Percent);
    EffectUiSync::setSliderValue(host, kDecayRow, InHundredths(cfg.wave_decay), Percent);
    EffectUiSync::setComboIndex(host, kSourceRow, (int)cfg.source);
    EffectUiSync::setComboIndex(host, kColorRow, (int)cfg.pulse_color_mode);
}
