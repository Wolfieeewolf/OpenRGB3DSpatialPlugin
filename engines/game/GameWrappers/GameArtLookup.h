// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef GAMEARTLOOKUP_H
#define GAMEARTLOOKUP_H

#include <QIcon>
#include <QString>

/** Who the running game is and what art the user's own launchers keep for it.
 *  Offline only: reads files already on this PC (Steam library cache, Game Pass
 *  MicrosoftGame.Config, GOG goggame-*.info, Epic manifests, the exe's icon).
 *  Art is shown, never copied or committed. */
namespace GameArtLookup
{
struct GameInfo
{
    QString exe_path;   /**< full path of the running exe, empty if not found */
    QString name;       /**< display name (store name, else product / folder name) */
    QString store;      /**< "Steam", "Game Pass", "GOG", "Epic", or empty */
    QString art_path;   /**< local image file, empty when none */
    bool art_wide = false; /**< banner-shaped art (hero / header / splash) */
    QIcon icon;         /**< exe icon, fallback when there is no art */
};

/** Look up by exe basename as the wrapper reports it ("biahh.exe"). Cached per
 *  name; cheap after the first call. Runs on the UI thread (small file reads). */
const GameInfo& Lookup(const QString& exe_basename);

/** Same lookup from a full exe path (no process scan, no cache). */
GameInfo LookupPath(const QString& full_exe_path);

/** Split a GW01 source into the exe basename: "amBX:biahh.exe" → "biahh.exe",
 *  "Game.exe" → "Game.exe"; empty when it names no exe (plain "amBX"). */
QString ExeFromSource(const QString& source);
}

#endif
