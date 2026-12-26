// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QtGlobal>

#ifdef Q_OS_LINUX

#include <QObject>
#include <QString>
#include <QVariantMap>

namespace Trigger
{

class LinuxTriggerSource;

class LinuxLoginWatcher : public QObject
{
    Q_OBJECT
public:
    explicit LinuxLoginWatcher(LinuxTriggerSource* owner);

    bool Connect();
    void Disconnect();

public slots:
    void onPrepareForSleep(bool sleeping);
    void onSessionPropertiesChanged(const QString& interface,
                                    const QVariantMap& changed,
                                    const QStringList& invalidated);

private:
    bool ResolveSessionPath();
    void PollLockedHint();
    void SetLocked(bool locked, bool notify);

    LinuxTriggerSource* owner_ = nullptr;
    QString session_path_;
    bool have_lock_ = false;
    bool locked_ = false;
};

} // namespace Trigger

#endif
