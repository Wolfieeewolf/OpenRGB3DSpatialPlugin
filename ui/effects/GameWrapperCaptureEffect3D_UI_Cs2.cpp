// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameWrapperCaptureEffect3D.h"
#include "Game/Cs2GsiListener.h"
#include "PluginCard.h"
#include "PluginTheme.h"

#include <QDir>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QLabel>
#include <QMessageBox>
#include <QMenu>
#include <QPushButton>
#include <QShortcut>
#include <QSizePolicy>
#include <QVBoxLayout>

void GameWrapperCaptureEffect3D::MountCs2GsiCard(QWidget* host)
{
    if(!host || cs2_gsi_card_)
        return;

    cs2_gsi_card_ = new PluginCard(host);
    cs2_gsi_card_->setTitle(QStringLiteral("CS2 GSI"));
    cs2_gsi_card_->setSubtitle(
        QStringLiteral("In-plugin listener — no Python bridge. Install cfg once, then play."));
    cs2_gsi_card_->setStatus(QStringLiteral("Off"), PluginTheme::Status::Off);
    cs2_gsi_card_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    cs2_gsi_status_ = new QLabel(cs2_gsi_card_);
    cs2_gsi_status_->setWordWrap(true);
    cs2_gsi_status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    cs2_gsi_status_->setText(QStringLiteral("Starting listener…"));
    cs2_gsi_card_->body()->addWidget(cs2_gsi_status_);

    QHBoxLayout* row = new QHBoxLayout();
    row->setSpacing(8);
    cs2_install_btn_ = new QPushButton(QStringLiteral("Install CS2 cfg"), cs2_gsi_card_);
    cs2_install_btn_->setAccessibleName(QStringLiteral("Install CS2 GSI cfg"));
    cs2_install_btn_->setToolTip(
        QStringLiteral("Write gamestate_integration_openrgb.cfg into CS2's cfg folder "
                       "(mouse, Enter when focused, or card menu). Restart CS2 after install."));
    cs2_uninstall_btn_ = new QPushButton(QStringLiteral("Remove cfg"), cs2_gsi_card_);
    cs2_uninstall_btn_->setAccessibleName(QStringLiteral("Remove CS2 GSI cfg"));
    cs2_uninstall_btn_->setToolTip(
        QStringLiteral("Remove the OpenRGB GSI cfg from CS2 (mouse, Enter, or card menu)."));
    row->addWidget(cs2_install_btn_);
    row->addWidget(cs2_uninstall_btn_);
    row->addStretch(1);
    cs2_gsi_card_->body()->addLayout(row);

    connect(cs2_install_btn_, &QPushButton::clicked, this, &GameWrapperCaptureEffect3D::InstallCs2GsiCfg);
    connect(cs2_uninstall_btn_, &QPushButton::clicked, this, &GameWrapperCaptureEffect3D::UninstallCs2GsiCfg);

    QMenu* ctx = new QMenu(cs2_gsi_card_);
    ctx->addAction(QStringLiteral("Install CS2 cfg"), this, &GameWrapperCaptureEffect3D::InstallCs2GsiCfg);
    ctx->addAction(QStringLiteral("Remove cfg"), this, &GameWrapperCaptureEffect3D::UninstallCs2GsiCfg);
    cs2_gsi_card_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(cs2_gsi_card_, &QWidget::customContextMenuRequested, this, [this, ctx](const QPoint& p) {
        if(cs2_gsi_card_)
            ctx->exec(cs2_gsi_card_->mapToGlobal(p));
    });
    QShortcut* install_sc = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+G")), cs2_gsi_card_);
    install_sc->setContext(Qt::WidgetWithChildrenShortcut);
    connect(install_sc, &QShortcut::activated, this, &GameWrapperCaptureEffect3D::InstallCs2GsiCfg);

    QVBoxLayout* host_l = qobject_cast<QVBoxLayout*>(host->layout());
    if(!host_l)
    {
        host_l = new QVBoxLayout(host);
        host_l->setContentsMargins(0, 0, 0, 0);
        host_l->setSpacing(8);
    }
    host_l->addWidget(cs2_gsi_card_);
}

void GameWrapperCaptureEffect3D::RefreshCs2GsiStatus()
{
    if(!cs2_gsi_card_ || !cs2_gsi_)
        return;
    const bool on = cs2_gsi_->isListening();
    cs2_gsi_card_->setStatus(on ? QStringLiteral("Listening") : QStringLiteral("Off"),
                             on ? PluginTheme::Status::Active : PluginTheme::Status::Off);
    if(cs2_gsi_status_)
        cs2_gsi_status_->setText(cs2_gsi_->statusLine());
}

void GameWrapperCaptureEffect3D::InstallCs2GsiCfg()
{
    const quint16 port = cs2_gsi_ ? cs2_gsi_->port() : Cs2GsiListener::kDefaultPort;
    QString dir = Cs2GsiListener::FindCs2CfgDir();
    QString err;
    if(dir.isEmpty())
    {
        QMessageBox::warning(
            this,
            QStringLiteral("CS2 GSI"),
            QStringLiteral("Could not find CS2's cfg folder. Install CS2 via Steam, or copy "
                           "gamestate_integration_openrgb.cfg into "
                           "…/Counter-Strike Global Offensive/game/csgo/cfg manually."));
        return;
    }
    if(!Cs2GsiListener::InstallCfg(dir, port, &err))
    {
        QMessageBox::warning(this, QStringLiteral("CS2 GSI"), err);
        return;
    }
    QMessageBox::information(
        this,
        QStringLiteral("CS2 GSI"),
        QStringLiteral("Installed into:\n%1\n\nRestart CS2 if it was already running. "
                       "Keep Game wrapper capture on — the plugin listens on 127.0.0.1:%2.")
            .arg(QDir(dir).filePath(QString::fromLatin1(Cs2GsiListener::kCfgFileName)))
            .arg(port));
    RefreshCs2GsiStatus();
}

void GameWrapperCaptureEffect3D::UninstallCs2GsiCfg()
{
    QString dir = Cs2GsiListener::FindCs2CfgDir();
    QString err;
    if(dir.isEmpty())
    {
        QMessageBox::information(this, QStringLiteral("CS2 GSI"),
                                 QStringLiteral("CS2 cfg folder not found — nothing to remove."));
        return;
    }
    if(!Cs2GsiListener::UninstallCfg(dir, &err))
    {
        QMessageBox::warning(this, QStringLiteral("CS2 GSI"), err);
        return;
    }
    QMessageBox::information(this, QStringLiteral("CS2 GSI"),
                             QStringLiteral("Removed OpenRGB GSI cfg from:\n%1").arg(dir));
}
