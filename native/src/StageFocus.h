// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <window.h>
#include <workspace.h>

namespace Kadunce
{
// A stage gives the focus only to a window on the workspace shown. Asked to
// focus a window on another workspace, KWin either switches there or, where
// the person chose that apps open on another workspace come here, adds the
// workspace shown to the window's own. A stage settling a workspace that is
// not shown, as a window leaves it for another, would so pull its own windows
// onto the one in use.
inline void focusShownWindow(KWin::Window *window)
{
    if (window && window->isOnCurrentDesktop()) KWin::workspace()->activateWindow(window, true);
}
} // namespace Kadunce
