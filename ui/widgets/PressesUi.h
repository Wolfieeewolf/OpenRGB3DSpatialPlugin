// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef PRESSESUI_H
#define PRESSESUI_H

#include <functional>

class Presses;
class QObject;
class QVBoxLayout;
class QWidget;

/** Which presses an effect shows, and what the plugin may read. The rows write to `presses`, which has to outlive them. */
namespace PressesUi
{

void AppendSection(QVBoxLayout* layout, Presses& presses, QObject* owner, const std::function<void()>& on_changed);
/** Shows `presses` in the rows below `host`. */
void Sync(QWidget* host, const Presses& presses);

}

#endif
