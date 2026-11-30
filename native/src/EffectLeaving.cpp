/* SPDX-License-Identifier: GPL-2.0-or-later */

// A window closing in a shown layout stays still and dims under the pane
// growing across it (PaneLeaving.h).
#include "EffectInternal.h"
#include <utility>

namespace Kadunce
{

void Effect::grabPaneClosing(KWin::EffectWindow *window)
{
    // KDE's closing animation shrinks a window toward its centre; a pane's
    // closing is drawn here instead. It is claimed ahead of the close, as
    // KDE's effects may hear of the close before this one does.
    if (!window || window->isDeleted() || !window->window()) return;
    void *const grabbed = window->data(KWin::WindowClosedGrabRole).value<void *>();
    const bool pane = (m_desktopStage->managesWindow(window) || closesAsOnlyCard(window))
        && motion(PaneLeavingDuration) > 1;
    if (pane && !grabbed)
        window->setData(KWin::WindowClosedGrabRole, QVariant::fromValue(static_cast<void *>(this)));
    else if (!pane && grabbed == this)
        window->setData(KWin::WindowClosedGrabRole, QVariant());
}

bool Effect::closesAsOnlyCard(const KWin::EffectWindow *window) const
{
    // The one card a display shows closes as a pane left uncovered does: it
    // stays where it stood and fades out.
    return window && m_cardStage->isActive() && !m_cardStage->presentsBento()
        && m_cardStage->presentation() == CardPresentation::Active && m_cardStage->selectedWindow() == window;
}

void Effect::holdLeavingPane(KWin::EffectWindow *window, KWin::LogicalOutput *output)
{
    if (!window || !output || !window->isOnCurrentDesktop() || motion(PaneLeavingDuration) <= 1
        || window->data(KWin::WindowClosedGrabRole).value<void *>() != this) return;
    PaneLeaver leaver{KWin::EffectWindowDeletedRef(window), output, QRectF(window->frameGeometry()), {}, false};
    leaver.timer.start();
    m_paneLeavers.insert_or_assign(window, std::move(leaver));
    qInfo().nospace() << "Kadunce " << Revision << " lets " << logNameOf(window)
                      << " close where it stood, dimming under its neighbour";
    KWin::effects->addRepaintFull();
}

std::optional<double> Effect::paneLeaverOpacity(const KWin::EffectWindow *window) const
{
    const auto leaving = m_paneLeavers.find(const_cast<KWin::EffectWindow *>(window));
    if (leaving == m_paneLeavers.end()) return std::nullopt;
    const PaneLeaver &leaver = leaving->second;
    // Covered once a pane grows to cover it, and so to the end: the layout
    // may move only after the close has been handled.
    if (!leaver.covered && leaver.output) {
        QList<QRectF> growing;
        for (const auto &moving : m_bentoMotions)
            if (moving.output == leaver.output && moving.elevated) growing.append(moving.to);
        if (m_settlingWindow && m_settleFitted && m_settlingOutput == leaver.output) growing.append(m_settleTo);
        leaver.covered = paneLeavingCovered(leaver.rect, growing);
    }
    return paneLeavingOpacity(double(leaver.timer.elapsed()), double(motion(PaneLeavingDuration)), leaver.covered);
}

void Effect::settlePaneLeavers()
{
    const qint64 duration = motion(PaneLeavingDuration);
    for (auto it = m_paneLeavers.begin(); it != m_paneLeavers.end();) {
        if (it->second.timer.elapsed() < duration && it->second.output) { ++it; continue; }
        qInfo().nospace() << "Kadunce " << Revision << " lets the closed pane go"
                          << (it->second.covered ? ", covered by its neighbour" : ", faded where it stood");
        it = m_paneLeavers.erase(it);
    }
    if (!m_paneLeavers.empty()) KWin::effects->addRepaintFull();
}


std::optional<QRectF> Effect::layoutEndRect(const KWin::EffectWindow *window) const
{
    if (m_layoutEndHold.isEmpty() || !window || window->isDeleted() || m_desktopStage->managesWindow(const_cast<KWin::EffectWindow *>(window)))
        return std::nullopt;
    // The card in use stands where it stood until it keeps a picture of its
    // own as it grows: drawn live before, it was drawn squeezed into its
    // growth from a size its app had not drawn yet.
    if (m_cardStage->isActive() && m_cardStage->presentation() == CardPresentation::Active
        && m_cardStage->activeCardIdentity() == window) {
        if (m_cardStage->liveGrowing(window)) return std::nullopt;
        const auto own = m_heldPictures.find(const_cast<KWin::EffectWindow *>(window));
        if (own != m_heldPictures.end() && own->second.picture.taken()) return std::nullopt;
    }
    for (const auto &held : m_layoutEndHold)
        if (held.window == window) return held.rect;
    return std::nullopt;
}

std::optional<QRectF> Effect::layoutEndPlaceForCardStage(const KWin::EffectWindow *window) const
{
    for (const auto &held : m_layoutEndHold)
        if (held.window == window) return held.rect;
    return std::nullopt;
}

void Effect::settleLayoutEndHold()
{
    if (m_layoutEndHold.isEmpty() || m_layoutEndThen) return;
    // Held until the card in use has grown over them and its app answered,
    // or, should it not grow, a moment; never longer than a second.
    constexpr qint64 Ungrown = 150, Longest = 900;
    KWin::EffectWindow *front = m_cardStage->isActive() && m_cardStage->presentation() == CardPresentation::Active
        ? m_cardStage->activeCardIdentity() : nullptr;
    // Growing lasts while it is drawn from the picture it had, until its app
    // has drawn into its new room: let go before, the panes it had not yet
    // covered showed wallpaper, or a flat band where its app had not drawn.
    const bool growing = front && (m_cardStage->workAreaFollowRect(front) || m_heldPictures.count(front)
                                   || m_cardStage->liveGrowing(front));
    // The card in use, once it keeps a picture of its own, is drawn from that
    // and never again from where it stood: let go of its own picture, it
    // showed the pair again for some frames.
    if (front) {
        const auto own = m_heldPictures.find(front);
        if ((own != m_heldPictures.end() && own->second.picture.taken()) || m_cardStage->liveGrowing(front))
            m_layoutEndHold.removeIf([front](const LayoutEndHold &held) { return held.window == front; });
    }
    if (growing) m_layoutEndGrew = true;
    const qint64 since = m_layoutEndSince.elapsed();
    if ((m_layoutEndGrew && !growing) || (!m_layoutEndGrew && since > Ungrown) || since > Longest) {
        qInfo() << "Kadunce" << Revision << "let go of the" << m_layoutEndHold.size()
                << "panes the layout left after" << since << "ms," << (m_layoutEndGrew ? "grown over" : "not grown over");
        m_layoutEndHold.clear();
    }
    KWin::effects->addRepaintFull();
}

std::optional<bool> Effect::paintLayoutEndHold(const KWin::RenderTarget &renderTarget, const KWin::RenderViewport &viewport,
    KWin::EffectWindow *window, int mask, const KWin::Region &deviceRegion, KWin::WindowPaintData &data)
{
    // §11, Every display: a pane of a layout Meta+B ended stands where it
    // stood, at the size it was drawn, until the card in use has grown over
    // it; what its app draws at a new size meanwhile is cut to that place.
    const auto stood = layoutEndRect(window);
    if (!stood) return std::nullopt;
    const QRectF frame(window->frameGeometry());
    data.setXScale(1.0);
    data.setYScale(1.0);
    data.setXTranslation(stood->x() - frame.x());
    data.setYTranslation(stood->y() - frame.y());
    const auto clip = deviceRegion & KWin::Region(viewport.mapToDeviceCoordinatesAligned(KWin::RectF(*stood)));
    // As it was drawn in the layout, once that picture is kept.
    for (const auto &held : std::as_const(m_layoutEndHold))
        if (held.window == window && held.picture->taken())
            return held.picture->drawAt(viewport, renderTarget, window, clip, data, held.pictureOffset);
    return painted([&] { return KWin::effects->paintWindow(renderTarget, viewport, window,
        mask | PAINT_WINDOW_TRANSFORMED, clip, data); });
}

} // namespace Kadunce
