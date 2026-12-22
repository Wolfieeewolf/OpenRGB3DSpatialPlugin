// SPDX-License-Identifier: GPL-2.0-or-later

#include "MovieSync.h"
#include "MovieSync_Internal.h"

#include "PluginCardSection.h"
#include "PluginUiUtils.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QListWidgetItem>
#include <QPixmap>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStringList>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <set>

void MovieSyncEffect::refreshMarkerCombos()
{
    for(int i = 0; i < 3; ++i)
    {
        QComboBox* combo = marker_combo_[i];
        if(!combo)
        {
            continue;
        }
        QSignalBlocker b(combo);
        combo->clear();
        combo->addItem(tr("Nothing"), QString());
        std::vector<const MovieSync::CatalogEffect*> list;
        for(const MovieSync::CatalogEffect& e : catalog_.effects)
        {
            list.push_back(&e);
        }
        std::sort(list.begin(), list.end(), [](const MovieSync::CatalogEffect* a, const MovieSync::CatalogEffect* b) {
            return a->name < b->name;
        });
        int sel = 0;
        for(const MovieSync::CatalogEffect* e : list)
        {
            combo->addItem(QString::fromStdString(e->name) + (e->photosensitive ? tr(" (photosensitive)") : QString()),
                           QString::fromStdString(e->id));
            if(e->id == marker_look_[i])
            {
                sel = combo->count() - 1;
            }
        }
        if(sel == 0 && !marker_look_[i].empty())
        {
            /* Saved look not in the library (yet): keep it rather than drop it. */
            combo->addItem(QString::fromStdString(marker_look_[i]), QString::fromStdString(marker_look_[i]));
            sel = combo->count() - 1;
        }
        combo->setCurrentIndex(sel);
    }
}

void MovieSyncEffect::showArtwork(const QPixmap& pixmap)
{
    if(!now_art_)
    {
        return;
    }
    if(!art_original_)
    {
        art_original_ = new QPixmap();
    }
    *art_original_ = pixmap;
    art_scaled_w_ = 0;
    if(pixmap.isNull())
    {
        now_art_->clear();
        now_art_->hide();
        return;
    }
    now_art_->show();
    rescaleArtwork();
}

void MovieSyncEffect::rescaleArtwork()
{
    if(!now_art_ || !art_original_ || art_original_->isNull())
    {
        return;
    }
    /* The card's full width, at most 240 px tall (a tall poster is shown centred). */
    int w = now_art_->width();
    if(w < 60 && now_art_->parentWidget())
    {
        w = now_art_->parentWidget()->contentsRect().width() - 20;
    }
    w = std::max(w, 120);
    const qreal dpr = now_art_->devicePixelRatioF();
    QPixmap scaled = art_original_->scaled(QSize((int)(w * dpr), (int)(240 * dpr)), Qt::KeepAspectRatio,
                                           Qt::SmoothTransformation);
    scaled.setDevicePixelRatio(dpr);
    now_art_->setPixmap(scaled);
    now_art_->setFixedHeight(std::max(1, (int)std::lround(scaled.height() / dpr)));
    art_scaled_w_ = now_art_->width();
}

void MovieSyncEffect::refreshNowPlaying(std::int64_t now_ms)
{
    if(!now_title_ || now_ms - stream_label_ms_ < 250)
    {
        return;
    }
    stream_label_ms_ = now_ms;
    /* The panel was resized: fit the banner to the new width. */
    if(now_art_ && now_art_->isVisible() && now_art_->width() != art_scaled_w_)
    {
        rescaleArtwork();
    }

    /* Connection lights: green = live, grey = idle / not seen. */
    if(connections_label_)
    {
        const auto dot = [](bool on, const QString& text, const QString& tip) {
            return QStringLiteral("<span title=\"%3\" style=\"color:%1\">\u25CF</span> %2")
                .arg(on ? QStringLiteral("#3fbf5f") : QStringLiteral("#7a7a7a"), text, tip);
        };
        const bool api = listener_ && listener_->isListening();
        const bool ext = extension_last_ms_ > 0 && now_ms - extension_last_ms_ < 5000;
        MovieSync::StreamState win;
        const bool winp = system_media_.Latest(&win) && now_ms - win.received_ms < 3000;
        const bool vlc = vlc_last_ms_ > 0 && now_ms - vlc_last_ms_ < 60000;
        connections_label_->setText(
            dot(api, api ? tr("Script API :%1").arg(listener_->port()) : tr("Script API off"),
                tr("Local API for VLC and the browser extension")) +
            QStringLiteral("&nbsp;&nbsp;&nbsp;") +
            dot(ext, tr("Browser extension"),
                ext ? tr("Reporting now") : tr("Not reporting (not installed, or nothing playing)")) +
            QStringLiteral("&nbsp;&nbsp;&nbsp;") +
            dot(winp, SystemMediaName(),
                winp ? tr("%1 is playing").arg(QString::fromStdString(win.service)) : tr("Nothing reported")) +
            QStringLiteral("&nbsp;&nbsp;&nbsp;") +
            dot(vlc, tr("VLC"),
                vlc ? tr("Last cue: %1").arg(QString::fromStdString(vlc_last_cue_)) : tr("No VLC cue in the last minute")));
    }

    if(stream_match_key_.empty())
    {
        now_source_->setText(tr("Nothing playing"));
        now_title_->setText(tr("Play something on a streaming service, or a movie in VLC"));
        now_time_->clear();
        QString cues = tr("%1 stream cue file(s) in movie-sync/streams").arg(stream_cues_.Count());
        if(!stream_cues_.Errors().empty())
        {
            cues += QStringLiteral("\n") + tr("Problem: %1").arg(QString::fromStdString(stream_cues_.Errors().front()));
        }
        now_cuefile_->setText(cues);
        now_next_->clear();
        now_meta_->clear();
        now_synopsis_->clear();
        now_synopsis_->setToolTip(QString());
        updateArtwork(MovieSync::StreamState());
        if(timeline_ && !timeline_key_.empty())
        {
            timeline_->Clear();
            timeline_key_.clear();
        }
        return;
    }

    const MovieSync::StreamState& st = stream_player_.State();
    static const char* kServices[][2] = {{"netflix", "Netflix"}, {"prime", "Prime Video"}, {"crunchyroll", "Crunchyroll"},
                                         {"disney", "Disney+"}, {"stan", "Stan"}, {"binge", "Binge"},
                                         {"youtube", "YouTube"}, {"paramount", "Paramount+"}, {"max", "Max"},
                                         {"appletv", "Apple TV"}, {"vlc", "VLC"}, {"app:firefox", "Firefox"},
                                         {"app:chrome", "Chrome"}, {"app:edge", "Edge"}, {"app:brave", "Brave"},
                                         {"app:opera", "Opera"}, {"app:vivaldi", "Vivaldi"}};
    QString service = QString::fromStdString(st.service);
    for(size_t i = 0; i < sizeof(kServices) / sizeof(kServices[0]); i++)
    {
        if(st.service == kServices[i][0])
        {
            service = QString::fromUtf8(kServices[i][1]);
        }
    }
    now_source_->setText(tr("%1  \u00B7  via %2")
                             .arg(service, st.source == "extension" ? tr("browser extension") : SystemMediaName()));
    const MovieSync::StreamMeta& meta = st.meta;
    QString title;
    if(!meta.show.empty())
    {
        /* The service's own details: show, then "S1 E10 · Episode title". */
        title = QString::fromStdString(meta.show);
        QString ep;
        if(meta.season > 0)
        {
            ep += tr("S%1 ").arg(meta.season);
        }
        if(meta.episode > 0)
        {
            ep += tr("E%1").arg(meta.episode);
        }
        ep = ep.trimmed();
        if(!meta.episode_title.empty() && meta.episode_title != meta.show)
        {
            ep += (ep.isEmpty() ? QString() : QStringLiteral("  \u00B7  ")) + QString::fromStdString(meta.episode_title);
        }
        if(!ep.isEmpty())
        {
            title += QStringLiteral("  \u2014  ") + ep;
        }
    }
    else
    {
        title = QString::fromStdString(st.title);
        if(!st.episode.empty())
        {
            title += QStringLiteral("  \u2014  ") + QString::fromStdString(st.episode);
        }
    }
    if(title.isEmpty())
    {
        title = st.id.empty() ? tr("Unknown title") : tr("Title #%1").arg(QString::fromStdString(st.id));
    }
    now_title_->setText(title);

    QStringList info;
    if(!meta.rating.empty())
    {
        info << QString::fromStdString(meta.rating);
    }
    for(const std::string& g : meta.genres)
    {
        info << QString::fromStdString(g);
    }
    if(!meta.advisories.empty())
    {
        info << QString::fromStdString(meta.advisories);
    }
    if(meta.photosensitive)
    {
        info << (safety_forced_ ? tr("\u26A0 Photosensitive (blocked)") : tr("\u26A0 Photosensitive"));
    }
    now_meta_->setText(info.join(QStringLiteral("  \u00B7  ")));
    const QString syn = QString::fromStdString(meta.synopsis);
    now_synopsis_->setText(syn.size() > 240 ? syn.left(237) + QStringLiteral("\u2026") : syn);
    now_synopsis_->setToolTip(syn.size() > 240 ? syn : QString());
    updateArtwork(st);

    const double pos = stream_player_.EstimatedPosition(now_ms);
    const QString state = st.ad ? tr("Ad") : (st.paused ? tr("Paused") : tr("Playing"));
    const QString rate = std::abs(st.rate - 1.0) > 0.01 ? QStringLiteral("  \u00B7  %1\u00D7").arg(st.rate, 0, 'g', 3) : QString();
    now_time_->setText(QStringLiteral("%1 / %2  \u00B7  %3%4").arg(FormatClock(pos), FormatClock(st.duration_s), state, rate));

    /* Timeline: rebuilt when the title / cue file / offsets change. */
    if(timeline_)
    {
        const std::int64_t shift = play_has_ ? play_file_.offset_ms - lights_delay_ms_ : 0;
        const std::string tkey = play_sig_ + "|" + std::to_string(shift);
        if(tkey != timeline_key_)
        {
            timeline_key_ = tkey;
            static const std::vector<MovieSync::StreamCue> kNone;
            timeline_->SetTimeline(st.duration_s, play_has_ ? play_file_.cues : kNone, shift);
            timeline_->SetMarkers(meta.markers);
        }
        timeline_->SetPosition(pos);
    }

    if(stream_file_)
    {
        now_cuefile_->setText(tr("Cue file: %1  (%2 cues, matched %3)")
                                  .arg(QString::fromStdString(stream_file_->path.filename().string()))
                                  .arg(stream_file_->cues.size())
                                  .arg(QString::fromStdString(match_how_)));
    }
    else if(play_has_)
    {
        now_cuefile_->setText(tr("No cue file: lights follow the service's intro / recap / credits marks only."));
    }
    if(play_has_)
    {
        /* Next cue after the playhead (in stream time). */
        const double shift_s = (double)(play_file_.offset_ms - lights_delay_ms_) / 1000.0;
        const MovieSync::StreamCue* next = nullptr;
        for(const MovieSync::StreamCue& c : play_file_.cues)
        {
            if((double)c.t_ms / 1000.0 - shift_s > pos)
            {
                next = &c;
                break;
            }
        }
        if(next)
        {
            const double in_s = (double)next->t_ms / 1000.0 - shift_s - pos;
            now_next_->setText(tr("Next: %1 in %2%3")
                                   .arg(effectDisplayName(QString::fromStdString(next->effect_id)), FormatClock(in_s),
                                        next->edge == "level" ? tr(" (held)") : QString()));
        }
        else
        {
            now_next_->setText(tr("No more cues in this title"));
        }
    }
    if(!stream_file_ && !play_has_ && st.service.rfind("app:", 0) == 0)
    {
        /* Not a known service (a browser tab without the extension, another app): no ID. */
        now_cuefile_->setText(tr("No cue file for this title. Without the browser extension it is matched by title and "
                                 "length only: give the cue file this \"title\" and \"duration_ms\" (or use the "
                                 "extension for exact IDs)."));
        now_next_->clear();
    }
    else if(!stream_file_ && !play_has_)
    {
        now_cuefile_->setText(tr("No cue file for this title. Add one to movie-sync/streams (service \"%1\", id \"%2\") "
                                 "and press Reload.")
                                  .arg(QString::fromStdString(st.service), QString::fromStdString(st.id)));
        now_next_->clear();
    }
}

void MovieSyncEffect::SetupCustomUI(QWidget* parent)
{
    if(!parent)
    {
        return;
    }
    bindTab();

    QWidget* panel = new QWidget();
    panel->setObjectName(QStringLiteral("MovieSyncEffectSettings"));
    QVBoxLayout* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(8);

    /* ---- Now playing: a section like the others, open by default ---- */
    QWidget* now_body = new QWidget();
    QVBoxLayout* now_layout = new QVBoxLayout(now_body);
    now_layout->setContentsMargins(0, 0, 0, 0);
    now_layout->setSpacing(6);
    QFrame* card = new QFrame(now_body);
    QVBoxLayout* card_layout = new QVBoxLayout(card);
    card_layout->setContentsMargins(10, 8, 10, 8);
    card_layout->setSpacing(3);
    /* Banner across the top of the card, the details under it. */
    now_art_ = new QLabel(card);
    now_art_->setAlignment(Qt::AlignCenter);
    now_art_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    now_art_->setMinimumWidth(0);
    now_art_->hide();
    card_layout->addWidget(now_art_);
    QVBoxLayout* card_info = new QVBoxLayout();
    card_info->setSpacing(3);
    card_layout->addLayout(card_info);
    now_source_ = new QLabel(card);
    PluginUiApplyMutedSecondaryLabel(now_source_);
    card_info->addWidget(now_source_);
    now_title_ = new QLabel(card);
    QFont title_font = now_title_->font();
    title_font.setBold(true);
    title_font.setPointSizeF(title_font.pointSizeF() * 1.2);
    now_title_->setFont(title_font);
    now_title_->setWordWrap(true);
    now_title_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    card_info->addWidget(now_title_);
    now_meta_ = new QLabel(card);
    now_meta_->setWordWrap(true);
    PluginUiApplyMutedSecondaryLabel(now_meta_);
    card_info->addWidget(now_meta_);
    now_synopsis_ = new QLabel(card);
    now_synopsis_->setWordWrap(true);
    PluginUiApplyMutedSecondaryLabel(now_synopsis_);
    card_info->addWidget(now_synopsis_);
    now_time_ = new QLabel(card);
    card_info->addWidget(now_time_);
    now_next_ = new QLabel(card);
    QFont next_font = now_next_->font();
    next_font.setBold(true);
    now_next_->setFont(next_font);
    card_info->addWidget(now_next_);
    card_info->addStretch(1);
    timeline_ = new MovieSyncTimeline(card);
    card_layout->addWidget(timeline_);
    now_cuefile_ = new QLabel(card);
    now_cuefile_->setWordWrap(true);
    now_cuefile_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    PluginUiApplyMutedSecondaryLabel(now_cuefile_);
    card_layout->addWidget(now_cuefile_);
    now_layout->addWidget(card);
    card->setFrameShape(QFrame::NoFrame);
    card_layout->setContentsMargins(0, 0, 0, 0);

    connections_label_ = new QLabel(now_body);
    connections_label_->setTextFormat(Qt::RichText);
    connections_label_->setWordWrap(true);
    now_layout->addWidget(connections_label_);

    status_label_ = new QLabel(now_body);
    status_label_->setWordWrap(true);
    PluginUiApplyMutedSecondaryLabel(status_label_);
    now_layout->addWidget(status_label_);
    PluginUiAddSectionBlock(layout, tr("Now playing"), tr("What's playing, where the cues come from, and the timeline."),
                            now_body);

    /* ---- Activity log ---- */
    QWidget* log_body = new QWidget();
    QVBoxLayout* log_layout = new QVBoxLayout(log_body);
    log_layout->setContentsMargins(0, 0, 0, 0);
    log_list_ = new QListWidget(log_body);
    log_list_->setMinimumHeight(160);
    log_list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    log_list_->setUniformItemSizes(true);
    log_list_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    log_layout->addWidget(log_list_);
    QHBoxLayout* log_row = new QHBoxLayout();
    QPushButton* copy_log = new QPushButton(tr("Copy"), log_body);
    copy_log->setToolTip(tr("Copy the selected lines (or all of them) to the clipboard"));
    connect(copy_log, &QPushButton::clicked, this, [this]() {
        QStringList lines;
        const QList<QListWidgetItem*> sel = log_list_->selectedItems();
        for(int i = log_list_->count() - 1; i >= 0; --i)
        {
            QListWidgetItem* it = log_list_->item(i);
            if(sel.isEmpty() || sel.contains(it))
            {
                lines << it->text();
            }
        }
        QApplication::clipboard()->setText(lines.join(QLatin1Char('\n')));
    });
    log_row->addWidget(copy_log);
    QPushButton* clear_log = new QPushButton(tr("Clear"), log_body);
    connect(clear_log, &QPushButton::clicked, log_list_, &QListWidget::clear);
    log_row->addWidget(clear_log);
    log_row->addStretch(1);
    log_layout->addLayout(log_row);
    PluginUiAddSectionBlock(layout, tr("Activity"),
                            tr("What Movie Sync did: cues fired, held looks on and off, title matches, "
                               "pauses, seeks and ads. [film time] is where playback was."),
                            log_body);
    PluginCardSection::SetTabFor(log_body, tr("Setup"));

    /* ---- Looks library ---- */
    QWidget* looks_body = new QWidget();
    QVBoxLayout* looks_layout = new QVBoxLayout(looks_body);
    looks_layout->setContentsMargins(0, 0, 0, 0);
    QFormLayout* filter_form = new QFormLayout();
    filter_form->setContentsMargins(0, 0, 0, 0);
    category_combo_ = new QComboBox(looks_body);
    category_combo_->setToolTip(tr("Filter by category folder"));
    connect(category_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MovieSyncEffect::onCategoryChanged);
    filter_form->addRow(tr("Category"), category_combo_);
    looks_layout->addLayout(filter_form);

    effect_list_ = new QListWidget(looks_body);
    effect_list_->setMinimumHeight(180);
    effect_list_->setSelectionMode(QAbstractItemView::SingleSelection);
    connect(effect_list_, &QListWidget::currentRowChanged, this, &MovieSyncEffect::onEffectSelectionChanged);
    connect(effect_list_, &QListWidget::itemDoubleClicked, this, &MovieSyncEffect::onEffectDoubleClicked);
    looks_layout->addWidget(effect_list_, 1);

    notes_label_ = new QLabel(looks_body);
    notes_label_->setWordWrap(true);
    PluginUiApplyMutedSecondaryLabel(notes_label_);
    notes_label_->setText(tr("Notes: —"));
    looks_layout->addWidget(notes_label_);

    QHBoxLayout* row = new QHBoxLayout();
    QPushButton* reload = new QPushButton(tr("Reload"), looks_body);
    reload->setToolTip(tr("Reload the looks and the stream cue files"));
    connect(reload, &QPushButton::clicked, this, &MovieSyncEffect::onReloadCatalog);
    row->addWidget(reload);
    preview_button_ = new QPushButton(tr("Preview"), looks_body);
    preview_button_->setToolTip(tr("Play the selected look once"));
    connect(preview_button_, &QPushButton::clicked, this, &MovieSyncEffect::onPreview);
    row->addWidget(preview_button_);
    stop_button_ = new QPushButton(tr("Stop"), looks_body);
    stop_button_->setEnabled(false);
    stop_button_->setToolTip(tr("Stop the current preview or cue"));
    connect(stop_button_, &QPushButton::clicked, this, &MovieSyncEffect::onStopPreview);
    row->addWidget(stop_button_);
    row->addStretch(1);
    looks_layout->addLayout(row);
    PluginUiAddSectionBlock(layout, tr("Looks library"),
                            tr("Every look a cue can name. Double-click or Preview to see one."), looks_body);
    PluginCardSection::SetTabFor(looks_body, tr("Looks"));

    /* ---- Settings ---- */
    QWidget* set_body = new QWidget();
    QVBoxLayout* set_layout = new QVBoxLayout(set_body);
    set_layout->setContentsMargins(0, 0, 0, 0);
    api_check_ = new QCheckBox(tr("Enable Script API (127.0.0.1)"), set_body);
    api_check_->setToolTip(tr("VLC and the browser extension talk to Movie Sync through this"));
    api_check_->setChecked(api_enabled_);
    connect(api_check_, &QCheckBox::toggled, this, &MovieSyncEffect::onApiToggled);
    set_layout->addWidget(api_check_);
    allow_strobe_check_ = new QCheckBox(tr("Allow photosensitive looks"), set_body);
    allow_strobe_check_->setChecked(allow_photosensitive_);
    connect(allow_strobe_check_, &QCheckBox::toggled, this, &MovieSyncEffect::onAllowStrobeToggled);
    set_layout->addWidget(allow_strobe_check_);
    auto_safety_check_ = new QCheckBox(tr("Block them for titles marked photosensitive"), set_body);
    auto_safety_check_->setToolTip(tr("Prime Video marks some titles Photosensitive, and advisories can mention flashing "
                                      "lights. With this on, photosensitive looks are blocked while such a title plays, "
                                      "even if they are allowed above. Off: the title is only noted in the log."));
    auto_safety_check_->setChecked(auto_safety_);
    connect(auto_safety_check_, &QCheckBox::toggled, this, [this](bool on) {
        auto_safety_ = on;
        if(!on)
        {
            restoreTitleSafety();
        }
        details_sig_.clear(); /* look at the playing title again */
    });
    set_layout->addWidget(auto_safety_check_);
    QFormLayout* stream_form = new QFormLayout();
    stream_form->setContentsMargins(0, 0, 0, 0);
    lights_delay_spin_ = new QSpinBox(set_body);
    lights_delay_spin_->setRange(-2000, 2000);
    lights_delay_spin_->setSingleStep(25);
    lights_delay_spin_->setSuffix(tr(" ms"));
    lights_delay_spin_->setValue(lights_delay_ms_);
    lights_delay_spin_->setToolTip(tr("Positive: cues fire later (your TV or Bluetooth makes the picture / "
                                      "sound lag behind). Negative: cues fire earlier (your LED devices are "
                                      "slow to change)."));
    connect(lights_delay_spin_, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int v) {
        lights_delay_ms_ = v;
        timeline_key_.clear();
    });
    stream_form->addRow(tr("Lights delay"), lights_delay_spin_);
    /* What lights do in the parts of a title the service marks (Netflix, Prime, Crunchyroll):
       held for as long as the part lasts, cue file or not. */
    const QString mark_names[3] = {tr("During the intro"), tr("During the recap"), tr("During end credits")};
    for(int i = 0; i < 3; ++i)
    {
        marker_combo_[i] = new QComboBox(set_body);
        marker_combo_[i]->setToolTip(tr("A look held while the service's marked part plays (works without a cue file). "
                                        "Nothing = leave the lights to the cue file."));
        connect(marker_combo_[i], QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, i](int) {
            marker_look_[i] = marker_combo_[i]->currentData().toString().toStdString();
        });
        stream_form->addRow(mark_names[i], marker_combo_[i]);
    }
    set_layout->addLayout(stream_form);
    help_label_ = new QLabel(
        tr("<b>Movies (VLC):</b> put Movie.movie_sync.json next to the video, enable the Script API, play in VLC.<br>"
           "<b>Streaming</b> (Netflix, Prime Video, Crunchyroll, Disney+ and others): install the browser extension "
           "(integrations/browser-extension); it also works in the Netflix / Prime Video apps on Windows. Without it, "
           "apps that report to Windows media controls or Linux MPRIS still work (by title and length). Cue files go in movie-sync/streams/ "
           "(VLC sidecar format plus \"streams\": [{\"service\", \"id\"}]); press Reload after adding one.<br>"
           "<b>Artwork:</b> the service's own image is shown when it gives one; put <i>name</i>.jpg or .png next to "
           "<i>name</i>.movie_sync.json to use your own."),
        set_body);
    help_label_->setWordWrap(true);
    help_label_->setTextFormat(Qt::RichText);
    PluginUiApplyMutedSecondaryLabel(help_label_);
    set_layout->addWidget(help_label_);
    PluginUiAddSectionBlock(layout, tr("Settings and help"), QString(), set_body);
    PluginCardSection::SetTabFor(set_body, tr("Setup"));

    AddWidgetToParent(panel, parent);

    onReloadCatalog();
    if(api_enabled_)
    {
        startListener();
    }
    else
    {
        setStatus(tr("Script API off"));
    }
    stream_label_ms_ = 0;
    refreshNowPlaying(SteadyNowMs());
    logEvent(MovieSyncLog::Kind::Info, tr("Movie Sync ready: %1 look(s), %2 stream cue file(s)")
                                           .arg(effect_list_->count())
                                           .arg(stream_cues_.Count()),
             false);
}

void MovieSyncEffect::onCategoryChanged(int)
{
    refreshEffectList();
}

void MovieSyncEffect::onEffectSelectionChanged()
{
    const QString id = selectedEffectId();
    if(!notes_label_)
    {
        return;
    }
    if(id.isEmpty())
    {
        notes_label_->setText(tr("Notes: —"));
        return;
    }
    const MovieSync::CatalogEffect* meta = MovieSync::FindEffect(catalog_, id.toStdString());
    if(!meta)
    {
        notes_label_->setText(tr("Notes: unknown look (%1)").arg(id));
        return;
    }
    const QString notes = meta->photosensitive ? tr("photosensitive") : tr("none");
    // Sidecar authors need the stable Movie Sync id next to the display name.
    notes_label_->setText(tr("Notes: %1  ·  id: %2").arg(notes, id));
}

void MovieSyncEffect::onEffectDoubleClicked()
{
    fireSelectedCatalogEffect();
}

void MovieSyncEffect::refreshCategoryCombo()
{
    if(!category_combo_)
    {
        return;
    }
    const QString previous = category_combo_->currentData().toString();
    QSignalBlocker blocker(category_combo_);
    category_combo_->clear();
    category_combo_->setEnabled(true);

    std::set<std::string> cats;
    for(const MovieSync::CatalogEffect& e : catalog_.effects)
    {
        cats.insert(e.category.empty() ? "uncategorized" : e.category);
    }
    for(const std::string& cat : cats)
    {
        category_combo_->addItem(QString::fromStdString(cat), QString::fromStdString(cat));
    }
    if(category_combo_->count() == 0)
    {
        category_combo_->addItem(tr("(empty)"), QString());
        return;
    }
    int idx = category_combo_->findData(previous);
    if(idx < 0)
    {
        idx = 0;
    }
    category_combo_->setCurrentIndex(idx);
}

void MovieSyncEffect::refreshEffectList()
{
    if(!effect_list_)
    {
        return;
    }
    const QString previous_id = selectedEffectId();
    QSignalBlocker blocker(effect_list_);
    effect_list_->clear();

    const QString cat = selectedCategory();
    for(const MovieSync::CatalogEffect& e : catalog_.effects)
    {
        const QString ecat = QString::fromStdString(e.category.empty() ? "uncategorized" : e.category);
        if(!cat.isEmpty() && ecat != cat)
        {
            continue;
        }
        QListWidgetItem* item = new QListWidgetItem(QString::fromStdString(e.name));
        item->setData(Qt::UserRole, QString::fromStdString(e.id));
        QString tip = tr("Movie Sync id: %1").arg(QString::fromStdString(e.id));
        if(e.photosensitive)
        {
            tip += tr(" · photosensitive");
        }
        item->setToolTip(tip);
        effect_list_->addItem(item);
    }

    int restore = -1;
    for(int i = 0; i < effect_list_->count(); ++i)
    {
        if(effect_list_->item(i)->data(Qt::UserRole).toString() == previous_id)
        {
            restore = i;
            break;
        }
    }
    if(restore < 0 && effect_list_->count() > 0)
    {
        restore = 0;
    }
    effect_list_->setCurrentRow(restore);
    onEffectSelectionChanged();
    refreshMarkerCombos();
}

void MovieSyncEffect::setStatus(const QString& text)
{
    if(status_label_)
    {
        status_label_->setText(text);
    }
}

void MovieSyncEffect::setPlayingUi(bool playing)
{
    if(preview_button_)
    {
        preview_button_->setEnabled(!playing);
    }
    if(stop_button_)
    {
        stop_button_->setEnabled(playing);
    }
}

QString MovieSyncEffect::selectedEffectId() const
{
    if(!effect_list_)
    {
        return {};
    }
    QListWidgetItem* item = effect_list_->currentItem();
    if(!item)
    {
        return {};
    }
    return item->data(Qt::UserRole).toString();
}

QString MovieSyncEffect::selectedCategory() const
{
    if(!category_combo_)
    {
        return {};
    }
    return category_combo_->currentData().toString();
}
