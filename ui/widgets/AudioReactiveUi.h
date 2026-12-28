// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef AUDIOREACTIVEUI_H
#define AUDIOREACTIVEUI_H

#include <QString>
#include <functional>

class QObject;
class QVBoxLayout;
class QWidget;
struct AudioReactiveSettings3D;
class FollowMusic;

/** The audio settings of an effect. The rows write to `cfg`, which has to outlive them. */
namespace AudioReactiveUi
{

/** What an effect has a use for. */
struct MusicRows
{
    bool source = false; /**< a channel of the mixer */
    bool range  = false; /**< a part of the spectrum */
    bool lag    = false; /**< not when it only goes by hits */
};
void AppendMusicSection(QVBoxLayout* layout, AudioReactiveSettings3D& cfg, QObject* owner,
                        const std::function<void()>& on_changed, const MusicRows& rows);
void AppendWaveSection(QVBoxLayout* layout, AudioReactiveSettings3D& cfg, QObject* owner,
                       const std::function<void()>& on_changed, bool sharpness);
/** What picks the colour, for the looks that leave that to the engine. */
void AppendColorRow(QVBoxLayout* layout, AudioReactiveSettings3D& cfg, QObject* owner,
                    const std::function<void()>& on_changed);

/** Follow music, for effects that are not made for it. */
void AppendFollowMusic(QVBoxLayout* layout, FollowMusic& follow, QObject* owner, const std::function<void()>& on_changed);
void SyncFollowMusic(QWidget* host, const FollowMusic& follow);

/** Shows `cfg` in the rows below `host`. */
void SyncSettings(QWidget* host, const AudioReactiveSettings3D& cfg);

}

#endif
