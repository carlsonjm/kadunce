// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <KService>
#include <KServiceAction>

#include <QRegularExpression>
#include <QString>

namespace Kadunce
{
// Whether an application opens more than one window: its desktop entry
// offers New window, as a terminal's or a browser's does, the same entry
// the dock's sheet shows. Such an app open on another workspace opens a
// fresh window here; only an app that keeps one window is brought over, or
// followed, as Settings chose (kwinrc [Windows] ActivationDesktopPolicy).
inline bool offersNewWindow(QString application)
{
    if (application.endsWith(QStringLiteral(".desktop"))) application.chop(8);
    if (application.isEmpty()) return false;
    const KService::Ptr service = KService::serviceByDesktopName(application);
    if (!service) return false;
    static const QRegularExpression newWindow(QStringLiteral("^new[-_]?window$"),
                                              QRegularExpression::CaseInsensitiveOption);
    const auto actions = service->actions();
    for (const KServiceAction &action : actions)
        if (!action.isSeparator() && newWindow.match(action.name()).hasMatch()) return true;
    return false;
}
} // namespace Kadunce
