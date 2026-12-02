/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <utility>
#include "NativeCarryHandoff.h"
#include "NativeMoveObserver.h"
#include "CarryInputRoute.h"
#include <input_event.h>
#include <pointer_input.h>
#include <wayland/seat.h>
#include <wayland_server.h>
#include <workspace.h>
#include <QDebug>

namespace Kadunce {
// Effect-owned input adapter. Passive until a correlated native move is adopted.
// Lock screen/VT remain ahead of this filter. Other devices and unowned input pass.
class NativeCarryRuntime final : public QObject, public KWin::InputEventFilter {
public:
    // Installed before this filter's callbacks can cancel a native move.
    StaleTouchRelease staleTouchRelease;
    NativeMoveObserver observer;
    NativeCarryHandoff handoff;
    CarryInputRoute route;
    std::function<void(KWin::Window *)> adopted;
    std::function<void(QPointF)> moved;
    std::function<void()> ended;
    // Presentation can retire without taking ownership of a new input stream.
    std::function<void()> interrupted;
    // Bounded diagnostics belong to the host; never log individual motion events.
    std::function<void(KWin::Window *, const char *)> observed;
    std::function<bool(const PreparedCarrySource &, QPointF)> entryRequested;
    std::function<void(KWin::Window *)> deferred;
    std::function<void(KWin::Window *, QPointF)> nativeReleased;
    // A carry this filter owns was let go; committed says whether its drop landed.
    std::function<void(bool)> released;
    // The hand lifted, whether or not a drop was waiting: a release, never a cancel.
    std::function<void()> letGo;
    // A wheel turned while a carry is held, in notches away from the person;
    // true takes the turn.
    std::function<bool(int)> wheeled;
    // Whether a wheel turned during an ordinary move, not yet carried, takes
    // it into a carry where it is.
    std::function<bool(const PreparedCarrySource &, QPointF)> wheelEntryRequested;
    // Whether a touch is still down, as seen ahead of this filter.
    std::function<bool(qint64)> touchStillDown;
    NativeCarryRuntime() : InputEventFilter(KWin::InputFilterOrder::ScreenEdge) {
        KWin::input()->installInputEventFilter(this);
        observer.identified = [this](KWin::Window *w, auto ticket, QPointF pos, auto proof) {
            if (observed) observed(w, proof == NativeMoveObserver::Proof::ApplicationRequest
                ? (ticket.owner().kind == CarryDevice::Touch ? "proof-app-touch" : "proof-app-pointer")
                : proof == NativeMoveObserver::Proof::OpenedUnderContact ? "proof-opened-under-contact"
                : proof == NativeMoveObserver::Proof::XwaylandRequest
                    ? (ticket.owner().kind == CarryDevice::Touch ? "proof-xwayland-touch" : "proof-xwayland-pointer")
                    : (ticket.owner().kind == CarryDevice::Touch ? "proof-decoration-touch" : "proof-decoration-pointer"));
            if (route.busy()) return;
            if (handoff.deferOrdinary(w)) {
                m_deferred = Deferred{w, ticket, pos};
                if (observed) observed(w, "awaiting-entry");
                if (deferred) deferred(w);
                return;
            }
            adopt(w, ticket, pos);
        };
        observer.streamRemoved = [this](CarryDevice kind, quint64 device) {
            clearDeferred();
            dispatch(route.streamGone(kind, device), route.owner());
        };
    }
    void clearDeferred() {
        if (m_deferred) { m_deferred.reset(); handoff.cancel(); }
    }
    bool deferredFor(const KWin::Window *w) const { return m_deferred && m_deferred->window == w; }
    void adopt(KWin::Window *w, NativeMoveObserver::Candidate ticket, QPointF pos, QPointF pendingMotion = {}) {
            const auto result = handoff.identify(w, ticket.owner(), pos,
                [this, ticket] { return bool(observer.contacts().resolve(ticket)); }, pendingMotion);
            if (result == NativeMoveTakeover::Result::Rejected) {
                if (observed) observed(w, "adoption-rejected");
                if (observed && handoff.rejection()) observed(w, handoff.rejection());
                return;
            }
            if (!observer.contacts().resolve(ticket)) { cancel(); return; }
            route.acquire(ticket.owner(), result == NativeMoveTakeover::Result::Carrying);
            if (ticket.owner().kind == CarryDevice::Touch)
                KWin::waylandServer()->seat()->notifyTouchCancel();
            if (result == NativeMoveTakeover::Result::Carrying && adopted) adopted(w);
            else cancel();
    }
    // A move Kadunce began itself under the one button held, for a window
    // its application asked to have carried: taken as a carry at once, where
    // a title bar's drag of an ordinary window waits for an edge.
    bool adoptUnderHeldButton(KWin::Window *w) {
        const auto ticket = observer.contacts().soleCandidate();
        if (!ticket || ticket->owner().kind != CarryDevice::Pointer || route.busy() || m_deferred
            || !w || !w->isInteractiveMove() || KWin::workspace()->moveResizeWindow() != w) return false;
        const auto contact = observer.contacts().resolve(*ticket);
        if (!contact) return false;
        if (observed) observed(w, "proof-held-button");
        adopt(w, *ticket, contact->position);
        return route.active();
    }
    // A drag an application began with the button a carry holds ends with
    // that button. The carry takes the button's release, so the seat would
    // keep the drag and give it every later press and motion: it is ended
    // here instead, as Escape ends one.
    static bool endSeatDrag(const char *why) {
        auto *seat = KWin::waylandServer() ? KWin::waylandServer()->seat() : nullptr;
        if (!seat || !seat->isDragPointer()) return false;
        qInfo() << "Kadunce ends the drag the seat still held:" << why;
        seat->cancelDrag();
        return true;
    }
    void cancel() {
        m_deferred.reset();
        if (interrupted) interrupted();
        route.cancel(); handoff.cancel(); handoff.takeOutcome();
        if (ended) ended();
    }
    bool dispatch(CarryInputRoute::Action action, CarryOwner owner, QPointF pos = {}) {
        using A = CarryInputRoute::Action;
        if (action == A::Move) {
            if (handoff.carry().move(owner, pos)) { if (moved) moved(pos); }
            else { if (observed) observed(nullptr, "move-refused"); cancel(); }
        } else if (action == A::Release) {
            const auto result = handoff.releaseDrop(owner);
            if (observed) observed(nullptr, result && result->committed ? "drop-committed" : "drop-not-committed");
            if (observed && result && !result->committed && result->refusal) observed(nullptr, result->refusal);
            if (released && result) released(result->committed);
            if (letGo) letGo();
            if (ended) ended();
        } else if (action == A::Cancel) cancel();
        return action != A::Pass;
    }
    bool pointerButton(KWin::PointerButtonEvent *e) override {
        if (m_deferred && e->state == KWin::PointerButtonState::Released
            && m_deferred->ticket.owner() == CarryOwner{CarryDevice::Pointer, observer.deviceToken(e->device), e->nativeButton}
            && nativeReleased) nativeReleased(m_deferred->window, e->position);
        clearDeferred(); // Extra press or final native release ends the reservation.
        if (e->state == KWin::PointerButtonState::Pressed && interrupted) interrupted();
        const CarryOwner owner{CarryDevice::Pointer, observer.deviceToken(e->device), e->nativeButton};
        const bool taken = dispatch(e->state == KWin::PointerButtonState::Pressed ? route.down(owner) : route.up(owner), owner, e->position);
        if (taken && e->state == KWin::PointerButtonState::Released) endSeatDrag("a carry took its button's release");
        return taken;
    }
    bool pointerMotion(KWin::PointerMotionEvent *e) override {
        // A carry holds a pointer only while a button is down. With none
        // down its release went unseen, and the pointer is let go rather
        // than kept from everything else.
        if (route.busy() && route.owner().kind == CarryDevice::Pointer
            && KWin::input()->pointer() && !KWin::input()->pointer()->areButtonsPressed()) {
            qInfo() << "Kadunce lets go of a pointer whose button came up where the carry never saw it";
            const auto owner = route.owner();
            dispatch(route.streamGone(CarryDevice::Pointer, owner.device), owner);
            endSeatDrag("no button holds it");
            return false;
        }
        if (m_deferred && m_deferred->ticket.owner().kind == CarryDevice::Pointer
            && m_deferred->ticket.owner().device == observer.deviceToken(e->device)
            && tryEntry(e->position)) return dispatch(route.motion(route.owner()), route.owner(), e->position);
        auto owner = route.owner(); owner.kind = CarryDevice::Pointer; owner.device = observer.deviceToken(e->device);
        return dispatch(route.motion(owner), owner, e->position);
    }
    bool pointerAxis(KWin::PointerAxisEvent *e) override {
        if (!wheeled || e->orientation != Qt::Vertical) return false;
        // CARD-LIFECYCLE.md §11, Connected: a window held anywhere on a
        // monitor takes the wheel as the top edge does.
        if (!route.active() && m_deferred && m_deferred->ticket.owner().kind == CarryDevice::Pointer
            && wheelEntryRequested)
            (void)tryEntry(m_deferred->lastPosition, wheelEntryRequested);
        if (!route.active()) return false;
        // A wheel turned away from the person scrolls up, which KWin gives
        // as less than nothing.
        m_wheel -= e->deltaV120 != 0 ? e->deltaV120 / 120.0 : e->delta / 15.0;
        const int notches = int(m_wheel);
        m_wheel -= notches;
        return notches == 0 ? wheeled(0) : wheeled(notches);
    }
    bool touchDown(KWin::TouchDownEvent *e) override {
        clearDeferred();
        if (interrupted) interrupted();
        const auto forgot = route.forgetLiftedTouches(e->id,
            [this](qint64 id) { return !touchStillDown || touchStillDown(id); });
        if (forgot != CarryInputRoute::Action::Pass) {
            qInfo() << "Kadunce forgets a carried contact that lifted where the carry never saw it";
            if (forgot == CarryInputRoute::Action::Cancel) cancel();
        }
        const CarryOwner owner{CarryDevice::Touch, 1, e->id}; return dispatch(route.down(owner), owner, e->pos);
    }
    bool touchMotion(KWin::TouchMotionEvent *e) override {
        if (m_deferred && m_deferred->ticket.owner() == CarryOwner{CarryDevice::Touch, 1, e->id}
            && tryEntry(e->pos)) return dispatch(route.motion(route.owner()), route.owner(), e->pos);
        const CarryOwner owner{CarryDevice::Touch, 1, e->id}; return dispatch(route.motion(owner), owner, e->pos);
    }
    bool touchUp(KWin::TouchUpEvent *e) override {
        if (e->id == StaleTouchRelease::Id) return false;
        if (m_deferred && m_deferred->ticket.owner() == CarryOwner{CarryDevice::Touch, 1, e->id}
            && nativeReleased) nativeReleased(m_deferred->window, m_deferred->lastPosition);
        clearDeferred();
        const CarryOwner owner{CarryDevice::Touch, 1, e->id}; return dispatch(route.up(owner), owner);
    }
    bool touchCancel() override {
        clearDeferred();
        observer.cancelTouch();
        dispatch(route.streamGone(CarryDevice::Touch, 1), route.owner());
        return false;
    }
    // INPUT.md: Escape while dragging a window cancels the drag and the window
    // stays as it was, a carry Kadunce has taken included. The contact still
    // down is held until it lifts, so letting go places nothing, and the key's
    // release goes where its press went.
    bool keyboardKey(KWin::KeyboardKeyEvent *e) override {
        clearDeferred();
        constexpr auto held = Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier;
        if (e->key != Qt::Key_Escape) return false;
        if (e->state == KWin::KeyboardKeyState::Released) return std::exchange(m_escapeTaken, false);
        if (!route.active() || (e->modifiers & held)) return false;
        m_escapeTaken = true;
        dispatch(route.cancel(), route.owner());
        return true;
    }
private:
    struct Deferred { QPointer<KWin::Window> window; NativeMoveObserver::Candidate ticket; QPointF lastPosition; };
    std::optional<Deferred> m_deferred;
    bool m_escapeTaken = false;
    double m_wheel = 0.0;
    bool tryEntry(QPointF position) { return tryEntry(position, entryRequested); }
    bool tryEntry(QPointF position, const std::function<bool(const PreparedCarrySource &, QPointF)> &requested) {
        if (!m_deferred) return false;
        const auto waiting = *m_deferred;
        const auto *source = handoff.pendingSource();
        if (!waiting.window || !waiting.window->isInteractiveMove()
            || !observer.contacts().resolve(waiting.ticket) || !source) {
            clearDeferred(); return false;
        }
        if (!requested || !requested(*source, position)) {
            m_deferred->lastPosition = position;
            return false;
        }
        m_deferred.reset();
        // This filter runs before native movement consumes the current event.
        // Project its delta once; never write native geometry to catch up.
        adopt(waiting.window, waiting.ticket, position, position - waiting.lastPosition);
        if (!route.busy()) handoff.flushPending();
        return route.busy();
    }
};
}
