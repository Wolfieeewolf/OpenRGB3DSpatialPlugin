// SPDX-License-Identifier: GPL-2.0-or-later
// Setup tab of the Game wrapper panel: how games reach the lights, and the two-systems picker.
// Games that only report state (CS2 and the like) are game integrations, not wrappers: not here.

#include "GameWrapperCaptureEffect3D.h"
#include "PluginCard.h"
#include "PluginTheme.h"

#include <QLabel>
#include <QSizePolicy>
#include <QVBoxLayout>

void GameWrapperCaptureEffect3D::MountSetupTab(QWidget* host)
{
    QVBoxLayout* host_l = host ? qobject_cast<QVBoxLayout*>(host->layout()) : nullptr;
    if(!host_l || preferred_system_tile_)
        return;

    PluginCard* games = new PluginCard(host);
    games->setTitle(QStringLiteral("Your games"));
    games->setSubtitle(QStringLiteral("How a game reaches your lights"));
    games->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    QLabel* how = new QLabel(QStringLiteral("Copy our file into the game's folder (the supported games list says "
                                            "which file and where). The game then shows up here by itself when "
                                            "it starts: amBX, Razer Chroma, Logitech, Alienware LightFX and "
                                            "Corsair iCUE games."),
                             games);
    how->setWordWrap(true);
    QPalette pal = how->palette();
    pal.setColor(QPalette::WindowText, PluginTheme::MutedText(pal));
    how->setPalette(pal);
    games->body()->addWidget(how);
    host_l->addWidget(games);

    MountPreferredSystemTile(host);
}
