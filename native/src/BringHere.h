// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "LogName.h"

#include <effect/effecthandler.h>
#include <effect/effectwindow.h>
#include <options.h>
#include <virtualdesktops.h>

#include <QDebug>

namespace Kadunce
{
// An app asked for on another workspace, where Settings says apps come here
// (kwinrc [Windows] ActivationDesktopPolicy): KWin adds the workspace in use
// to the window's own, and Shuffle moves it instead, so one window never
// stands on two workspaces. `from` is the workspace that holds it. True when
// it was moved, which tells KWin again and is handled then.
inline bool bringHereInstead(KWin::EffectWindow *window, KWin::VirtualDesktop *from)
{
    KWin::VirtualDesktop *shown = KWin::effects->currentDesktop();
    if (!window || !from || !shown || from == shown || window->isOnAllDesktops()
        || window->desktops().size() != 2 || !window->isOnDesktop(from) || !window->isOnDesktop(shown)
        || KWin::options->activationDesktopPolicy() != KWin::Options::BringToCurrentDesktop)
        return false;
    qInfo() << "Kadunce" << logNameOf(window) << "brought here from workspace" << from->name()
            << "moves rather than standing on both";
    KWin::effects->windowToDesktops(window, {shown});
    return true;
}
} // namespace Kadunce
