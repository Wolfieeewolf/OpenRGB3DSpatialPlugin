// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef AUDIOREACTIVEUI_H
#define AUDIOREACTIVEUI_H

#include <QString>
#include <functional>

class QObject;
class QVBoxLayout;
class QWidget;
struct AudioReactiveSettings3D;

/** The audio settings of an effect. The rows write to `cfg`, which has to outlive them. */
namespace AudioReactiveUi
{

void AppendListenSection(QVBoxLayout* layout, AudioReactiveSettings3D& cfg, QObject* owner,
                         const std::function<void()>& on_changed);
void AppendWaveSection(QVBoxLayout* layout, AudioReactiveSettings3D& cfg, QObject* owner,
                       const std::function<void()>& on_changed);

struct FeelOptions
{
    bool beats = false; /**< smoothing is about finding the beats */
    QString edge_label; /**< no such row when empty */
    QString edge_tip;
};
void AppendFeelSection(QVBoxLayout* layout, AudioReactiveSettings3D& cfg, QObject* owner,
                       const std::function<void()>& on_changed, const FeelOptions& options);
void AppendColorSection(QVBoxLayout* layout, AudioReactiveSettings3D& cfg, QObject* owner,
                        const std::function<void()>& on_changed);

/** Shows `cfg` in the rows below `host`. */
void SyncSettings(QWidget* host, const AudioReactiveSettings3D& cfg);

}

#endif
