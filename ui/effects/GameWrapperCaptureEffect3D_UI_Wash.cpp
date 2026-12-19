// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameWrapperCaptureEffect3D.h"
#include "GameWrapperCaptureWidgets.h"
#include "PluginCard.h"
#include "PluginTheme.h"
#include "Game/GameLightingFormat.h"
#include "ui_GameWrapperChannelCard.h"

#include <QCheckBox>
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
        ch.row->setSubtitle(QStringLiteral("→ controllers"));
        ch.row->setStatus(QStringLiteral("Idle"), PluginTheme::Status::Off);
        ch.row->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

        ch.enable = new QCheckBox(QStringLiteral("On"), ch.row);
        ch.enable->setChecked(m.enabled);
        ch.enable->setAccessibleName(QStringLiteral("Enable game %1 channel").arg(name));
        if(id == GameLightingFormat::DeviceId::ChromaLink)
        {
            ch.enable->setToolTip(
                QStringLiteral(
                    "Chroma Link: five virtual LEDs (CL1–CL5) for 3rd-party Chroma strips/cases/"
                    "lights — not whole-room. Off by default; enable and assign LED-strip / case / "
                    "light controllers under → controllers. CL1 is the base colour on all linked "
                    "LEDs; CL2–CL5 are optional motion overlays."));
        }
        else
        {
            ch.enable->setToolTip(QStringLiteral("Include this game channel from the feed."));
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
        ch.dest_btn = form.destButton;
        ch.dest_btn->setAccessibleName(QStringLiteral("%1 controllers").arg(name));
        ch.dest_btn->setMenu(new QMenu(ch.dest_btn));

        form_root->deleteLater();

        QObject::connect(ch.enable, &QCheckBox::toggled, channels_host, [this, &s, &m, i](bool on) {
            m.enabled = on;
            if(!s.active_game.empty())
                s.game_profiles[s.active_game] = s.devices;
            RefreshDestButtonFor(i);
            emit ParametersChanged();
        });

        QMenu* map_ctx = new QMenu(ch.row);
        map_ctx->addAction(QStringLiteral("Toggle enable"), ch.enable, &QCheckBox::click);
        map_ctx->addAction(QStringLiteral("Edit controllers…"), this, [btn = ch.dest_btn]() {
            if(btn)
                btn->showMenu();
        });
        map_ctx->addAction(QStringLiteral("Clear controllers"), this, [this, i]() {
            capture_settings_.devices[i].ClearDestinations();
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
    wash_live_card_->setTitle(QStringLiteral("Wash"));
    wash_live_card_->setStatus(QStringLiteral("Idle"), PluginTheme::Status::Off);
    wash_live_card_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    wash_swatch_ = new ChromaGridPreview(wash_live_card_);
    wash_swatch_->setFixedHeight(48);
    wash_live_card_->body()->addWidget(wash_swatch_);

    wash_status_ = new QLabel(wash_live_card_);
    wash_status_->setWordWrap(true);
    wash_status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    wash_live_card_->body()->addWidget(wash_status_);

    ApplySemanticWashCopy(GameWrapperCapture::FeedMode::LightFx);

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
        GameWrapperCapture::IsSemanticWashMode(mode) ? mode : GameWrapperCapture::FeedMode::LightFx;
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
