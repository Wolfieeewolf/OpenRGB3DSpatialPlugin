// SPDX-License-Identifier: GPL-2.0-or-later
// Setup tab of the Game wrapper panel: what each kind of game needs, and the two-systems picker.
// The "Details" tile (SDK server, signal) is GameWrapperStatusCard, placed by the panel form.

#include "GameWrapperCaptureEffect3D.h"
#include "Game/Cs2GsiListener.h"
#include "PluginCard.h"
#include "PluginStatusChip.h"
#include "PluginTheme.h"

#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSizePolicy>
#include <QVBoxLayout>
#include <chrono>

namespace
{

long long NowMs()
{
    return (long long)std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

QLabel* MutedLabel(const QString& text, QWidget* parent)
{
    QLabel* l = new QLabel(text, parent);
    l->setWordWrap(true);
    QPalette pal = l->palette();
    pal.setColor(QPalette::WindowText, PluginTheme::MutedText(pal));
    l->setPalette(pal);
    return l;
}

/** One game row: name and a muted line on the left, its status chip and buttons on the right. */
QWidget* GameRow(QWidget* parent, const QString& name, QLabel** detail, PluginStatusChip** chip,
                 QHBoxLayout** buttons)
{
    QWidget* row = new QWidget(parent);
    QHBoxLayout* l = new QHBoxLayout(row);
    l->setContentsMargins(0, 2, 0, 2);
    l->setSpacing(8);
    QVBoxLayout* text = new QVBoxLayout();
    text->setSpacing(0);
    text->addWidget(new QLabel(name, row));
    *detail = MutedLabel(QString(), row);
    text->addWidget(*detail);
    l->addLayout(text, 1);
    *buttons = new QHBoxLayout();
    (*buttons)->setSpacing(4);
    l->addLayout(*buttons);
    *chip = new PluginStatusChip(row);
    l->addWidget(*chip, 0, Qt::AlignVCenter);
    return row;
}

} // namespace


void GameWrapperCaptureEffect3D::MountSetupTab(QWidget* host)
{
    QVBoxLayout* host_l = host ? qobject_cast<QVBoxLayout*>(host->layout()) : nullptr;
    if(!host_l || setup_cs2_chip_)
        return;

    PluginCard* games = new PluginCard(host);
    games->setTitle(QStringLiteral("Your games"));
    games->setSubtitle(QStringLiteral("What each kind of game needs to reach your lights"));
    games->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    QHBoxLayout* buttons = nullptr;
    games->body()->addWidget(
        GameRow(games, QStringLiteral("Counter-Strike 2"), &setup_cs2_detail_, &setup_cs2_chip_, &buttons));
    cs2_install_btn_ = new QPushButton(QStringLiteral("Install"), games);
    cs2_install_btn_->setToolTip(QStringLiteral("Add the OpenRGB game-state file to CS2's cfg folder (Ctrl+Shift+G)"));
    cs2_install_btn_->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+G")));
    cs2_uninstall_btn_ = new QPushButton(QStringLiteral("Remove"), games);
    cs2_uninstall_btn_->setToolTip(QStringLiteral("Remove the OpenRGB game-state file from CS2"));
    buttons->addWidget(cs2_install_btn_);
    buttons->addWidget(cs2_uninstall_btn_);
    connect(cs2_install_btn_, &QPushButton::clicked, this, &GameWrapperCaptureEffect3D::InstallCs2GsiCfg);
    connect(cs2_uninstall_btn_, &QPushButton::clicked, this, &GameWrapperCaptureEffect3D::UninstallCs2GsiCfg);

    games->body()->addWidget(
        MutedLabel(QStringLiteral("amBX, Razer Chroma, Logitech, LightFX and iCUE games need our file beside the "
                                  "game (see SUPPORTED_GAMES.md) and show up when they start."),
                   games));
    host_l->addWidget(games);

    MountPreferredSystemTile(host);
    RefreshSetupStatus(true);
}

void GameWrapperCaptureEffect3D::RefreshSetupStatus(bool force_probe)
{
    if(!setup_cs2_chip_)
        return;

    /* Registry and Steam-library probes: while the Setup tab shows, at most every few seconds. */
    const long long now = NowMs();
    if(!force_probe && (!setup_cs2_chip_->isVisible() || (setup_probe_ms_ != 0 && now - setup_probe_ms_ < 5000)))
        return;
    setup_probe_ms_ = now;

    const QString dir = Cs2GsiListener::FindCs2CfgDir();
    const bool cs2_found = !dir.isEmpty();
    const bool cs2_on =
        cs2_found && QFileInfo::exists(QDir(dir).filePath(QString::fromLatin1(Cs2GsiListener::kCfgFileName)));
    if(!cs2_found)
        setup_cs2_chip_->setStatus(QStringLiteral("Not installed"), PluginTheme::Status::Off);
    else if(cs2_on)
        setup_cs2_chip_->setStatus(QStringLiteral("Mod on"), PluginTheme::Status::Active);
    else
        setup_cs2_chip_->setStatus(QStringLiteral("Install"), PluginTheme::Status::Warning);
    setup_cs2_detail_->setText(!cs2_found ? QStringLiteral("CS2 not found in your Steam libraries.")
                               : cs2_on   ? QStringLiteral("CS2 tells the plugin what happens in a match.")
                                          : QStringLiteral("Install the game-state file, then restart CS2."));
    cs2_install_btn_->setVisible(cs2_found && !cs2_on);
    cs2_uninstall_btn_->setVisible(cs2_on);
    RefreshCs2GsiStatus();
}

void GameWrapperCaptureEffect3D::RefreshCs2GsiStatus()
{
    if(setup_cs2_chip_ && cs2_gsi_)
        setup_cs2_chip_->setToolTip(cs2_gsi_->statusLine());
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
    RefreshSetupStatus(true);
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
    RefreshSetupStatus(true);
}
