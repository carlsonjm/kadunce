/*
    SPDX-FileCopyrightText: 2026 Jared Carlson
    SPDX-License-Identifier: GPL-2.0-or-later
*/

// Moving a placed window and the dividers between panes.
#include "DesktopStageInternal.h"

#include "BentoCrossings.h"

namespace Kadunce
{

namespace
{
// Half the middle grab's round plate, which is also its reach.
constexpr double MiddleGrabRadius = 18.0;
// How near, in pixels, a line between rows clicks level with another column's.
constexpr double RowSnapReach = 16.0;

// A surface laid over one pane at its size, as Gooseberry's notes are over
// the window they belong to, covers that pane and nothing beside it, so no
// divider of the layout is hidden behind it.
bool liesOverPane(const KWin::EffectWindow *window, const QList<QPointer<KWin::EffectWindow>> &panes)
{
    const QRectF frame(window->frameGeometry());
    return std::any_of(panes.cbegin(), panes.cend(), [&frame](const auto &pane) {
        if (!pane || pane->isDeleted()) return false;
        const QRectF place(pane->frameGeometry());
        return std::abs(frame.x() - place.x()) <= 1.5 && std::abs(frame.y() - place.y()) <= 1.5
            && std::abs(frame.width() - place.width()) <= 1.5
            && std::abs(frame.height() - place.height()) <= 1.5;
    });
}
}

void DesktopStageController::handleWindowMoveResizeStarted(KWin::EffectWindow *window)
{
    m_applicationGuard.invalidate();
    if (!window || m_interactionWindow) {
        return;
    }
    for (auto it = m_sessions.begin(); it != m_sessions.end(); ++it) {
        Session &session = it.value();
        if (!session.applying && session.windows.contains(window)) {
            m_interactionWindow = window;
            m_interactionStart = window->frameGeometry();
            m_interactionOutput = it.key();
            m_pendingDropOutput.clear();
            m_interactionResize = window->isUserResize();
            m_settleTimer.stop();
            qInfo() << "Kadunce" << Revision
                    << "began Bento interaction" << logNameOf(window)
                    << (m_interactionResize ? "rail" : "carry");
            // KWin resizes a pane by its own edge only where Kadunce drew no
            // divider to take the press, so say which pane kept it from one.
            if (m_interactionResize && session.zones.isEmpty()) {
                if (auto *output = outputForKey(session.outputName)) {
                    const auto pixels = sessionPixels(session, stageArea(output));
                    for (int index = 0; index < session.windows.size() && index < int(pixels.size()); ++index) {
                        const auto &pane = session.windows.at(index);
                        const auto &place = pixels.at(std::size_t(index));
                        if (pane && !pane->isDeleted()
                            && (pane->screen() != output || pane->isMinimized()
                                || !withinPixel(pane->frameGeometry(), place)))
                            qInfo() << "Kadunce" << Revision << "drew no divider on" << session.outputName
                                    << "as" << logNameOf(pane) << "stands at" << pane->frameGeometry()
                                    << "outside its place" << QRectF(place.x, place.y, place.width, place.height);
                    }
                }
            }
            return;
        }
    }
}

void DesktopStageController::handleWindowMoveResizeStepped(KWin::EffectWindow *window,
                                           const KWin::RectF &)
{
    if (!window || !window->window()
        || m_interactionWindow != window
        || m_interactionResize) {
        return;
    }
    KWin::LogicalOutput *destination = KWin::effects->screenAt(
        KWin::effects->cursorPos().toPoint());
    if (!destination) {
        return;
    }
    const QString destinationKey = outputKey(destination);
    if (destinationKey == m_interactionOutput) {
        m_pendingDropOutput.clear();
        return;
    }
    if (m_pendingDropOutput != destinationKey) {
        m_pendingDropOutput = destinationKey;
        qInfo() << "Kadunce" << Revision
                << "armed Bento drop across output seam"
                << m_interactionOutput << "to" << destinationKey;
    }
}

void DesktopStageController::handleWindowMoveResizeFinished(KWin::EffectWindow *window)
{
    if (!window || m_interactionWindow != window) {
        return;
    }
    const QString sourceKey = m_interactionOutput;
    const KWin::RectF start = m_interactionStart;
    const bool resized = m_interactionResize;
    m_interactionWindow = nullptr;
    m_interactionStart = {};
    m_interactionOutput.clear();
    m_pendingDropOutput.clear();
    m_interactionResize = false;

    auto source = m_sessions.find(sourceKey);
    if (source == m_sessions.end()) {
        (void)settleAfterInteraction(sourceKey);
        return;
    }
    // KWin has finalized (or canceled) the move before this signal. A cursor
    // left across the seam must not turn Escape into an accepted transfer.
    KWin::LogicalOutput *destination = window->screen();
    const bool changedOutput = destination
        && outputKey(destination) != sourceKey;
    if (changedOutput && !resized) {
        if (!handoffWindowToOutput(window, destination, window->frameGeometry())) {
            // A native titlebar drag already moved the client. Rejected managed
            // transfer retains the source session; replay its unchanged layout.
            source = m_sessions.find(sourceKey);
            if (source != m_sessions.end() && applySession(source.value(), false)) scheduleSettle();
        }
        (void)settleAfterInteraction(sourceKey);
        return;
    }

    source = m_sessions.find(sourceKey);
    if (source == m_sessions.end()) {
        (void)settleAfterInteraction(sourceKey);
        return;
    }
    if (!source->zones.isEmpty()) {
        // A pane resized in its zone moved the zone's edges, which KWin owns;
        // one moved into another zone takes that zone.
        syncZonesFromKde(source.value());
    } else if (resized) {
        const std::vector<BentoRect> before = source->rects;
        if (!resizeAloneByEdge(source.value(), window))
            adjustRail(source.value(), window, start, window->frameGeometry());
        teachResizedPanes(source.value(), before);
    }
    if (settleAfterInteraction(sourceKey)) return;
    source = m_sessions.find(sourceKey);
    if (source != m_sessions.end() && applySession(source.value(), false)) scheduleSettle();
}

// §11, Connected: a card alone has no pane across the room open beside it, so
// its own edges and corners set its place, width and height, as a window's do.
// KWin's interactive resize, Meta+right-drag included, ends here.
bool DesktopStageController::resizeAloneByEdge(Session &session, KWin::EffectWindow *window)
{
    KWin::LogicalOutput *output = outputForKey(session.outputName);
    if (!window || !output || session.windows.size() != 1 || session.windows.first() != window) return false;
    const QRectF area(stageArea(output));
    const QRectF frame(window->frameGeometry());
    if (area.width() <= 0 || area.height() <= 0) return false;
    if (!setAloneRect(session, window, {(frame.x() - area.x()) / area.width(), (frame.y() - area.y()) / area.height(),
                                        frame.width() / area.width(), frame.height() / area.height()})) return false;
    const BentoRect &place = *session.aloneRect;
    qInfo() << "Kadunce" << Revision << "gives" << logNameOf(window) << "the place" << place.x << place.y
            << place.width << place.height << "on" << session.outputName << "by its edge, standing alone";
    return true;
}

// The card alone at `width` pixels wide, its divider at one edge and the
// other edge kept, as its divider asks.
bool DesktopStageController::resizeAlone(Session &session, KWin::EffectWindow *window, double width,
                                         bool dividerOnLeft)
{
    KWin::LogicalOutput *output = outputForKey(session.outputName);
    if (!output || session.windows.size() != 1 || session.windows.first() != window || session.rects.size() != 1)
        return false;
    const double span = stageArea(output).width();
    if (span <= 0) return false;
    return setAloneRect(session, window, loneRectFromEdge(session.rects[0], width / span, dividerOnLeft));
}

// The one door. The place is kept to the window's minimum and the display;
// its column keeps the width too, so a card joining it later finds it as wide
// as it stood.
bool DesktopStageController::setAloneRect(Session &session, KWin::EffectWindow *window, BentoRect wanted) const
{
    KWin::LogicalOutput *output = outputForKey(session.outputName);
    if (!output || !window || !window->window() || session.windows.size() != 1
        || session.windows.first() != window || !session.placed || !session.zones.isEmpty()) return false;
    const KWin::Rect area = stageArea(output);
    if (area.width() <= 0 || area.height() <= 0) return false;
    const QSizeF least = window->window()->minSize();
    const BentoRect place = loneRectClamped(wanted, least.width() / area.width(), least.height() / area.height());
    if (session.rects.size() == 1 && loneRectSame(session.rects[0], place)) return false;
    const double span = area.width();
    (void)bentoColumnsResize(*session.placed, QPointer<KWin::EffectWindow>(window), place.width,
        [span](const QPointer<KWin::EffectWindow> &held) {
            return held && held->window() ? held->window()->minSize().width() / span : 0.0;
        });
    session.side.reset();
    session.sideWindow.clear();
    session.aloneWindow = window;
    session.aloneRect = place;
    session.rects = {place};
    return true;
}

std::optional<BentoRect> DesktopStageController::aloneRectOf(KWin::EffectWindow *window) const
{
    for (const auto &session : m_sessions)
        if (window && session.windows.size() == 1 && session.windows.first() == window && session.placed
            && session.zones.isEmpty() && session.rects.size() == 1) return session.rects[0];
    return std::nullopt;
}

bool DesktopStageController::placeAloneAt(KWin::EffectWindow *window, BentoRect wanted, const char *how)
{
    for (auto it = m_sessions.begin(); it != m_sessions.end(); ++it) {
        if (!window || it->windows.size() != 1 || it->windows.first() != window) continue;
        Session plan = it.value();
        if (!setAloneRect(plan, window, wanted)) return false;
        it.value() = plan;
        const BentoRect &place = *it->aloneRect;
        qInfo() << "Kadunce" << Revision << "gives" << logNameOf(window) << "the place" << place.x << place.y
                << place.width << place.height << "on" << it->outputName << how << ", standing alone";
        if (applySession(it.value(), false)) scheduleSettle();
        return true;
    }
    return false;
}

QList<DesktopStageController::GrabRail> DesktopStageController::grabRails() const
{
    QList<GrabRail> rails;
    if (m_restoring || m_interactionWindow) return rails;
    for (const auto &session : m_sessions) {
        auto *output = outputForKey(session.outputName);
        // KWin owns the edges between panes in its zones. A pane short of its
        // place still shares the divider at its place's edge.
        if (!output || session.applying || !session.zones.isEmpty()
            || !sessionGeometryMatches(session, true)) continue;
        const QRectF area(stageArea(output));
        for (int i = 0; i < int(session.rects.size()); ++i) {
            const auto &a = session.rects[i];
            for (int j = 0; j < int(session.rects.size()); ++j) {
                if (i == j) continue;
                const auto &b = session.rects[j];
                for (bool vertical : {true, false}) {
                    const double boundary = vertical ? a.x+a.width : a.y+a.height;
                    const double opposite = vertical ? b.x : b.y;
                    const double first = std::max(vertical ? a.y : a.x, vertical ? b.y : b.x);
                    const double last = std::min(vertical ? a.y+a.height : a.x+a.width,
                        vertical ? b.y+b.height : b.x+b.width);
                    if (std::abs(boundary-opposite) > .002 || last <= first) continue;
                    const QPointF center(area.x() + (vertical ? boundary : (first+last)/2)*area.width(),
                        area.y() + (vertical ? (first+last)/2 : boundary)*area.height());
                    bool covered = false;
                    const auto stacking = KWin::effects->stackingOrder();
                    for (auto it = stacking.crbegin(); it != stacking.crend(); ++it) {
                        auto *w = *it;
                        if (w == session.windows[i] || w == session.windows[j]) break;
                        if (w->isVisible() && !w->isDesktop() && !session.windows.contains(w)
                            && !liesOverPane(w, session.windows)
                            && QRectF(w->frameGeometry()).intersects(QRectF(center.x()-16,center.y()-16,32,32))) {
                            covered = true; break;
                        }
                    }
                    if (covered) continue; // Do not paint/grab through Plasma popups or free windows.
                    rails.append({session.outputName, i, vertical,
                        QRectF(center.x()-(vertical ? 2 : 21), center.y()-(vertical ? 21 : 2),
                            vertical ? 4 : 42, vertical ? 42 : 4),
                        (vertical
                            ? QRectF(center.x()-16,area.y()+first*area.height(),32,(last-first)*area.height())
                            : QRectF(area.x()+first*area.width(),center.y()-16,(last-first)*area.width(),32))
                            .intersected(area)});
                }
            }
        }
        // §11, Connected: a card alone at its side takes a divider at the
        // edge of the room open beside it, its width held there.
        if (session.windows.size() == 1 && session.placed && session.rects.size() == 1 && session.windows[0]) {
            const auto &a = session.rects[0];
            const bool left = a.x > .002;
            if (left || a.x + a.width < .998) {
                const double boundary = left ? a.x : a.x + a.width;
                const QPointF center(area.x() + boundary*area.width(), area.y() + (a.y + a.height/2)*area.height());
                rails.append({session.outputName, 0, true, QRectF(center.x()-2, center.y()-21, 4, 42),
                    QRectF(center.x()-16, area.y()+a.y*area.height(), 32, a.height*area.height()).intersected(area),
                    false, -1, false, true});
            }
        }
        // Where lines between rows and columns meet, the middle grab comes
        // first, so its press is taken before either line's reach around it.
        // A single line held leaves the meeting, so the grab waits until it is
        // let go.
        int first = 0;
        if (!m_railDrag || m_railDrag->rail.both) for (const auto &crossing : bentoCrossings(session.rects)) {
            const QPointF center(area.x() + crossing.x*area.width(), area.y() + crossing.y*area.height());
            const QRectF plate(center.x()-MiddleGrabRadius, center.y()-MiddleGrabRadius,
                2*MiddleGrabRadius, 2*MiddleGrabRadius);
            bool covered = false;
            const auto stacking = KWin::effects->stackingOrder();
            for (auto it = stacking.crbegin(); it != stacking.crend(); ++it) {
                auto *w = *it;
                if (session.windows.contains(w)) break;
                if (w->isVisible() && !w->isDesktop() && !liesOverPane(w, session.windows)
                    && QRectF(w->frameGeometry()).intersects(plate)) { covered = true; break; }
            }
            if (covered) continue;
            rails.insert(first++, GrabRail{session.outputName, crossing.left, true, plate, plate.intersected(area),
                true, crossing.above, crossing.full});
        }
    }
    if (railValid()) for (auto &rail : rails) {
        const auto &drag = *m_railDrag;
        // Held by the middle grab, every pill rides with its lines.
        if (drag.rail.both && rail.output == drag.rail.output && !rail.both
            && rail.index < int(drag.preview.rects.size()) && rail.index < int(drag.original.rects.size())) {
            const auto &was = drag.original.rects[rail.index];
            const auto &now = drag.preview.rects[rail.index];
            const QPointF shift = rail.vertical
                ? QPointF((now.x+now.width-was.x-was.width)*drag.area.width(),
                    (now.y+now.height/2-was.y-was.height/2)*drag.area.height())
                : QPointF((now.x+now.width/2-was.x-was.width/2)*drag.area.width(),
                    (now.y+now.height-was.y-was.height)*drag.area.height());
            rail.pill.translate(shift);
            continue;
        }
        if (rail.output != drag.rail.output || rail.index != drag.rail.index
            || rail.vertical != drag.rail.vertical || rail.both != drag.rail.both) continue;
        const auto &rect = drag.preview.rects[rail.index];
        const auto &row = drag.preview.rects[rail.both ? rail.rowIndex : rail.index];
        QPointF center = rail.pill.center();
        if (rail.vertical) center.setX(drag.area.x()+(rail.alone && rect.x > .002 ? rect.x : rect.x+rect.width)*drag.area.width());
        if (!rail.vertical || rail.both) center.setY(drag.area.y()+(row.y+row.height)*drag.area.height());
        if (!rail.both) rail.pill.setSize(rail.vertical ? QSizeF(4,48) : QSizeF(48,4));
        rail.pill.moveCenter(center);
    }
    return rails;
}

QString DesktopStageController::dividersWithheld(KWin::LogicalOutput *output) const
{
    const Session *session = output ? sessionForOutput(output) : nullptr;
    if (!session) return QStringLiteral("no layout");
    if (m_restoring) return QStringLiteral("windows are being given back");
    if (m_interactionWindow)
        return QStringLiteral("%1 is being moved or resized").arg(logNameOf(m_interactionWindow));
    if (session->applying) return QStringLiteral("the layout is being placed");
    if (!session->zones.isEmpty()) return QStringLiteral("KWin's zones own the edges");
    if (sessionGeometryMatches(*session, true)) return {};
    const auto pixels = sessionPixels(*session, stageArea(output));
    for (int index = 0; index < session->windows.size() && index < int(pixels.size()); ++index) {
        const auto &pane = session->windows.at(index);
        const auto &place = pixels.at(std::size_t(index));
        if (!pane || pane->isDeleted()) return QStringLiteral("a pane closed");
        if (pane->screen() != output || pane->isMinimized()
            || !withinPixel(pane->frameGeometry(), place)) {
            const QRectF frame(pane->frameGeometry());
            return QStringLiteral("%1 stands at %2,%3 %4x%5, outside its place %6,%7 %8x%9")
                .arg(logNameOf(pane)).arg(frame.x()).arg(frame.y()).arg(frame.width()).arg(frame.height())
                .arg(place.x).arg(place.y).arg(place.width).arg(place.height);
        }
    }
    return QStringLiteral("its panes and places differ in number");
}

bool DesktopStageController::railValid() const
{
    if (!m_railDrag || m_restoring || m_interactionWindow
        || m_applicationGuard.generation() != m_railDrag->generation) return false;
    const auto it = m_sessions.constFind(m_railDrag->rail.output);
    auto *output = outputForKey(m_railDrag->rail.output);
    return it != m_sessions.cend() && output && stageArea(output) == m_railDrag->area
        && it->windows == m_railDrag->original.windows && sessionGeometryMatches(*it, true);
}

bool DesktopStageController::beginRail(QPointF position)
{
    if (m_railDrag) return false;
    for (const auto &rail : grabRails()) {
        // Claim the entire shared divider at down, before Plasma sees a hold.
        // The centered pill is feedback, not the extent of the input target.
        if (!rail.hitArea.contains(position)) continue;
        const auto session = m_sessions.value(rail.output);
        bool covered = false;
        const auto stacking = KWin::effects->stackingOrder();
        for (auto it = stacking.crbegin(); it != stacking.crend(); ++it) {
            auto *w = *it;
            if (w == session.windows[rail.index]) break;
            if (w->isVisible() && !w->isDesktop() && !session.windows.contains(w)
                && !liesOverPane(w, session.windows)
                && QRectF(w->frameGeometry()).contains(position)) { covered = true; break; }
        }
        if (covered) continue;
        m_railDrag = RailDrag{rail, session, session, m_applicationGuard.generation(),
            stageArea(outputForKey(rail.output)), position};
        m_railRevealed = false;
        return true;
    }
    return false;
}

void DesktopStageController::updateRail(QPointF position)
{
    if (!railValid()) { finishRail(false); return; }
    m_railRevealed = true;
    auto &drag = *m_railDrag;
    drag.preview = drag.original;
    const auto window = drag.original.windows[drag.rail.index];
    // From the pane's place, not its frame, which can stop short of it.
    const auto pixels = sessionPixels(drag.original, drag.area);
    if (drag.rail.index >= static_cast<int>(pixels.size())) { finishRail(false); return; }
    const auto &place = pixels.at(std::size_t(drag.rail.index));
    const KWin::RectF start(place.x, place.y, place.width, place.height);
    if (drag.rail.alone) {
        const double dx = position.x() - drag.contact.x();
        const bool left = drag.original.rects[0].x > .002;
        (void)resizeAlone(drag.preview, window, std::max(1.0, place.width + (left ? -dx : dx)), left);
        KWin::effects->addRepaintFull();
        return;
    }
    // The middle grab moves the line between columns, then the line between
    // rows, each from the pane's place, so one move does both.
    if (drag.rail.vertical || drag.rail.both) {
        QRectF finish(start);
        finish.setRight(finish.right()+position.x()-drag.contact.x());
        adjustRail(drag.preview, window, start, KWin::RectF(finish));
    }
    if (!drag.rail.vertical || drag.rail.both) {
        // The line between rows is the bottom of the row pane the middle
        // grab names, else of the pane above the line held.
        const int rowIndex = drag.rail.both ? drag.rail.rowIndex : drag.rail.index;
        if (rowIndex < 0 || rowIndex >= int(pixels.size())) { finishRail(false); return; }
        const auto rowWindow = drag.original.windows[rowIndex];
        const auto &rowPlace = pixels.at(std::size_t(rowIndex));
        const KWin::RectF rowStart(rowPlace.x, rowPlace.y, rowPlace.width, rowPlace.height);
        QRectF finish(rowStart);
        finish.setBottom(finish.bottom()+position.y()-drag.contact.y());
        const Session moved = drag.preview;
        const bool wholeRow = drag.rail.both && drag.rail.wholeRow;
        adjustRail(drag.preview, rowWindow, rowStart, KWin::RectF(finish), wholeRow);
        // In its own column, the line clicks level with a line between rows
        // in another column once within reach of it, so four panes meet
        // again; dragged further, it comes free.
        const auto &rect = drag.preview.rects[rowIndex];
        const double boundary = rect.y + rect.height;
        std::optional<double> level;
        if (!wholeRow) for (const auto &other : drag.preview.rects) {
            const double edge = other.y + other.height;
            const bool ownColumn = other.x < rect.x + rect.width - .002 && other.x + other.width > rect.x + .002;
            if (ownColumn || edge > .998 || std::abs(edge - boundary)*drag.area.height() > RowSnapReach
                || (level && std::abs(edge - boundary) >= std::abs(*level - boundary))) continue;
            level = edge;
        }
        if (level && std::abs(*level - boundary) > 1e-9) {
            Session snapped = moved;
            finish.setBottom(drag.area.y() + *level*drag.area.height());
            adjustRail(snapped, rowWindow, rowStart, KWin::RectF(finish), false);
            const auto &held = snapped.rects[rowIndex];
            if (std::abs(held.y + held.height - *level) < .002) drag.preview = std::move(snapped);
        }
    }
    KWin::effects->addRepaintFull();
}

QList<QRectF> DesktopStageController::railPreview(const QString &output) const
{
    QList<QRectF> boxes;
    if (!m_railRevealed || !railValid() || m_railDrag->rail.output != output) return boxes;
    const auto &a = m_railDrag->area;
    for (const auto &r : makePixelBentoLayout(m_railDrag->preview.rects, a.x(), a.y(), a.width(), a.height()))
        boxes.append(QRectF(r.x,r.y,r.width,r.height));
    return boxes;
}

QList<DesktopStageController::RailMark> DesktopStageController::railMarks(const QString &output) const
{
    QList<RailMark> plates, pills;
    for (const auto &rail : grabRails()) {
        if (rail.output != output) continue;
        if (!rail.both) { pills.append({rail.pill, 2.f, .85f}); continue; }
        // The middle grab: a small plus on a soft round plate.
        const QPointF center = rail.pill.center();
        plates.append({rail.pill, float(rail.pill.width()/2), .16f});
        pills.append({QRectF(center.x()-2, center.y()-10, 4, 20), 2.f, .92f});
        pills.append({QRectF(center.x()-10, center.y()-2, 20, 4), 2.f, .92f});
    }
    return plates + pills;
}

void DesktopStageController::finishRail(bool commit)
{
    if (!m_railDrag) return;
    const bool valid = commit && railValid();
    auto drag = std::move(*m_railDrag);
    m_railDrag.reset();
    m_railRevealed = false;
    if (valid) {
        m_applicationGuard.invalidate();
        Session &session = m_sessions[drag.rail.output];
        const std::vector<BentoRect> before = session.rects;
        if (drag.rail.alone) {
            session = std::move(drag.preview); // its columns and side too
            qInfo() << "Kadunce" << Revision << "gives the card alone on" << drag.rail.output << "a width of"
                    << QString::number(session.rects.empty() ? 0.0 : session.rects[0].width, 'f', 3) << "by its divider";
        }
        else {
            session.rects = std::move(drag.preview.rects);
            // The widths the person gave stay theirs: a card joining after
            // reads them as the columns' shares, not as even columns.
            session.givenRects = session.rects;
            if (session.placed)
                for (std::size_t c = 0; c < session.placed->columns.size(); ++c)
                    for (const auto &slot : session.placed->columns[c]) {
                        const int i = slot.open ? -1 : session.windows.indexOf(slot.window);
                        if (i < 0 || i >= int(session.rects.size())) continue;
                        bentoColumnsSetShare(*session.placed, c, session.rects[std::size_t(i)].width);
                        break;
                    }
        }
        teachResizedPanes(session, before);
    }
    if (!settleAfterInteraction(drag.rail.output) && valid) {
        auto session = m_sessions.find(drag.rail.output);
        if (session != m_sessions.end() && applySession(session.value(), false)) scheduleSettle();
    }
    KWin::effects->addRepaintFull();
}

std::optional<double> DesktopStageController::givenPaneShare(const QString &outputName, KWin::EffectWindow *window) const
{
    const auto found = m_sessions.constFind(outputName);
    if (found == m_sessions.cend() || found->givenRects.size() != found->rects.size()) return std::nullopt;
    for (std::size_t i = 0; i < found->rects.size(); ++i) {
        const BentoRect &a = found->rects[i], &b = found->givenRects[i];
        if (std::abs(a.x - b.x) > 1e-6 || std::abs(a.width - b.width) > 1e-6) return std::nullopt;
    }
    return paneShare(outputName, window);
}

std::optional<double> DesktopStageController::paneShare(const QString &outputName, KWin::EffectWindow *window) const
{
    const auto found = m_sessions.constFind(outputName);
    if (found == m_sessions.cend()) return std::nullopt;
    const int index = found->windows.indexOf(window);
    if (index < 0 || index >= int(found->rects.size())) return std::nullopt;
    return found->rects[std::size_t(index)].width;
}

bool DesktopStageController::setPaneShare(const QString &outputName, KWin::EffectWindow *window, double share)
{
    auto found = m_sessions.find(outputName);
    KWin::LogicalOutput *output = outputForKey(outputName);
    if (found == m_sessions.end() || m_railDrag || !output || !window || !window->window()) return false;
    Session &session = found.value();
    if (session.windows.size() != 2 || session.rects.size() != 2 || !session.zones.isEmpty()) return false;
    const int mine = session.windows.indexOf(window);
    KWin::EffectWindow *otherWindow = mine >= 0 ? session.windows.at(1 - mine).data() : nullptr;
    if (mine < 0 || !otherWindow || !otherWindow->window()) return false;
    BentoRect a = session.rects[std::size_t(mine)];
    BentoRect b = session.rects[std::size_t(1 - mine)];
    if (std::abs(a.height - 1.0) > .002 || std::abs(b.height - 1.0) > .002) return false;
    const double width = stageArea(output).width();
    if (width <= 0) return false;
    // Neither pane narrower than its window allows.
    const double least = window->window()->clientSizeToFrameSize(window->window()->minSize()).width() / width;
    const double most = 1.0 - otherWindow->window()->clientSizeToFrameSize(otherWindow->window()->minSize()).width() / width;
    if (least > most) return false;
    share = std::clamp(share, std::max(least, .1), std::min(most, .9));
    const bool left = a.x < b.x;
    a.width = share;
    b.width = 1.0 - share;
    a.x = left ? 0.0 : 1.0 - share;
    b.x = left ? share : 0.0;
    session.rects[std::size_t(mine)] = a;
    session.rects[std::size_t(1 - mine)] = b;
    session.givenRects = session.rects;
    if (session.placed && session.placed->columns.size() == 2) {
        bentoColumnsSetShare(*session.placed, left ? 0 : 1, share);
        bentoColumnsSetShare(*session.placed, left ? 1 : 0, 1.0 - share);
    }
    m_applicationGuard.invalidate();
    if (applySession(session, false)) scheduleSettle();
    return true;
}

void DesktopStageController::adjustRail(Session &session,
                             KWin::EffectWindow *window,
                             const KWin::RectF &start,
                             const KWin::RectF &finish,
                             bool wholeLine)
{
    const int resizedIndex = session.windows.indexOf(window);
    KWin::LogicalOutput *output = outputForKey(session.outputName);
    if (resizedIndex < 0 || resizedIndex >= static_cast<int>(session.rects.size())
        || !output) {
        return;
    }
    const std::array<double, 4> deltas{
        std::abs(finish.x() - start.x()),
        std::abs(finish.right() - start.right()),
        std::abs(finish.y() - start.y()),
        std::abs(finish.bottom() - start.bottom()),
    };
    const int edge = static_cast<int>(std::distance(
        deltas.cbegin(), std::max_element(deltas.cbegin(), deltas.cend())));
    if (deltas.at(edge) < 1.0) {
        return;
    }
    const bool vertical = edge < 2;
    const BentoRect base = session.rects.at(resizedIndex);
    const double oldBoundary = edge == 0 ? base.x
        : edge == 1 ? base.x + base.width
        : edge == 2 ? base.y : base.y + base.height;
    if (oldBoundary < 0.001 || oldBoundary > 0.999) {
        return;
    }
    const double segmentStart = vertical ? base.y : base.x;
    const double segmentEnd = vertical
        ? base.y + base.height : base.x + base.width;
    const KWin::Rect area = stageArea(output);
    double boundary = vertical
        ? ((edge == 0 ? finish.x() : finish.right()) - area.x())
            / area.width()
        : ((edge == 2 ? finish.y() : finish.bottom()) - area.y())
            / area.height();

    constexpr double Epsilon = 0.002;
    std::vector<BentoRect> next = session.rects;
    double connectedStart = segmentStart;
    double connectedEnd = segmentEnd;
    // A line between rows held alone moves in its own column only.
    const bool ownColumn = !vertical && !wholeLine;
    bool expanded = !ownColumn;
    while (expanded) {
        expanded = false;
        for (const BentoRect &rect : next) {
            const double crossStart = vertical ? rect.y : rect.x;
            const double crossEnd = vertical
                ? rect.y + rect.height : rect.x + rect.width;
            const double startEdge = vertical ? rect.x : rect.y;
            const double endEdge = vertical
                ? rect.x + rect.width : rect.y + rect.height;
            const bool attached = std::abs(endEdge - oldBoundary) < Epsilon
                || std::abs(startEdge - oldBoundary) < Epsilon;
            const bool connected = crossEnd >= connectedStart - Epsilon
                && crossStart <= connectedEnd + Epsilon;
            if (!attached || !connected) {
                continue;
            }
            const double newStart = std::min(connectedStart, crossStart);
            const double newEnd = std::max(connectedEnd, crossEnd);
            if (newStart < connectedStart - Epsilon
                || newEnd > connectedEnd + Epsilon) {
                connectedStart = newStart;
                connectedEnd = newEnd;
                expanded = true;
            }
        }
    }
    std::vector<int> before;
    std::vector<int> after;
    for (int index = 0; index < static_cast<int>(next.size()); ++index) {
        const BentoRect &rect = next.at(index);
        const double crossStart = vertical ? rect.y : rect.x;
        const double crossEnd = vertical
            ? rect.y + rect.height : rect.x + rect.width;
        if (crossEnd < connectedStart - Epsilon
            || crossStart > connectedEnd + Epsilon) {
            continue;
        }
        if (ownColumn && (crossEnd <= connectedStart + Epsilon || crossStart >= connectedEnd - Epsilon)) {
            continue;
        }
        const double startEdge = vertical ? rect.x : rect.y;
        const double endEdge = vertical
            ? rect.x + rect.width : rect.y + rect.height;
        if (std::abs(endEdge - oldBoundary) < Epsilon) {
            before.push_back(index);
        }
        if (std::abs(startEdge - oldBoundary) < Epsilon) {
            after.push_back(index);
        }
    }
    if (before.empty() || after.empty()) {
        return;
    }
    const double fallbackMinimum = vertical
        ? std::max(0.09, 180.0 / area.width())
        : std::max(0.11, 130.0 / area.height());
    double lower = 0.0;
    double upper = 1.0;
    for (const int index : before) {
        const BentoRect &rect = next.at(index);
        // An application states its least size without KWin's title bar and
        // edges; its pane holds those too.
        const auto *client = session.windows.at(index)->window();
        const QSizeF minimum = client->clientSizeToFrameSize(client->minSize());
        const double advertised = vertical
            ? (minimum.width() + bentoPaneGap()) / area.width()
            : (minimum.height() + bentoPaneGap()) / area.height();
        lower = std::max(lower, (vertical ? rect.x : rect.y)
                         + std::max(fallbackMinimum, advertised));
    }
    for (const int index : after) {
        const BentoRect &rect = next.at(index);
        const auto *client = session.windows.at(index)->window();
        const QSizeF minimum = client->clientSizeToFrameSize(client->minSize());
        const double advertised = vertical
            ? (minimum.width() + bentoPaneGap()) / area.width()
            : (minimum.height() + bentoPaneGap()) / area.height();
        upper = std::min(upper,
                         (vertical ? rect.x + rect.width
                                   : rect.y + rect.height)
                         - std::max(fallbackMinimum, advertised));
    }
    if (lower > upper) {
        return;
    }
    boundary = std::clamp(boundary, lower, upper);
    for (const int index : before) {
        BentoRect &rect = next.at(index);
        if (vertical) {
            rect.width = boundary - rect.x;
        } else {
            rect.height = boundary - rect.y;
        }
    }
    for (const int index : after) {
        BentoRect &rect = next.at(index);
        if (vertical) {
            const double end = rect.x + rect.width;
            rect.x = boundary;
            rect.width = end - boundary;
        } else {
            const double end = rect.y + rect.height;
            rect.y = boundary;
            rect.height = end - boundary;
        }
    }
    session.rects = std::move(next);
}

void DesktopStageController::teachResizedPanes(const Session &session, const std::vector<BentoRect> &before)
{
    KWin::LogicalOutput *output = outputForKey(session.outputName);
    if (!output || before.size() != session.rects.size()) return;
    for (int i = 0; i < session.windows.size() && i < int(session.rects.size()); ++i) {
        const double width = session.rects[i].width;
        if (std::abs(width - before[i].width) > .005 && width < .999 && session.windows.at(i))
            m_host->teachNaturalWidthForDesktopStage(session.windows.at(i).data(), output, width);
    }
}

} // namespace Kadunce
