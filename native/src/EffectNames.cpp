/* SPDX-License-Identifier: GPL-2.0-or-later */

// Which workspace names are the person's. Table keeps them by desktop id in
// kaduncerc; a name given anywhere else, such as KDE's own workspace
// settings, is taken in as it is given and when Kadunce starts, so that no
// workspace the person named is ever dissolved for being empty.
#include <KApplicationTrader>
#include <KLocalizedString>
#include "EffectInternal.h"
#include "WorkspaceNames.h"

namespace Kadunce
{

QString newWorkspaceName()
{
    return i18nc("@label a workspace Table made empty, before an application names it", "New");
}

bool unnamedDesktop(const QString &name)
{
    return placeholderWorkspaceName(name, newWorkspaceName());
}

namespace
{
const QString ApplicationNamed = QStringLiteral("ApplicationNamedDesktops");

bool installedApplicationName(const QString &name)
{
    const auto found = KApplicationTrader::query([&name](const KService::Ptr &service) {
        return service->name() == name;
    });
    return !found.isEmpty();
}
}

void Effect::watchDesktopNames()
{
    auto *manager = KWin::VirtualDesktopManager::self();
    if (!manager) return;
    const KConfigGroup group = KSharedConfig::openConfig(QStringLiteral("kaduncerc"))->group(QStringLiteral("Table"));
    for (const QString &entry : group.readEntry(ApplicationNamed, QStringList{})) {
        const qsizetype tab = entry.indexOf(QLatin1Char('\t'));
        if (tab > 0) m_applicationNamedDesktops.insert(entry.left(tab), entry.mid(tab + 1));
    }
    const auto watch = [this](KWin::VirtualDesktop *desktop) {
        if (!desktop) return;
        connect(desktop, &KWin::VirtualDesktop::nameChanged, this, [this, desktop] { adoptGivenName(desktop, false); });
    };
    for (KWin::VirtualDesktop *desktop : manager->desktops()) {
        watch(desktop);
        adoptGivenName(desktop, true);
    }
    // One made already named, as in KDE's settings, is taken in as it comes.
    connect(manager, &KWin::VirtualDesktopManager::desktopAdded, this, [this, watch](KWin::VirtualDesktop *desktop) {
        watch(desktop);
        adoptGivenName(desktop, false);
    });
}

void Effect::adoptGivenName(KWin::VirtualDesktop *desktop, bool starting)
{
    if (!desktop || m_namedDesktops.contains(desktop->id())) return;
    const QString name = desktop->name();
    const auto given = m_applicationNamedDesktops.constFind(desktop->id());
    const std::optional<QString> givenByKadunce = given == m_applicationNamedDesktops.cend()
        ? std::nullopt : std::optional<QString>(*given);
    // Kadunce records each application name before it gives it, so a name
    // changed while it runs without that record is the person's own.
    const bool applicationsName = starting && !givenByKadunce && !unnamedDesktop(name) && installedApplicationName(name);
    if (!personsWorkspaceName(name, newWorkspaceName(), givenByKadunce, applicationsName)) return;
    m_namedDesktops.append(desktop->id());
    saveNamedDesktops();
    qInfo() << "Kadunce" << Revision << "keeps workspace" << name << "as named";
}

void Effect::nameAfterApplication(KWin::VirtualDesktop *desktop, const QString &name)
{
    if (!desktop) return;
    m_applicationNamedDesktops.insert(desktop->id(), name);
    QStringList entries;
    for (const KWin::VirtualDesktop *present : KWin::VirtualDesktopManager::self()->desktops()) {
        const auto given = m_applicationNamedDesktops.constFind(present->id());
        if (given != m_applicationNamedDesktops.cend()) entries.append(present->id() + QLatin1Char('\t') + *given);
    }
    KConfigGroup group = KSharedConfig::openConfig(QStringLiteral("kaduncerc"))->group(QStringLiteral("Table"));
    group.writeEntry(ApplicationNamed, entries);
    group.sync();
    desktop->setName(name);
}

} // namespace Kadunce
