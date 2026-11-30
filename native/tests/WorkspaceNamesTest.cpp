/* SPDX-License-Identifier: GPL-2.0-or-later */
// Which workspace names are the person's, so an emptied workspace with one
// stays: a name given in KDE's own settings counts as much as one given in
// Table, and only a placeholder or the application name Kadunce gave lets it go.
#include "WorkspaceNames.h"

#include <cstdlib>
#include <iostream>

using namespace Kadunce;

namespace {
void require(bool value, const char *message)
{
    if (!value) { std::cerr << message << '\n'; std::exit(1); }
}
const QString New = QStringLiteral("New");
} // namespace

int main()
{
    require(placeholderWorkspaceName(QStringLiteral("Desktop 3"), New), "KDE's Desktop N is no name");
    require(placeholderWorkspaceName(QStringLiteral(" "), New), "blank is no name");
    require(placeholderWorkspaceName(New, New), "New is no name");
    require(!placeholderWorkspaceName(QStringLiteral("Dev"), New), "Dev is a name");

    // Named in KDE's settings, never by Kadunce: kept, at start and later.
    require(personsWorkspaceName(QStringLiteral("Dev"), New, std::nullopt, false), "Dev is kept");
    require(personsWorkspaceName(QStringLiteral("Every day"), New, std::nullopt, false), "Every day is kept");
    // The application name Kadunce gave: not kept.
    require(!personsWorkspaceName(QStringLiteral("Kdenlive"), New, QStringLiteral("Kdenlive"), false),
            "the name Kadunce gave is not the person's");
    // Renamed since Kadunce named it: the person's.
    require(personsWorkspaceName(QStringLiteral("Edit"), New, QStringLiteral("Kdenlive"), false),
            "a name changed from Kadunce's is the person's");
    // Named by Kadunce before it kept a record: an installed application's
    // name is taken as Kadunce's.
    require(!personsWorkspaceName(QStringLiteral("Kdenlive"), New, std::nullopt, true),
            "an unrecorded application name is not kept");
    require(!personsWorkspaceName(QStringLiteral("Desktop 2"), New, std::nullopt, false), "a placeholder is never kept");
    std::cout << "workspace names: ok\n";
    return 0;
}
