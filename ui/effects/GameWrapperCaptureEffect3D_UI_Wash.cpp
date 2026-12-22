// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameWrapperCaptureEffect3D.h"
#include "GameWrapperCaptureWidgets.h"
#include "GameWrapperLightPicker.h"
#include "PluginCard.h"
#include "PluginTheme.h"
#include "Game/GameLightingFormat.h"
#include "ui_GameWrapperChannelCard.h"

#include <QCheckBox>
#include <QGridLayout>
#include <QLabel>
#include <QMenu>
#include <QSizePolicy>
#include <QToolButton>
#include <QVBoxLayout>

void GameWrapperCaptureEffect3D::BuildChannelRows(QWidget* channels_host, QVBoxLayout* body)
{
    if(!channels_host || !body)
        return;

    GameWrapperCapture::Settings& s = capture_settings_;
    for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
    {
        ChannelRow& ch = channel_rows_[i];
        if(ch.row)
            continue;

        const GameLightingFormat::DeviceId id = static_cast<GameLightingFormat::DeviceId>(i);
        GameWrapperCapture::DeviceMapping& m = s.devices[i];
        const QString name = QString::fromUtf8(GameLightingFormat::DeviceName(id));

        Ui::GameWrapperChannelCard form;
        QWidget* form_root = new QWidget(channels_host);
        form.setupUi(form_root);

        ch.row = new PluginCard(channels_host);
        ch.row->setTitle(name);
        ch.row->setSubtitle(QStringLiteral("Choose lights"));
        ch.row->setStatus(QStringLiteral("Idle"), PluginTheme::Status::Off);
        ch.row->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

        ch.enable = new QCheckBox(QStringLiteral("On"), ch.row);
        ch.enable->setChecked(m.enabled);
        ch.enable->setAccessibleName(QStringLiteral("Show the game's %1 channel").arg(name));
        if(id == GameLightingFormat::DeviceId::ChromaLink)
        {
            ch.enable->setToolTip(
                QStringLiteral("Chroma Link is five colours the game sends to extra lights such as strips "
                               "and cases. Off at first: turn it on and pick lights for each colour. "
                               "Link 1 is the base colour; links 2 to 5 add movement."));
        }
        else
        {
            ch.enable->setToolTip(QStringLiteral("Show what the game sends on this channel."));
        }
        ch.row->setHeaderWidget(ch.enable);

        if(form.outerLayout)
            form.outerLayout->removeWidget(form.bodyContent);
        form.bodyContent->setParent(ch.row);
        ch.row->body()->addWidget(form.bodyContent);

        ch.swatch = new ChannelColorSwatch(form.swatchHost);
        {
            QVBoxLayout* sl = new QVBoxLayout(form.swatchHost);
            sl->setContentsMargins(0, 0, 0, 0);
            sl->addWidget(ch.swatch);
        }
        ch.text = form.lookText;
        ch.matrix = new ChromaGridPreview(form.matrixHost);
        ch.matrix->setFixedHeight(28);
        ch.matrix->setMaximumHeight(28);
        {
            QVBoxLayout* ml = new QVBoxLayout(form.matrixHost);
            ml->setContentsMargins(0, 0, 0, 0);
            ml->addWidget(ch.matrix);
        }
        /* Light dropdowns: one row per light, + adds another. */
        QBoxLayout* body_l = qobject_cast<QBoxLayout*>(form.bodyContent->layout());
        if(id == GameLightingFormat::DeviceId::ChromaLink)
        {
            /* The game sends 5 Chroma Link colours: each gets its own lights. */
            QWidget* links = new QWidget(form.bodyContent);
            QGridLayout* grid = new QGridLayout(links);
            grid->setContentsMargins(0, 0, 0, 0);
            grid->setHorizontalSpacing(8);
            grid->setVerticalSpacing(6);
            for(std::size_t k = 0; k < GameWrapperCapture::kChromaLinkSlots; ++k)
            {
                QLabel* label = new QLabel(k == 0 ? QStringLiteral("Link 1 (base)")
                                                  : QStringLiteral("Link %1").arg(k + 1),
                                           links);
                label->setToolTip(k == 0 ? QStringLiteral("The base colour: what single-colour lights show")
                                         : QStringLiteral("Adds movement on lights with more zones"));
                GameWrapperLightPicker* picker = new GameWrapperLightPicker(links);
                picker->setAccessibleName(QStringLiteral("Lights for Chroma Link colour %1").arg(k + 1));
                label->setMinimumHeight(picker->sizeHint().height()); /* level with the first dropdown */
                grid->addWidget(label, static_cast<int>(k), 0, Qt::AlignTop);
                grid->addWidget(picker, static_cast<int>(k), 1);
                ch.link_pickers[k] = picker;
                ConnectPicker(picker, i, static_cast<int>(k));
            }
            grid->setColumnStretch(1, 1);
            if(body_l)
                body_l->addWidget(links);
        }
        else
        {
            ch.picker = new GameWrapperLightPicker(form.bodyContent);
            ch.picker->setAccessibleName(QStringLiteral("%1 lights").arg(name));
            ConnectPicker(ch.picker, i, -1);
            if(body_l)
                body_l->addWidget(ch.picker);
        }

        form_root->deleteLater();

        QObject::connect(ch.enable, &QCheckBox::toggled, channels_host, [this, &s, &m, i](bool on) {
            m.enabled = on;
            m.chosen = true;
            if(!s.active_game.empty())
                s.game_profiles[s.active_game] = s.devices;
            RefreshDestButtonFor(i);
            emit ParametersChanged();
        });

        QMenu* map_ctx = new QMenu(ch.row);
        map_ctx->addAction(QStringLiteral("Turn on or off"), ch.enable, &QCheckBox::click);
        map_ctx->addAction(QStringLiteral("No lights"), this, [this, i]() {
            capture_settings_.devices[i].ClearDestinations();
            capture_settings_.devices[i].chosen = true;
            if(!capture_settings_.active_game.empty())
                capture_settings_.game_profiles[capture_settings_.active_game] = capture_settings_.devices;
            RebuildDestMenu(i);
            emit ParametersChanged();
        });
        ch.row->setContextMenuPolicy(Qt::CustomContextMenu);
        QObject::connect(ch.row, &QWidget::customContextMenuRequested, ch.row,
                         [row = ch.row, map_ctx](const QPoint& p) {
                             map_ctx->popup(row->mapToGlobal(p));
                         });

        body->addWidget(ch.row);
        RebuildDestMenu(i);
    }
}

void GameWrapperCaptureEffect3D::MountSemanticWashLane(QWidget* host)
{
    if(!host || wash_live_card_)
        return;

    wash_live_card_ = new PluginCard(host);
    wash_live_card_->setTitle(QStringLiteral("Colour"));
    wash_live_card_->setStatus(QStringLiteral("Idle"), PluginTheme::Status::Off);
    wash_live_card_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    wash_swatch_ = new ChromaGridPreview(wash_live_card_);
    wash_swatch_->setFixedHeight(48);
    wash_live_card_->body()->addWidget(wash_swatch_);

    wash_status_ = new QLabel(wash_live_card_);
    wash_status_->setWordWrap(true);
    wash_status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    wash_live_card_->body()->addWidget(wash_status_);

    ApplySemanticWashCopy(GameWrapperCapture::FeedMode::Msi);

    QVBoxLayout* host_l = qobject_cast<QVBoxLayout*>(host->layout());
    if(!host_l)
    {
        host_l = new QVBoxLayout(host);
        host_l->setContentsMargins(0, 0, 0, 0);
        host_l->setSpacing(8);
    }
    host_l->addWidget(wash_live_card_);
}

void GameWrapperCaptureEffect3D::ApplySemanticWashCopy(GameWrapperCapture::FeedMode mode)
{
    const GameWrapperCapture::FeedMode key =
        GameWrapperCapture::IsSemanticWashMode(mode) ? mode : GameWrapperCapture::FeedMode::Msi;
    const GameWrapperCapture::SemanticWashCopy& copy = GameWrapperCapture::SemanticWashCopyFor(key);
    if(wash_live_card_)
    {
        wash_live_card_->setTitle(QString::fromUtf8(copy.channel_title));
        wash_live_card_->setSubtitle(QString::fromUtf8(copy.live_subtitle));
    }
    if(wash_swatch_)
        wash_swatch_->setToolTip(QString::fromUtf8(copy.swatch_tip));
    if(wash_status_ && !GameWrapperCapture::IsSemanticWashMode(mode))
    {
        wash_status_->setText(QString::fromUtf8(copy.waiting));
        wash_status_->setToolTip(QString::fromUtf8(copy.waiting_tip));
    }
}
