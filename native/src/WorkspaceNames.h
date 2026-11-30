/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include <QRegularExpression>
#include <QString>

#include <optional>

namespace Kadunce
{
// KDE names a desktop it makes "Desktop N", and Table's + calls one New
// (newName). Either is no name yet: an application opened there names it.
inline bool placeholderWorkspaceName(const QString &name, const QString &newName)
{
    static const QRegularExpression kdeDefault(QStringLiteral("^Desktop \\d+$"));
    return name.trimmed().isEmpty() || kdeDefault.match(name).hasMatch() || name == newName;
}

// Whether a workspace's name is the person's, so that it stays when emptied.
// A name is the person's wherever it was given, in Table or in KDE's own
// settings, unless it is a placeholder or the application name Kadunce gave
// it (givenByKadunce, recorded when it did). A workspace Kadunce named before
// it kept that record counts as the application's when its name is an
// installed application's; any other name is kept.
inline bool personsWorkspaceName(const QString &name, const QString &newName,
                                 const std::optional<QString> &givenByKadunce, bool applicationsName)
{
    if (placeholderWorkspaceName(name, newName)) return false;
    if (givenByKadunce) return *givenByKadunce != name;
    return !applicationsName;
}
}
