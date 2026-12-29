// SPDX-License-Identifier: GPL-2.0-or-later

#include "FolderVolumeEffect.h"
#include "EffectSliderRow.h"
#include "EffectUiRows.h"
#include "ShaderErrorLabel.h"
#include "AudioReactiveUi.h"
#include "PluginCardSection.h"
#include "PressesUi.h"
#include "ScreensPanel.h"

#include <QComboBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QMovie>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

void FolderVolumeEffect::SetupCustomUI(QWidget* parent)
{
    QWidget* panel = new QWidget();
    QVBoxLayout* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(0, 0, 0, 0);
    const auto on_changed = [this]() { emit ParametersChanged(); };

    slider_rows_.assign(spec_.sliders.size(), nullptr);
    combo_boxes_.assign(spec_.combos.size(), nullptr);

    if(spec_.uses_screens)
    {
        screens_panel_ = new ScreensPanel(screens_, panel);
        layout->addWidget(screens_panel_);
        connect(screens_panel_, &ScreensPanel::edited, this, &FolderVolumeEffect::ParametersChanged);
        /* The panel brings tiles for a tab of its own, so the look's settings are a tile beside them. */
        if(PluginCardSection* const wrapper = qobject_cast<PluginCardSection*>(effect_specific_section))
        {
            wrapper->setFlat(true);
        }
        layout = EffectUiRows::AppendSectionBody(layout, tr("Look"));
    }
    else if((spec_.uses_audio || spec_.uses_presses) && (!spec_.sliders.empty() || !spec_.combos.empty() || !spec_.patterns.empty()))
    {
        EffectUiRows::AppendSectionBody(layout, QStringLiteral("Effect"));
    }

    if(spec_.uses_media)
    {
        QHBoxLayout* pick_row = new QHBoxLayout();
        pick_row->setContentsMargins(0, 0, 0, 0);
        browse_button = new QPushButton(tr("Choose image / GIF..."), panel);
        browse_button->setObjectName(QStringLiteral("browseButton"));
        path_label = new QLabel(media_path.isEmpty() ? tr("(example picture)") : media_path, panel);
        path_label->setObjectName(QStringLiteral("pathLabel"));
        path_label->setWordWrap(true);
        path_label->setMinimumWidth(120);
        pick_row->addWidget(browse_button);
        pick_row->addWidget(path_label);
        layout->addLayout(pick_row);
        connect(browse_button, &QPushButton::clicked, this, &FolderVolumeEffect::OnBrowseMedia);
    }
    for(const FolderVolumeSpec::Step& step : spec_.steps)
    {
        if(step.kind == 2)
        {
            const FolderVolumeSpec::Combo& combo = spec_.combos[(size_t)step.index];
            EffectLabeledComboRow* row = EffectUiRows::AppendComboRow(layout, combo.label);
            QComboBox* box = row->combo();
            combo_boxes_[(size_t)step.index] = box;
            box->setToolTip(combo.tip);
            for(int i = 0; i < (int)combo.options.size(); ++i)
            {
                box->addItem(combo.options[(size_t)i].name);
                if(!combo.options[(size_t)i].tip.isEmpty())
                {
                    box->setItemData(i, combo.options[(size_t)i].tip, Qt::ToolTipRole);
                }
            }
            const int combo_count = std::max(1, box->count());
            const int start = std::clamp(combo_values[(size_t)step.index], 0, combo_count - 1);
            box->setCurrentIndex(start);
            combo_values[(size_t)step.index] = start;
            connect(box, &QComboBox::currentIndexChanged, this, [this, index = step.index](int value) {
                combo_values[(size_t)index] = std::clamp(value, 0, std::max(0, (int)spec_.combos[(size_t)index].options.size() - 1));
                ShowControlsForMode();
                emit ParametersChanged();
            });
            continue;
        }
        if(step.kind == 0)
        {
            EffectLabeledComboRow* pattern_row = EffectUiRows::AppendComboRow(layout, spec_.pattern_label);
            pattern_row->setObjectName(QStringLiteral("patternRow"));
            pattern_combo = pattern_row->combo();
            for(int i = 0; i < (int)spec_.patterns.size(); ++i)
            {
                pattern_combo->addItem(spec_.patterns[(size_t)i].name);
                if(!spec_.patterns[(size_t)i].tip.isEmpty())
                {
                    pattern_combo->setItemData(i, spec_.patterns[(size_t)i].tip, Qt::ToolTipRole);
                }
            }
            const int pattern_count = std::max(1, pattern_combo->count());
            pattern_combo->setCurrentIndex(std::clamp(pattern_index, 0, pattern_count - 1));
            pattern_index = pattern_combo->currentIndex();
            connect(pattern_combo, &QComboBox::currentIndexChanged, this, [this](int index) {
                pattern_index = std::clamp(index, 0, std::max(0, pattern_combo->count() - 1));
                if(spec_.pattern_from_kernels)
                {
                    LoadLook();
                }
                ShowControlsForMode();
                emit ParametersChanged();
            });
            continue;
        }
        const int i = step.index;
        const FolderVolumeSpec::Slider& slider = spec_.sliders[(size_t)i];
        EffectSliderRow* row = EffectUiRows::AppendSliderRow(
            layout,
            slider.label,
            slider.min,
            slider.max,
            slider_values[(size_t)i],
            slider.tip);
        slider_rows_[(size_t)i] = row;
        row->bindValueChanged(
            this,
            [this, i](int value) { slider_values[(size_t)i] = value; },
            [slider](int value) {
                return slider.show_percent ? QString::number(value) + QStringLiteral("%") : QString::number(value);
            },
            [this]() { emit ParametersChanged(); });
    }
    if(spec_.uses_audio)
    {
        AudioReactiveUi::MusicRows rows;
        rows.source = HasPulses() || UsesParam("audio_fill");
        rows.range  = !spec_.audio_media.empty();
        rows.lag    = !HasPulses() || UsesParam("audio_fill");
        AudioReactiveUi::AppendMusicSection(layout, audio_settings, this, on_changed, rows);
        if(UsesParam("audio_pulse_decay"))
        {
            AudioReactiveUi::AppendWaveSection(layout, audio_settings, this, on_changed, UsesParam("audio_sharpness"));
        }
    }
    if(spec_.uses_presses)
    {
        PressesUi::AppendSection(layout, presses_, this, on_changed);
    }
    error_label = new ShaderErrorLabel(panel);
    layout->addWidget(error_label);
    AddWidgetToParent(panel, parent);
    ShowControlsForMode();
}

void FolderVolumeEffect::RefreshScreens()
{
    if(screens_panel_)
    {
        screens_panel_->Refresh();
    }
}

void FolderVolumeEffect::AddColorRows(QVBoxLayout* layout)
{
    if(spec_.finish_audio)
    {
        AudioReactiveUi::AppendColorRow(layout, audio_settings, this, [this]() { emit ParametersChanged(); });
    }
}

bool FolderVolumeEffect::UsesParam(const char* name) const
{
    return std::find(spec_.params.begin(), spec_.params.end(), name) != spec_.params.end();
}

void FolderVolumeEffect::ShowControlsForMode()
{
    for(const FolderVolumeSpec::When& when : spec_.whens)
    {
        int chosen = pattern_index;
        for(size_t i = 0; i < spec_.combos.size(); ++i)
        {
            if(spec_.combos[i].key == when.chooser)
            {
                chosen = combo_values[i];
            }
        }
        const bool show = std::find(when.entries.begin(), when.entries.end(), chosen) != when.entries.end();
        bool own = false;
        for(size_t i = 0; i < slider_rows_.size() && i < spec_.sliders.size(); ++i)
        {
            if(spec_.sliders[i].key == when.control)
            {
                own = true;
                if(EffectSliderRow* row = slider_rows_[i].data())
                {
                    row->setVisible(show);
                }
            }
        }
        for(size_t i = 0; i < combo_boxes_.size() && i < spec_.combos.size(); ++i)
        {
            if(spec_.combos[i].key == when.control)
            {
                own = true;
                if(QComboBox* box = combo_boxes_[i].data())
                {
                    box->parentWidget()->setVisible(show);
                }
            }
        }
        if(!own)
        {
            ShowCommonControl(when.control, show);
        }
    }
    for(size_t i = 0; i < slider_rows_.size(); ++i)
    {
        if(slider_rows_[i] && spec_.sliders[i].key == "gif_speed")
        {
            slider_rows_[i]->setVisible(movie != nullptr);
        }
    }
}

float FolderVolumeEffect::ParamValue(const std::string& name, float detail, float size) const
{
    if(name == "progress")
    {
        return progress;
    }
    if(name == "detail")
    {
        return detail;
    }
    if(name == "size")
    {
        return size;
    }
    if(name == "pattern")
    {
        return (float)pattern_index;
    }
    if(name == "detail_norm")
    {
        return std::max(0.05f, GetNormalizedDetail());
    }
    if(name == "plane")
    {
        return (float)GetPlane();
    }
    if(name.rfind("sign ", 0) == 0)
    {
        return ComboIndex(name.substr(5)) == 0 ? 1.0f : -1.0f;
    }
    if(name.rfind("combo ", 0) == 0)
    {
        return (float)ComboIndex(name.substr(6));
    }
    if(name.rfind("cent ", 0) == 0)
    {
        return SliderRaw(name.substr(5)) / 100.0f;
    }
    if(name.rfind("turn ", 0) == 0)
    {
        return SliderRaw(name.substr(5)) / 360.0f;
    }
    if(name.rfind("deg ", 0) == 0)
    {
        return SliderRaw(name.substr(4)) * 0.017453292f;
    }
    if(name == "size_star")
    {
        return std::clamp(size, 0.35f, 2.5f);
    }
    if(name == "hue_scroll_s")
    {
        return std::fmod(time_sec * GetColorCycleHz() * speed_mul + 1000.0f, 1.0f);
    }
    if(name == "ndetail")
    {
        return std::clamp(GetNormalizedDetail(), 0.05f, 1.0f);
    }
    if(name == "freq_n")
    {
        return std::clamp(GetNormalizedFrequency(), 0.0f, 1.0f);
    }
    if(name == "motion_clock")
    {
        /* Same Speed-scaled seconds as u_time (0 at Speed 0), times stratum speed_mul. */
        return GetMotionSeconds(time_sec) * std::max(0.0f, speed_mul);
    }
    if(name == "speed_mul")
    {
        return std::max(0.15f, speed_mul);
    }
    if(name == "tight_mul")
    {
        return std::max(0.25f, tight_mul);
    }
    if(name == "path_axis")
    {
        return (float)std::clamp(GetPathAxis(), 0, 2);
    }
    if(name == "atlas_sx")
    {
        return atlas_sx;
    }
    if(name == "atlas_sy")
    {
        return atlas_sy;
    }
    if(name == "atlas_sz")
    {
        return atlas_sz;
    }
    if(name == "room_ymin")
    {
        return room_ymin;
    }
    if(name == "room_ymax")
    {
        return room_ymax;
    }
    if(name == "room_xmin")
    {
        return room_xmin;
    }
    if(name == "room_xmax")
    {
        return room_xmax;
    }
    if(name == "room_zmin")
    {
        return room_zmin;
    }
    if(name == "room_zmax")
    {
        return room_zmax;
    }
    if(name == "surface_mask")
    {
        return (float)std::max(1, GetSurfaceMask());
    }
    if(name == "own_colors")
    {
        return GetColorSource() == ColorSourceLook ? 0.0f : 1.0f; /* Custom or Rainbow */
    }
    if(name == "gthickness")
    {
        return GetBandThickness() / 100.0f;
    }
    if(name.rfind("gcount ", 0) == 0)
    {
        const QStringList parts = QString::fromStdString(name).split(QLatin1Char(' '), Qt::SkipEmptyParts);
        int lo = 1;
        int hi = 48;
        if(parts.size() >= 3)
        {
            lo = parts[1].toInt();
            hi = parts[2].toInt();
        }
        return (float)std::clamp(GetInstanceCount(), lo, hi);
    }
    if(name.rfind("raw ", 0) == 0)
    {
        return (float)SliderRaw(name.substr(4));
    }
    if(name.rfind("unit ", 0) == 0)
    {
        return SliderRaw(name.substr(5)) / 100.0f;
    }
    if(name == "audio_fill")
    {
        return audio_fill_cached;
    }
    if(name.rfind("audio_part ", 0) == 0)
    {
        const int channel = AudioChannelNamed(name.substr(11));
        return channel < 0 ? 0.0f : ApplyAudioIntensity(audio_parts[(size_t)channel], audio_settings);
    }
    if(name.rfind("audio_note ", 0) == 0)
    {
        const size_t note = (size_t)std::clamp(QString::fromStdString(name.substr(11)).toInt(), 0, 11);
        return ApplyAudioIntensity(audio_notes[note], audio_settings);
    }
    if(name == "audio_build")       { return audio_drop_detector.Build(); }
    if(name == "audio_drop")        { return audio_drop_detector.Drop(); }
    if(name == "audio_beat_run")    { return audio_beat_color; }
    if(name == "audio_roll")        { return audio_spectrum_roll; }
    if(name == "audio_sharpness")   { return audio_settings.sharpness; }
    if(name == "audio_pulse_speed") { return GetNormalizedSpeed() * speed_mul * audio_settings.wave_spread; }
    if(name == "audio_pulse_decay") { return 2.0f * audio_settings.wave_decay; }
    if(name == "size_audio")
    {
        return std::max(0.35f, GetNormalizedSize());
    }
    if(name == "audio_bass")
    {
        return ApplyAudioIntensity(audio_band_lo, audio_settings);
    }
    if(name == "audio_mid_val")
    {
        return ApplyAudioIntensity(audio_band_mid, audio_settings);
    }
    if(name == "audio_hi_val")
    {
        return ApplyAudioIntensity(audio_band_hi, audio_settings);
    }
    if(name == "audio_tboost")
    {
        return audio_time_boost;
    }
    return 0.0f;
}

int FolderVolumeEffect::SliderRaw(const std::string& key) const
{
    for(size_t i = 0; i < spec_.sliders.size(); ++i)
    {
        if(spec_.sliders[i].key == key)
        {
            return slider_values[i];
        }
    }
    return 0;
}

int FolderVolumeEffect::ComboIndex(const std::string& key) const
{
    if(key == spec_.pattern_key || key == "pattern")
    {
        return pattern_index;
    }
    for(size_t i = 0; i < spec_.combos.size(); ++i)
    {
        if(spec_.combos[i].key == key)
        {
            return combo_values[i];
        }
    }
    return 0;
}

void FolderVolumeEffect::SyncCustomUiFromModel()
{
    /* Signals blocked: a change signal here would save half-loaded settings. */
    if(pattern_combo)
    {
        QSignalBlocker blocker(pattern_combo);
        pattern_combo->setCurrentIndex(std::clamp(pattern_index, 0, std::max(0, pattern_combo->count() - 1)));
    }
    for(size_t i = 0; i < combo_boxes_.size() && i < combo_values.size(); ++i)
    {
        if(QComboBox* box = combo_boxes_[i].data())
        {
            QSignalBlocker blocker(box);
            box->setCurrentIndex(combo_values[i]);
        }
    }
    for(size_t i = 0; i < slider_rows_.size() && i < slider_values.size(); ++i)
    {
        if(EffectSliderRow* row = slider_rows_[i].data())
        {
            const bool percent = spec_.sliders[i].show_percent;
            row->syncSliderValue(slider_values[i], [percent](int value) {
                return percent ? QString::number(value) + QStringLiteral("%") : QString::number(value);
            });
        }
    }
    if(spec_.uses_presses)
    {
        PressesUi::Sync(GetCustomSettingsHost(), presses_);
    }
    RefreshScreens();
    ShowControlsForMode();
}

void FolderVolumeEffect::OnBrowseMedia()
{
    const QString path = QFileDialog::getOpenFileName(
        this,
        tr("Open image or GIF"),
        QString(),
        tr("Images and GIFs (*.png *.jpg *.jpeg *.bmp *.webp *.gif);;All files (*)"));
    if(path.isEmpty())
    {
        return;
    }
    LoadMediaFile(path);
}

/** The next frame, when the one on show has had its time. "GIF speed" 100 is as the GIF was made, 0 holds it. */
void FolderVolumeEffect::OnGifFrameTimerTimeout()
{
    constexpr int kShortest = 20;
    constexpr int kLookAgain = 200;
    const int frames = movie->frameCount();
    const int speed = SliderRaw("gif_speed");
    if(frames <= 0 || speed <= 0)
    {
        gif_frame_timer->start(kLookAgain);
        return;
    }
    [[maybe_unused]] const bool jumped = movie->jumpToFrame((movie->currentFrameNumber() + 1) % frames);
    PublishDisplayFrame(movie->currentImage());
    gif_frame_timer->start(std::max(kShortest, movie->nextFrameDelay() * 100 / speed));
}

void FolderVolumeEffect::ClearMovie()
{
    if(gif_frame_timer)
    {
        gif_frame_timer->stop();
    }
    if(movie)
    {
        movie->stop();
        delete movie;
        movie = nullptr;
    }
    melted_media_ = QImage();
}

void FolderVolumeEffect::PublishDisplayFrame(const QImage& src)
{
    constexpr int kEdge = GpuField::kMaxMediaEdge;
    display_frame = src.width() > kEdge || src.height() > kEdge
                        ? src.scaled(kEdge, kEdge, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                        : src;
    display_frame.convertTo(QImage::Format_RGB32);
}

void FolderVolumeEffect::ShowMediaError()
{
    if(path_label)
    {
        path_label->setText(tr("Can't open %1").arg(media_path));
    }
}

void FolderVolumeEffect::LoadMediaFile(const QString& path)
{
    media_path = path;
    if(path_label)
    {
        path_label->setText(path.isEmpty() ? tr("(example picture)") : path);
    }

    ClearMovie();
    display_frame = ExamplePicture();

    if(path.isEmpty())
    {
        emit ParametersChanged();
        return;
    }

    const bool is_gif = path.endsWith(QLatin1String(".gif"), Qt::CaseInsensitive);
    if(is_gif)
    {
        movie = new QMovie(path, QByteArray(), this);
        if(!movie->isValid())
        {
            delete movie;
            movie = nullptr;
            ShowMediaError();
            emit ParametersChanged();
            return;
        }
        movie->start();
        movie->setPaused(true);
        [[maybe_unused]] const bool jumped = movie->jumpToFrame(0);
        PublishDisplayFrame(movie->currentImage());
        gif_frame_timer->start(0);
    }
    else
    {
        QImage img(path);
        if(img.isNull())
        {
            ShowMediaError();
            emit ParametersChanged();
            return;
        }
        PublishDisplayFrame(img);
    }

    ShowControlsForMode();
    emit ParametersChanged();
}
