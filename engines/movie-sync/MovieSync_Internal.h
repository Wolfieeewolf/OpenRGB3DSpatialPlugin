// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef MOVIESYNC_INTERNAL_H
#define MOVIESYNC_INTERNAL_H

#include <QCoreApplication>
#include <QString>

#include <algorithm>
#include <chrono>
#include <cstdint>

/* What the system's "now playing" is called here. */
inline QString SystemMediaName()
{
#if defined(_WIN32)
    return QCoreApplication::translate("MovieSyncEffect", "Windows media controls");
#elif defined(__linux__)
    return QCoreApplication::translate("MovieSyncEffect", "system media (MPRIS)");
#else
    return QCoreApplication::translate("MovieSyncEffect", "system media");
#endif
}

inline std::int64_t SteadyNowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

inline QString FormatClock(double s)
{
    const int total = (int)std::max(0.0, s);
    const int h = total / 3600;
    const int m = (total % 3600) / 60;
    const int sec = total % 60;
    return h > 0 ? QString::asprintf("%d:%02d:%02d", h, m, sec) : QString::asprintf("%d:%02d", m, sec);
}

#endif
