/*
    SPDX-FileCopyrightText: 2026 Jared Carlson
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "WorkspaceInputRouter.h"

#include "SpreadLayout.h"
#include "StaleTouchRelease.h"

#include <input_event.h>
#include <touch_input.h>
#include <window.h>
#include <QDebug>

#include <algorithm>
#include <cmath>
#include <utility>

namespace Kadunce
{

namespace
{
constexpr double SystemEdgeWidth = 36.0;
// Spread's swipe starts at the bezel. Measured on the tablet on 22 September,
// every bezel swipe first registered on the output's last row; the strip stays
// clear of most of the dock, whose touches are its own.
constexpr double BottomBezelWidth = 20.0;
// A sample older than this when the finger lifts means it had stopped, so the
// release is no flick.
constexpr std::chrono::milliseconds BezelStillAfter{80};
// Table's pull starts at the top bezel, as Spread's swipe starts at the bottom
// one, and claims the contact once it has pulled down this far.
constexpr double TopBezelWidth = 20.0;
constexpr double TablePull = 20.0;
// Edge swipes: the side bands are as narrow as the top's, and a swipe in
// sends its key once it has come this far across.
constexpr double SideEdgeWidth = 20.0;
constexpr double SidePull = 60.0;
// One notch of a mouse wheel; a touchpad's travel adds up to the same step.
constexpr double TableWheelStep = 15.0;
constexpr double CardHoldMotion = 12.0;
// A gap swipe carries the Active card's strip once it has gone this far across.
constexpr double ActiveSwipeLock = 12.0;
constexpr int CardHoldDelay = 300;
// A tap is shorter than a hold and moves no further than one may.
constexpr qint64 TapLongestMs = CardHoldDelay;
}

WorkspaceInputRouter::WorkspaceInputRouter(WorkspaceInputTarget *target,
                                           bool ownsSystemEdges)
    : KWin::InputEventFilter(KWin::InputFilterOrder::Effects)
    , m_target(target)
    , m_ownsSystemEdges(ownsSystemEdges)
{
    m_touchEvents.target = target;
    if (KWin::input()) KWin::input()->installInputEventSpy(&m_touchEvents);
    m_railHoldTimer.setSingleShot(true);
    m_railHoldTimer.setInterval(90);
    QObject::connect(&m_railHoldTimer, &QTimer::timeout, [this] {
        if (!m_railPointer && m_railTouch < 0) return;
        m_railReady = true;
        m_target->updateRailFromInput(m_railPosition);
    });
    m_notesHoldTimer.setSingleShot(true);
    m_notesHoldTimer.setInterval(CardHoldDelay);
    QObject::connect(&m_notesHoldTimer, &QTimer::timeout, [this] {
        if (notesHeld() && !m_notesMoved) m_target->holdNotesFromInput();
    });
    m_holdTimer.setSingleShot(true);
    m_holdTimer.setInterval(CardHoldDelay);
    QObject::connect(&m_holdTimer, &QTimer::timeout, [this]() {
        if (reconcileNativeInteraction()) return;
        const QPointF delta = holdCurrent() - holdStart();
        if (m_holdSource != HoldSource::None
            && m_target->presentationForInput()
                == WorkspacePresentation::Spread
            && std::hypot(delta.x(), delta.y()) <= CardHoldMotion) {
            m_target->beginCardGrab(holdCurrent());
            if (m_target->cardGrabActiveForInput()) m_stroke = {};
        }
    });
}

namespace
{
// Names the display an event is answered for, for the length of its routing.
class InputScope
{
public:
    InputScope(WorkspaceInputTarget *target, const QPointF &position, InputReach reach, qint64 contact)
        : m_target(target), m_reach(reach), m_contact(contact)
    {
        m_target->enterInputScope(position, reach, contact);
    }
    ~InputScope() { m_target->leaveInputScope(m_reach, m_contact); }
    InputScope(const InputScope &) = delete;
    InputScope &operator=(const InputScope &) = delete;

private:
    WorkspaceInputTarget *m_target;
    InputReach m_reach;
    qint64 m_contact;
};

// Pointer buttons are told apart from touch contacts, which KWin numbers from 0.
qint64 buttonContact(quint32 button)
{
    return -1 - qint64(button);
}
}

bool WorkspaceInputRouter::pointerMotion(KWin::PointerMotionEvent *event)
{
    const InputScope scope(m_target, event->position, InputReach::Within, 0);
    return routePointerMotion(event);
}

bool WorkspaceInputRouter::pointerButton(KWin::PointerButtonEvent *event)
{
    const InputScope scope(m_target, event->position,
        event->state == KWin::PointerButtonState::Pressed ? InputReach::Press : InputReach::Release,
        buttonContact(event->nativeButton));
    return routePointerButton(event);
}

bool WorkspaceInputRouter::pointerAxis(KWin::PointerAxisEvent *event)
{
    const InputScope scope(m_target, event->position, InputReach::Within, 0);
    return routePointerAxis(event);
}

bool WorkspaceInputRouter::routePointerMotion(KWin::PointerMotionEvent *event)
{
    m_target->pointerMovedForInput(event->position);
    // An open Table has the pointer: over its rows it previews, and a held
    // button is a stroke like a finger's.
    if (m_target->tableOpenForInput()) {
        if (m_tablePointer) m_target->moveTableFromInput(event->position);
        else m_target->hoverTableFromInput(event->position);
        return true;
    }
    if (m_railPointer) {
        m_railPosition = event->position;
        if (m_railReady) m_target->updateRailFromInput(event->position);
        else if (QLineF(m_railStart,event->position).length() > 12) m_railHoldTimer.stop();
        return true;
    }
    if (m_notesPointer) {
        moveNotes(event->position);
        return true;
    }
    if (reconcileNativeInteraction()) return false;
    if (!m_forwardedPointerButtons.isEmpty()) return false;
    if (!m_pointerPressed && !m_launcherGuestNavigationPointer
        && !m_drainingPointerButtons.isEmpty()) return true;
    if (!m_panelPointerButtons.isEmpty()
        || (!m_pointerPressed && !m_launcherGuestNavigationPointer
            && m_target->isPanelPoint(event->position))) return false;
    if (m_launcherGuestNavigationPointer) {
        const auto delta = event->position - m_guestOutsidePointerStart;
        if (std::hypot(delta.x(), delta.y()) > CardHoldMotion)
            m_guestOutsidePointerMoved = true;
        return true;
    }
    if (m_target->launcherGuestActiveForInput()
        && m_target->launcherGuestContainsForInput(event->position)) {
        return false;
    }
    // A lifted card keeps this one pointer transaction after it crosses the
    // tablet boundary. Ordinary monitor input remains untouched.
    if (m_pointerPressed
        && m_holdSource == HoldSource::Pointer
        && m_target->cardGrabActiveForInput()) {
        m_pointerCurrent = event->position;
        m_target->updateCardGrab(m_pointerCurrent);
        return true;
    }
    // The row, like a lifted card, keeps its one pointer transaction until
    // the button comes up, even over another display.
    if (m_pointerPressed && m_stroke.live
        && m_stroke.source == HoldSource::Pointer) {
        m_pointerCurrent = event->position;
        cancelMovedHold(m_pointerStart, m_pointerCurrent,
                        HoldSource::Pointer);
        updateSpreadStroke(m_pointerCurrent);
        return true;
    }
    if (!m_target->isTabletPoint(event->position)) {
        return false;
    }
    if (m_pointerPressed) {
        m_pointerCurrent = event->position;
        cancelMovedHold(m_pointerStart, m_pointerCurrent,
                        HoldSource::Pointer);
        return true;
    }
    const WorkspacePresentation presentation =
        m_target->presentationForInput();
    if (presentation == WorkspacePresentation::Inactive) {
        return false;
    }
    if (presentation == WorkspacePresentation::Spread) {
        return true;
    }
    return m_target->activeSideForPoint(event->position) != 0;
}

bool WorkspaceInputRouter::routePointerButton(KWin::PointerButtonEvent *event)
{
    if (event->state == KWin::PointerButtonState::Pressed) m_target->settleChosenCardForInput(event->position);
    if (m_target->tableOpenForInput() || m_tablePointer) {
        // A button already held by a client when Table opened ends there.
        if (event->state == KWin::PointerButtonState::Released && !m_tablePointer
            && m_forwardedPointerButtons.remove(event->button)) return false;
        if (event->state == KWin::PointerButtonState::Pressed && !m_tablePointer
            && m_target->inputPanelContainsForInput(event->position)) {
            m_forwardedPointerButtons.insert(event->button);
            return false;
        }
        if (event->button == Qt::RightButton && event->state == KWin::PointerButtonState::Pressed && !m_tablePointer) {
            m_target->contextTableFromInput(event->position);
            return true;
        }
        if (event->button != Qt::LeftButton) return true;
        if (event->state == KWin::PointerButtonState::Pressed && !m_tablePointer) {
            m_tablePointer = true;
            m_target->pressTableFromInput(event->position, false);
        } else if (event->state == KWin::PointerButtonState::Released && m_tablePointer) {
            m_tablePointer = false;
            m_target->releaseTableFromInput(event->position);
        }
        return true;
    }
    if (m_railPointer) {
        const bool commit = event->button == Qt::LeftButton && event->state == KWin::PointerButtonState::Released;
        if (!commit) m_drainingPointerButtons.insert(Qt::LeftButton);
        m_railPointer = false;
        m_railHoldTimer.stop();
        // A click that never moved leaves the split as it was.
        m_target->finishRailFromInput(commit && m_railReady && m_railPosition != m_railStart);
        m_railReady = false;
        if (commit) return true;
    }
    if (m_notesPointer) {
        // Other buttons go nowhere while a note is pressed or carried.
        if (event->button == Qt::LeftButton && event->state == KWin::PointerButtonState::Released)
            releaseNotes(event->position);
        return true;
    }
    if (event->state == KWin::PointerButtonState::Pressed && event->button == Qt::LeftButton
        && m_railTouch < 0 && m_observedTouchIds.isEmpty() && !m_pointerPressed
        && m_forwardedPointerButtons.isEmpty() && m_drainingPointerButtons.isEmpty()
        && m_panelPointerButtons.isEmpty() && !m_target->nativeWindowInteractionForInput()
        && !m_target->launcherGuestActiveForInput() && !m_target->isPanelPoint(event->position)
        && m_target->beginRailFromInput(event->position)) {
        // A finger rests on a divider before it drags; a mouse press there is
        // already deliberate, and a quick press and drag moved off before any
        // rest ended, so the pointer drags at once.
        m_railPointer = true;
        m_railStart = m_railPosition = event->position;
        m_railReady = true;
        return true;
    }
    if (event->state == KWin::PointerButtonState::Pressed
        && m_target->inPaneGutterForInput(event->position)) {
        m_drainingPointerButtons.insert(event->button);
        return true;
    }
    if (reconcileNativeInteraction()) {
        if (event->state == KWin::PointerButtonState::Released) {
            m_forwardedPointerButtons.remove(event->button);
            m_panelPointerButtons.remove(event->button);
        }
        return false;
    }
    if (m_drainingPointerButtons.contains(event->button)) {
        if (event->state == KWin::PointerButtonState::Released)
            m_drainingPointerButtons.remove(event->button);
        return true;
    }
    if (!m_forwardedPointerButtons.isEmpty()) {
        if (event->state == KWin::PointerButtonState::Pressed)
            m_forwardedPointerButtons.insert(event->button);
        else
            m_forwardedPointerButtons.remove(event->button);
        return false;
    }
    // A transaction that begins on Plasma's panel stays with Plasma even
    // when it releases over a card. Never steal an already-owned card drag.
    if (!m_panelPointerButtons.isEmpty()
        || (!m_pointerPressed && !m_launcherGuestNavigationPointer
            && event->state == KWin::PointerButtonState::Pressed
            && m_target->isPanelPoint(event->position))) {
        if (event->state == KWin::PointerButtonState::Pressed)
            m_panelPointerButtons.insert(event->button);
        else
            m_panelPointerButtons.remove(event->button);
        return false;
    }
    if (m_launcherGuestNavigationPointer) {
        if (event->button != m_guestPointerButton) {
            if (event->state == KWin::PointerButtonState::Pressed) {
                m_drainingPointerButtons.insert(event->button);
                return true;
            }
            return false;
        }
        if (event->state == KWin::PointerButtonState::Released) {
            m_launcherGuestNavigationPointer = false;
            const auto delta = event->position - m_guestOutsidePointerStart;
            if (!m_guestOutsidePointerMoved && std::hypot(delta.x(), delta.y()) <= CardHoldMotion)
                m_target->tapBesideLauncherGuestFromInput(m_guestOutsidePointerStart);
        }
        return true;
    }
    if ((m_touchId >= 0 || !m_launcherGuestNavigationTouchIds.isEmpty()
         || !m_ownedTouchIds.isEmpty() || m_notesTouch >= 0)
        && event->state == KWin::PointerButtonState::Pressed
        && m_target->isTabletPoint(event->position)
        && (m_target->presentationForInput() == WorkspacePresentation::Spread
            || m_target->activeSideForPoint(event->position) != 0)
        && !m_target->launcherGuestContainsForInput(event->position)) {
        m_drainingPointerButtons.insert(event->button);
        return true;
    }
    if (m_target->launcherGuestActiveForInput()
        && event->state == KWin::PointerButtonState::Pressed
        && m_target->isTabletPoint(event->position)) {
        if (m_target->launcherGuestContainsForInput(event->position)
            || m_target->inputPanelContainsForInput(event->position)) {
            m_forwardedPointerButtons.insert(event->button);
            return false;
        }
        m_launcherGuestNavigationPointer = true;
        m_guestPointerButton = event->button;
        m_guestOutsidePointerStart = event->position;
        m_guestOutsidePointerMoved = false;
        return true;
    }
    if (event->state == KWin::PointerButtonState::Pressed && event->button == Qt::LeftButton
        && !m_pointerPressed && m_target->isTabletPoint(event->position)
        && m_target->presentationForInput() == WorkspacePresentation::Spread
        && !m_target->cardGrabActiveForInput()
        && m_target->pressNotesFromInput(event->position)) {
        m_notesPointer = true;
        m_notesStart = event->position;
        m_notesLast = event->position;
        m_notesMoved = false;
        m_notesHoldTimer.start();
        return true;
    }
    // §11, Every display: a press in the gap beside a card another display
    // shows alone steps its Stack, as one beside the Active card pages.
    if (event->button == Qt::LeftButton && m_pointerStackSide != 0
        && event->state == KWin::PointerButtonState::Released) {
        m_target->stepStackBesideFromInput(m_pointerStackStart, std::exchange(m_pointerStackSide, 0));
        return true;
    }
    if (event->button == Qt::LeftButton && event->state == KWin::PointerButtonState::Pressed
        && !m_pointerPressed && !m_target->isTabletPoint(event->position)) {
        m_pointerStackSide = m_target->stackSideForPoint(event->position);
        m_pointerStackStart = event->position;
        if (m_pointerStackSide != 0) return true;
    }
    const bool finishingCrossOutputGrab = m_pointerPressed
        && m_holdSource == HoldSource::Pointer
        && m_target->cardGrabActiveForInput()
        && event->state == KWin::PointerButtonState::Released;
    const bool finishingStroke = m_pointerPressed && m_stroke.live
        && m_stroke.source == HoldSource::Pointer
        && event->state == KWin::PointerButtonState::Released;
    if (!m_target->isTabletPoint(event->position)
        && !finishingCrossOutputGrab && !finishingStroke) {
        return false;
    }
    const WorkspacePresentation presentation =
        m_target->presentationForInput();
    if (presentation == WorkspacePresentation::Inactive) {
        return false;
    }
    // A native drag may begin on a monitor and release over the tablet.
    // Spread must not consume that foreign release: KWin owns the matching
    // press and needs the release to end its pointer grab.
    if (event->state == KWin::PointerButtonState::Released
        && !m_pointerPressed) {
        return false;
    }
    const bool spread = presentation == WorkspacePresentation::Spread;
    const int activeSide = spread
        ? 0 : m_target->activeSideForPoint(event->position);
    if (event->state == KWin::PointerButtonState::Pressed
        && (!spread && activeSide == 0)) {
        m_forwardedPointerButtons.insert(event->button);
        return false;
    }
    if (event->button != Qt::LeftButton) {
        if (event->state == KWin::PointerButtonState::Pressed) {
            m_drainingPointerButtons.insert(event->button);
            return true;
        }
        return false;
    }
    if (event->state == KWin::PointerButtonState::Pressed) {
        m_pointerPressed = true;
        m_pointerStart = event->position;
        m_pointerCurrent = event->position;
        m_pointerActiveSide = activeSide;
        if (spread) {
            beginSpreadStroke(HoldSource::Pointer, event->position);
        }
    } else if (m_pointerPressed) {
        m_pointerPressed = false; // This release is already being consumed.
        m_pointerCurrent = event->position;
        if (m_holdSource == HoldSource::Pointer
            && m_target->cardGrabActiveForInput()) {
            stopCardHold(HoldSource::Pointer);
            if (!m_target->finishCardGrabOnOutput(m_pointerCurrent)) {
                m_target->finishCardGrab(true);
            }
        } else if (spread && m_stroke.live && m_stroke.source == HoldSource::Pointer) {
            finishSpreadStroke(m_pointerCurrent);
        } else if (spread) {
            finishSpreadGesture(m_pointerStart, m_pointerCurrent);
        } else if (m_pointerActiveSide < 0) {
            m_target->pageLeftFromInput();
        } else if (m_pointerActiveSide > 0) {
            m_target->pageRightFromInput();
        }
        m_pointerPressed = false;
        m_pointerActiveSide = 0;
        stopCardHold(HoldSource::Pointer);
    }
    return true;
}

bool WorkspaceInputRouter::routePointerAxis(KWin::PointerAxisEvent *event)
{
    if (m_target->tableOpenForInput()) {
        m_tableWheel += event->deltaV120 != 0 ? event->deltaV120 / 120.0 * TableWheelStep : event->delta;
        const int steps = int(m_tableWheel / TableWheelStep);
        if (steps != 0) {
            m_tableWheel -= steps * TableWheelStep;
            m_target->wheelTableFromInput(steps);
        }
        return true;
    }
    m_tableWheel = 0.0;
    if (reconcileNativeInteraction()) return false;
    if (!m_pointerPressed && m_target->isPanelPoint(event->position)) return false;
    if (m_target->launcherGuestActiveForInput()
        && m_target->launcherGuestContainsForInput(event->position)) {
        return false;
    }
    if (m_target->isTabletPoint(event->position)
        && (m_touchId >= 0 || m_pointerPressed || notesHeld()
            || !m_launcherGuestNavigationTouchIds.isEmpty())) return true;
    const WorkspacePresentation presentation =
        m_target->presentationForInput();
    if (!m_target->isTabletPoint(event->position)
        || presentation == WorkspacePresentation::Inactive) {
        return false;
    }
    const bool spread = presentation == WorkspacePresentation::Spread;
    const int activeSide = spread
        ? 0 : m_target->activeSideForPoint(event->position);
    if (!spread && activeSide == 0) {
        return false;
    }
    // Spread opened by fingers stays on the card they began on. A scroll that
    // arrives while they are on the glass comes with them, not from a wheel,
    // and taken as the row's it stepped a card on every event.
    if (spread && m_target->scrollFromFingersForInput()) {
        return true;
    }
    const qreal delta = event->deltaV120 != 0
        ? event->deltaV120 : event->delta;
    if (spread && m_target->selectedStackContains(event->position)) {
        m_target->pageStackFromInput(delta > 0.0 ? -1 : 1);
        return true;
    }
    if (delta > 0.0) {
        m_target->pageLeftFromInput();
    } else if (delta < 0.0) {
        m_target->pageRightFromInput();
    }
    return true;
}

void WorkspaceInputRouter::TouchEvents::touchDown(KWin::TouchDownEvent *event)
{
    // A pointer held in a gutter would leave this touch no window: KWin finds
    // none while an effect holds the pointer.
    if (target) target->touchBeganForInput();
    window = KWin::input() ? KWin::input()->findToplevel(event->pos) : nullptr;
    // KWin's own count of contacts down, already holding this one, so a lift
    // a cancelled touch never sent leaves nothing behind.
    fingers = KWin::input() && KWin::input()->touch()
        ? KWin::input()->touch()->touchPointCount() : fingers + 1;
    tapping = fingers == 1;
    tapStart = event->pos;
    tapTime.start();
    counted();
}

void WorkspaceInputRouter::TouchEvents::touchMotion(KWin::TouchMotionEvent *event)
{
    if (tapping && QLineF(tapStart, event->pos).length() > CardHoldMotion) tapping = false;
    counted();
}

void WorkspaceInputRouter::TouchEvents::touchUp(KWin::TouchUpEvent *)
{
    counted();
    fingers = KWin::input() && KWin::input()->touch()
        ? KWin::input()->touch()->touchPointCount() : std::max(0, fingers - 1);
    if (fingers != 0 || !tapping) return;
    tapping = false;
    if (target && tapTime.elapsed() <= TapLongestMs) target->tapEndedForInput(window.data());
}

const KWin::Window *WorkspaceInputRouter::latestTouchWindow() const
{
    return m_touchEvents.window.data();
}

bool WorkspaceInputRouter::keepTouch(bool kept)
{
    if (kept) m_keptTouchEvent = m_touchEvents.count;
    return kept;
}

bool WorkspaceInputRouter::touchDown(KWin::TouchDownEvent *event)
{
    const InputScope scope(m_target, event->pos, InputReach::Press, event->id);
    const bool kept = keepTouch(routeTouchDown(event));
    m_target->touchRoutedForInput(event->id, kept);
    return kept;
}

bool WorkspaceInputRouter::routeTouchDown(KWin::TouchDownEvent *event)
{
    m_target->touchReachedRouterForInput(event->id);
    forgetLiftedTouches(event->id);
    m_target->settleChosenCardForInput(event->pos);
    m_observedTouchIds.insert(event->id);
    // Each contact in the bottom swipe's band says where it went, so a swipe
    // that did not open Spread can be read back.
    const bool bottomBand = touchModeAt(event->pos) == TouchMode::BottomEdge;
    const auto bottomNote = [&](const char *why) {
        if (bottomBand) qInfo() << "Kadunce bottom-edge contact" << event->pos << why;
    };
    if (m_railTouch >= 0) {
        m_drainingTouchIds.insert(m_railTouch);
        m_drainingTouchIds.insert(event->id);
        m_railTouch = -1;
        m_railHoldTimer.stop(); m_railReady = false;
        m_target->finishRailFromInput(false);
        return true;
    }
    if (m_notesTouch >= 0) {
        // A second finger is no part of a note's tap or carry: both drain.
        m_drainingTouchIds.insert(m_notesTouch);
        m_drainingTouchIds.insert(event->id);
        cancelNotes();
        return true;
    }
    if (m_target->tableOpenForInput()) {
        // The keys stay the keys while a name is typed into Table.
        if (m_target->inputPanelContainsForInput(event->pos)) return false;
        if (m_tableTouch < 0) {
            m_tableTouch = event->id;
            m_tablePosition = event->pos;
            m_ownedTouchIds.insert(event->id);
            m_target->pressTableFromInput(event->pos, true);
        } else {
            m_drainingTouchIds.insert(event->id);
        }
        return true;
    }
    if (m_observedTouchIds.size() == 1 && !m_railPointer && !m_pointerPressed
        && m_forwardedPointerButtons.isEmpty() && m_panelPointerButtons.isEmpty()
        && !m_target->nativeWindowInteractionForInput() && !m_target->launcherGuestActiveForInput()
        && !m_target->isPanelPoint(event->pos) && m_target->beginRailFromInput(event->pos)) {
        bottomNote("is a Bento divider's");
        m_railTouch = event->id;
        m_railStart = m_railPosition = event->pos;
        m_railReady = false;
        m_railHoldTimer.start();
        return true;
    }
    if (m_target->inPaneGutterForInput(event->pos)) {
        bottomNote("lands between Bento panes and does nothing");
        m_drainingTouchIds.insert(event->id);
        return true;
    }
    if (reconcileNativeInteraction()) {
        bottomNote("is KWin's: a window is being moved or resized");
        return false;
    }
    if (m_observedTouchIds.size() > 1) m_bottomCandidateId = m_sideCandidateId = -1;
    // Preserve the native bottom-edge swipe in Active/Inactive; only the
    // overview's blanket touch capture needs a panel exclusion, and the bezel,
    // whose swipe opens Spread, has nothing to do in it. Unowned IDs already
    // pass through motion/up, even after they leave the panel.
    if (m_touchId < 0
        && m_target->presentationForInput() == WorkspacePresentation::Spread
        && m_target->isPanelPoint(event->pos)) return false;
    // A touchscreen can drive a display other than the Spread display. A
    // touch there is Kadunce's only where it starts at that display's own
    // bottom or top edge, and Search, open on the Spread display, leaves it
    // to the window under it.
    const WorkspaceInputGeometry edges = m_target->geometryForInput();
    const auto edgeDisplay = touchEdgeDisplayAt(event->pos, edges.spreadEdges(), edges.touchscreen);
    const bool topStrip = m_ownsSystemEdges && edges.isValid()
        && atTouchTopEdge(event->pos, edgeDisplay, TopBezelWidth);
    const bool offSpread = !m_target->isTabletPoint(event->pos);
    const TouchMode offSpreadMode = touchModeAt(event->pos);
    if (offSpread && (m_target->launcherGuestActiveForInput()
            || (!topStrip && offSpreadMode != TouchMode::BottomEdge
                && offSpreadMode != TouchMode::StackBefore && offSpreadMode != TouchMode::StackAfter))) {
        return false;
    }
    if (!m_target->launcherGuestContainsForInput(event->pos)
        && touchModeAt(event->pos) != TouchMode::None
        && (m_pointerPressed || m_launcherGuestNavigationPointer || m_notesPointer
            || (m_touchId < 0 && !m_ownedTouchIds.isEmpty()))) {
        bottomNote("does nothing: another contact or the pointer is still held");
        m_drainingTouchIds.insert(event->id);
        return true;
    }
    if (m_target->launcherGuestActiveForInput()) {
        // A touch on the keys is typing into the guest, not leaving it.
        if (m_target->launcherGuestContainsForInput(event->pos)
            || m_target->inputPanelContainsForInput(event->pos)) {
            m_launcherGuestTouchIds.insert(event->id);
            return false;
        }
        m_launcherGuestNavigationTouchIds.insert(event->id);
        m_guestOutsideTouchStarts.insert(event->id, event->pos);
        if (m_launcherGuestNavigationTouchIds.size() > 1)
            m_guestOutsideMovedTouches.unite(m_launcherGuestNavigationTouchIds);
        return true;
    }
    // Spread owns its top edge outright. Over an Active card the pull starts
    // in the gutter above it, which a bezel swipe reaches first, and the
    // card's own title bar keeps its drag. Above a Bento pane the gutter is
    // Kadunce's too: a window drawing its own title bar keeps an invisible
    // resize border there, which would take the pull for a resize. Anywhere
    // else the client keeps a contact in the strip unless it becomes Table's
    // pull, and so does the top edge of a touchscreen off the Spread display,
    // whatever the Spread display presents. A panel along the top edge, a bar
    // of status say, keeps its taps wherever it lies, above the Active card
    // too: its contact is Table's only once it pulls down.
    if (topStrip && m_target->topEdgeClaimedForInput(event->pos)) {
        qInfo() << "Kadunce top-edge contact" << event->pos << "is not Table's: a surface claims it";
        return false;
    }
    const WorkspacePresentation topPresentation = m_target->presentationForInput();
    const bool aboveActive = m_target->aboveActiveCardForInput(event->pos);
    if (topStrip && m_touchId < 0 && m_observedTouchIds.size() == 1
        && (offSpread || (topPresentation != WorkspacePresentation::Spread
            && (topPresentation != WorkspacePresentation::Active || aboveActive)))) {
        m_topCandidateId = event->id;
        m_topCandidateStart = event->pos;
        m_topCandidateLast = event->pos;
        m_topCandidateOwned = (aboveActive || m_target->inCardGapForInput(event->pos))
            && !m_target->isPanelPoint(event->pos);
        if (m_topCandidateOwned) m_ownedTouchIds.insert(event->id);
        return m_topCandidateOwned;
    }
    // Each top-edge contact that cannot become Table's pull says why, so a
    // pull that did not open it on the tablet can be read back.
    if (topStrip) {
        qInfo() << "Kadunce top-edge contact" << event->pos << "is not Table's:"
                << (m_touchId >= 0 || m_observedTouchIds.size() != 1 ? "another finger is down"
                    : topPresentation == WorkspacePresentation::Spread ? "Spread is open"
                                                                      : "it landed on the Active card");
    }
    const TouchMode mode = touchModeAt(event->pos);
    if (mode == TouchMode::BottomEdge && m_target->surfaceOwnsTouchAt(event->pos)) {
        bottomNote("belongs to a surface of its own");
        return false;
    }
    // Spread open on the Spread display owns its bottom edge outright; the
    // bottom of any other display keeps its windows' taps until it rises.
    const bool bottomForWindows = offSpread
        || m_target->presentationForInput() != WorkspacePresentation::Spread;
    if (mode == TouchMode::BottomEdge && bottomForWindows
        && m_touchId < 0 && m_observedTouchIds.size() == 1
        && !m_target->clientReceivesTouchAt(event->pos)) {
        // A window frame reaches the bezel, as a Bento pane's can, or nothing
        // does. KWin would keep the contact from every client, so there would
        // be no delivery to cancel once it became a swipe: claim it now. A
        // lift that never rose does nothing.
        qInfo() << "Kadunce bottom-edge contact" << event->pos
                << "claimed at once: no application or panel would receive it";
        m_touchId = event->id;
        m_touchStart = event->pos;
        m_touchCurrent = event->pos;
        m_touchCommitted = false;
        m_touchMode = TouchMode::BottomEdge;
        m_ownedTouchIds.insert(event->id);
        return true;
    }
    if (mode == TouchMode::BottomEdge && bottomForWindows && m_touchId < 0) {
        if (m_observedTouchIds.size() == 1) {
            m_bottomCandidateId = event->id;
            m_bottomCandidateStart = event->pos;
            bottomNote("goes to the window under it until it rises");
        } else {
            bottomNote("stays with the window under it: another finger is down");
        }
        // A bottom-edge contact is not yet a gesture. Let the client receive
        // taps and small movements; claim only a deliberate single-finger swipe.
        return false;
    }
    if (mode == TouchMode::None) {
        // A bare side edge of a touchscreen with a key set for it: the
        // window keeps the contact until it swipes in. Cards' own swipes, in
        // the gap beside the Active card, Spread and Table, never get here.
        const int side = m_ownsSystemEdges && edges.isValid()
            ? atTouchSideEdge(event->pos, edgeDisplay, SideEdgeWidth) : 0;
        if (side != 0 && m_touchId < 0 && m_observedTouchIds.size() == 1
            && m_target->presentationForInput() != WorkspacePresentation::Spread
            && !m_target->tableOpenForInput() && !m_target->cardGrabActiveForInput()
            && !m_target->inCardGapForInput(event->pos) && !m_target->inputPanelContainsForInput(event->pos)
            && m_target->edgeSwipeSetForInput(side)) {
            m_sideCandidateId = event->id;
            m_sideCandidateStart = event->pos;
            m_sideCandidateSide = side;
        }
        return false;
    }
    if (mode == TouchMode::Spread && m_touchId < 0 && m_observedTouchIds.size() == 1
        && !m_target->cardGrabActiveForInput() && m_target->pressNotesFromInput(event->pos)) {
        m_notesTouch = event->id;
        m_notesStart = event->pos;
        m_notesLast = event->pos;
        m_notesMoved = false;
        m_notesHoldTimer.start();
        return true;
    }
    if (m_touchId < 0) {
        m_touchId = event->id;
        m_touchStart = event->pos;
        m_touchCurrent = event->pos;
        m_touchCommitted = false;
        m_touchMode = mode;
        if (mode == TouchMode::Spread) {
            beginSpreadStroke(HoldSource::Touch, event->pos);
        }
    }
    m_ownedTouchIds.insert(event->id);
    return true;
}

bool WorkspaceInputRouter::touchMotion(KWin::TouchMotionEvent *event)
{
    const InputScope scope(m_target, event->pos, InputReach::Within, event->id);
    return keepTouch(routeTouchMotion(event));
}

bool WorkspaceInputRouter::routeTouchMotion(KWin::TouchMotionEvent *event)
{
    if (event->id == m_railTouch) {
        m_railPosition = event->pos;
        if (m_railReady) m_target->updateRailFromInput(event->pos);
        else if (QLineF(m_railStart,event->pos).length() > 12) m_railHoldTimer.stop();
        return true;
    }
    if (event->id == m_tableTouch) {
        m_tablePosition = event->pos;
        m_target->moveTableFromInput(event->pos);
        return true;
    }
    if (event->id == m_notesTouch) {
        moveNotes(event->pos);
        return true;
    }
    if (event->id == m_topCandidateId) m_topCandidateLast = event->pos;
    if (event->id == m_topCandidateId && m_topCandidateOwned) {
        const QPointF delta = event->pos - m_topCandidateStart;
        if (m_observedTouchIds.size() == 1 && delta.y() > TablePull
            && std::abs(delta.y()) > std::abs(delta.x()) * 1.2) {
            m_topCandidateId = -1;
            m_topCandidateOwned = false;
            m_tableTouch = event->id;
            m_tablePosition = event->pos;
            m_target->beginTableFromInput(m_topCandidateStart);
            m_target->moveTableFromInput(event->pos);
        }
        return true;
    }
    const bool native = reconcileNativeInteraction();
    if (m_drainingTouchIds.contains(event->id)) return true;
    if (native) return false;
    if (event->id == m_topCandidateId) {
        const QPointF delta = event->pos - m_topCandidateStart;
        if (delta.y() < -TablePull || (std::abs(delta.x()) > 40.0
            && std::abs(delta.x()) > std::abs(delta.y()) * 1.2)) {
            qInfo() << "Kadunce top-edge contact" << m_topCandidateStart << "left to the window: it moved"
                    << (delta.y() < -TablePull ? "up" : "sideways") << delta;
            m_topCandidateId = -1;
            return false;
        }
        if (m_observedTouchIds.size() == 1 && delta.y() > TablePull
            && std::abs(delta.y()) > std::abs(delta.x()) * 1.2) {
            m_topCandidateId = -1;
            // The client under the edge, if any had it, loses the contact;
            // with none, it was never anyone's.
            (void)m_target->cancelForwardedTouchForInput();
            m_tableTouch = event->id;
            m_tablePosition = event->pos;
            m_ownedTouchIds.insert(event->id);
            m_target->beginTableFromInput(m_topCandidateStart);
            m_target->moveTableFromInput(event->pos);
            return true;
        }
        return false;
    }
    if (event->id == m_sideCandidateId) {
        const QPointF delta = event->pos - m_sideCandidateStart;
        const double inward = delta.x() * -m_sideCandidateSide;
        if (inward < -SidePull / 2.0 || std::abs(delta.y()) > SidePull) {
            m_sideCandidateId = -1;
            return false;
        }
        if (m_observedTouchIds.size() == 1 && inward > SidePull
            && std::abs(delta.x()) > std::abs(delta.y()) * 1.2) {
            const int side = std::exchange(m_sideCandidateSide, 0);
            m_sideCandidateId = -1;
            // The window under the edge loses the contact; the rest of the
            // stroke is nobody's, and the key goes to the window in focus.
            (void)m_target->cancelForwardedTouchForInput();
            m_drainingTouchIds.insert(event->id);
            qInfo() << "Kadunce side-edge swipe" << (side < 0 ? "from the left" : "from the right")
                    << "sends its key";
            m_target->sendEdgeSwipeKeyFromInput(side);
            return true;
        }
        return false;
    }
    if (event->id == m_bottomCandidateId) {
        const QPointF delta = event->pos - m_bottomCandidateStart;
        if (delta.y() > 40.0 || (std::abs(delta.x()) > 40.0
            && std::abs(delta.x()) > std::abs(delta.y()) * 1.2)) {
            m_bottomCandidateId = -1;
            return false;
        }
        if (m_observedTouchIds.size() == 1 && delta.y() < -40.0
            && std::abs(delta.y()) > std::abs(delta.x()) * 1.2) {
            m_bottomCandidateId = -1;
            // With no application holding the contact there is nothing to
            // cancel, and the rise is still the swipe.
            if (!m_target->cancelForwardedTouchForInput()) {
                qInfo() << "Kadunce bottom-edge contact" << m_bottomCandidateStart
                        << "rose with no application holding it";
            }
            m_touchId = event->id;
            m_touchStart = m_bottomCandidateStart;
            m_touchCurrent = event->pos;
            m_touchMode = TouchMode::BottomEdge;
            m_touchCommitted = true;
            m_ownedTouchIds.insert(event->id);
            beginBezelSpread(event->pos, event->time);
            return true;
        }
        return false;
    }
    if (m_launcherGuestNavigationTouchIds.contains(event->id)) {
        const QPointF start = m_guestOutsideTouchStarts.value(event->id);
        const auto delta = event->pos - start;
        if (std::hypot(delta.x(), delta.y()) > CardHoldMotion)
            m_guestOutsideMovedTouches.insert(event->id);
        // Spread with Search in it is still Spread: its top edge pulls Table
        // down, and only a tap there closes Search.
        if (m_launcherGuestNavigationTouchIds.size() == 1 && m_tableTouch < 0
            && touchModeAt(start) == TouchMode::TopEdge
            && delta.y() > TablePull && std::abs(delta.y()) > std::abs(delta.x()) * 1.2) {
            m_launcherGuestNavigationTouchIds.remove(event->id);
            m_guestOutsideTouchStarts.remove(event->id);
            m_guestOutsideMovedTouches.remove(event->id);
            m_ownedTouchIds.insert(event->id);
            m_tableTouch = event->id;
            m_tablePosition = event->pos;
            m_target->beginTableFromInput(start);
            m_target->moveTableFromInput(event->pos);
        }
        return true;
    }
    if (m_launcherGuestTouchIds.contains(event->id)) {
        return false;
    }
    if (!m_ownedTouchIds.contains(event->id)) {
        return false;
    }
    if (event->id != m_touchId) {
        return true;
    }
    m_touchCurrent = event->pos;
    if (m_bezelSpread.live) {
        followBezelSpread(event->pos, event->time);
        return true;
    }
    if (m_holdSource == HoldSource::Touch
        && m_target->cardGrabActiveForInput()) {
        m_target->updateCardGrab(m_touchCurrent);
    } else {
        cancelMovedHold(m_touchStart, m_touchCurrent, HoldSource::Touch);
    }
    if (m_target->cardGrabActiveForInput()) {
        return true;
    }
    if (m_touchMode == TouchMode::Spread && m_stroke.live
        && m_stroke.source == HoldSource::Touch) {
        updateSpreadStroke(m_touchCurrent);
    } else if ((m_touchMode == TouchMode::ActiveLeft || m_touchMode == TouchMode::ActiveRight)
               && !m_touchCommitted) {
        followActiveSwipe(event->time);
    } else if (!m_touchCommitted) {
        updateTouchGesture();
    }
    return true;
}

void WorkspaceInputRouter::followActiveSwipe(std::chrono::microseconds time)
{
    const QPointF delta = m_touchCurrent - m_touchStart;
    // The strip follows once the finger has chosen across over down.
    if (!m_activeSwipe.live) {
        if (std::abs(delta.x()) <= ActiveSwipeLock || std::abs(delta.x()) <= std::abs(delta.y()) * 1.2) return;
        m_activeSwipe.live = true;
        m_activeSwipe.lastX = m_activeSwipe.previousX = m_touchCurrent.x();
        m_activeSwipe.lastTime = m_activeSwipe.previousTime = time;
    }
    m_activeSwipe.previousX = m_activeSwipe.lastX;
    m_activeSwipe.previousTime = m_activeSwipe.lastTime;
    m_activeSwipe.lastX = m_touchCurrent.x();
    m_activeSwipe.lastTime = time;
    m_target->dragActiveSlideFromInput(m_touchMode == TouchMode::ActiveLeft ? -1 : 1, delta.x());
}

double WorkspaceInputRouter::activeSwipeSpeed() const
{
    const double ms = std::chrono::duration<double, std::milli>(
        m_activeSwipe.lastTime - m_activeSwipe.previousTime).count();
    return ms > 0.0 && ms < 100.0 ? (m_activeSwipe.lastX - m_activeSwipe.previousX) / ms : 0.0;
}

bool WorkspaceInputRouter::touchUp(KWin::TouchUpEvent *event)
{
    if (event->id == StaleTouchRelease::Id) return false;
    const InputScope scope(m_target, QPointF(), InputReach::Release, event->id);
    return keepTouch(routeTouchUp(event));
}

bool WorkspaceInputRouter::routeTouchUp(KWin::TouchUpEvent *event)
{
    if (event->id == m_railTouch) {
        m_observedTouchIds.remove(event->id);
        m_railTouch = -1;
        m_railHoldTimer.stop();
        m_target->finishRailFromInput(m_railReady);
        m_railReady = false;
        return true;
    }
    if (event->id == m_tableTouch) {
        // Released before the target acts: an action that cancels workspace
        // input must find this contact already gone.
        m_observedTouchIds.remove(event->id);
        m_ownedTouchIds.remove(event->id);
        m_tableTouch = -1;
        if (m_touchId == event->id) resetTouch();
        m_target->releaseTableFromInput(m_tablePosition);
        return true;
    }
    if (event->id == m_notesTouch) {
        m_observedTouchIds.remove(event->id);
        releaseNotes(m_notesLast);
        return true;
    }
    reconcileNativeInteraction();
    m_observedTouchIds.remove(event->id);
    if (m_drainingTouchIds.remove(event->id)) return true;
    if (m_bottomCandidateId == event->id) m_bottomCandidateId = -1;
    if (m_sideCandidateId == event->id) m_sideCandidateId = -1;
    if (m_topCandidateId == event->id) {
        qInfo() << "Kadunce top-edge contact" << m_topCandidateStart << "lifted before it pulled"
                << TablePull << "down; it moved" << (m_topCandidateLast - m_topCandidateStart);
        m_topCandidateId = -1;
        m_topCandidateOwned = false;
    }
    if (m_launcherGuestNavigationTouchIds.remove(event->id)) {
        const QPointF start = m_guestOutsideTouchStarts.take(event->id);
        if (!m_guestOutsideMovedTouches.remove(event->id))
            m_target->tapBesideLauncherGuestFromInput(start);
        return true;
    }
    if (m_launcherGuestTouchIds.remove(event->id)) {
        return false;
    }
    if (!m_ownedTouchIds.remove(event->id)) {
        return false;
    }
    if (event->id != m_touchId) {
        return true;
    }
    if (m_holdSource == HoldSource::Touch
        && m_target->cardGrabActiveForInput()) {
        stopCardHold(HoldSource::Touch);
        if (!m_target->finishCardGrabOnOutput(m_touchCurrent)) {
            m_target->finishCardGrab(true);
        }
        m_touchCommitted = true;
    } else if (!m_touchCommitted) {
        finishTouchGesture();
    }
    if (m_bezelSpread.live) finishBezelSpread(false, event->time);
    resetTouch();
    return true;
}

bool WorkspaceInputRouter::touchCancel()
{
    const InputScope scope(m_target, QPointF(), InputReach::Cancel, 0);
    return routeTouchCancel();
}

bool WorkspaceInputRouter::routeTouchCancel()
{
    // A cancelled swipe takes the strip back to the card it started on.
    if (m_activeSwipe.live) {
        m_activeSwipe = {};
        m_target->settleActiveSlideFromInput();
    }
    if (m_railTouch >= 0) {
        m_railHoldTimer.stop(); m_railReady = false;
        m_observedTouchIds.remove(m_railTouch);
        m_railTouch = -1;
        m_target->finishRailFromInput(false);
    }
    if (m_notesTouch >= 0) {
        m_observedTouchIds.remove(m_notesTouch);
        cancelNotes();
    }
    // Cancellation belongs to the touch stream, not the pointer stream.
    // Let it continue to clients if any contact was forwarded to them.
    QSet<qint32> forwarded = m_observedTouchIds;
    forwarded.subtract(m_ownedTouchIds);
    forwarded.subtract(m_launcherGuestNavigationTouchIds);
    forwarded.subtract(m_drainingTouchIds);
    const bool owned = !m_ownedTouchIds.isEmpty()
        || !m_launcherGuestNavigationTouchIds.isEmpty() || !m_drainingTouchIds.isEmpty();
    m_drainingTouchIds.clear();
    m_observedTouchIds.clear();
    m_bottomCandidateId = -1;
    m_sideCandidateId = -1;
    m_topCandidateId = -1;
    m_topCandidateOwned = false;
    if (m_tableTouch >= 0) {
        m_tableTouch = -1;
        m_target->cancelTableFromInput();
    }
    m_launcherGuestTouchIds.clear();
    m_launcherGuestNavigationTouchIds.clear();
    m_guestOutsideTouchStarts.clear();
    m_guestOutsideMovedTouches.clear();
    if (m_stroke.source == HoldSource::Touch) cancelSpreadStroke();
    if (m_holdSource == HoldSource::Touch
        && m_target->cardGrabActiveForInput()) {
            m_target->finishCardGrab(false);
    }
    if (m_bezelSpread.live) finishBezelSpread(true, m_bezelSpread.lastTime);
    m_ownedTouchIds.clear();
    resetTouch();
    return owned && forwarded.isEmpty();
}

void WorkspaceInputRouter::forgetLiftedTouches(qint32 arriving)
{
    // A filter ahead of this one can take a contact's release, as a native
    // carry does. Without this, the router would count that finger as down
    // until the next cancellation and treat every later contact as a second.
    const auto down = m_target->touchesDownForInput();
    if (!down) return;
    QSet<qint32> held = m_observedTouchIds;
    held.unite(m_ownedTouchIds).unite(m_drainingTouchIds)
        .unite(m_launcherGuestTouchIds).unite(m_launcherGuestNavigationTouchIds);
    for (qint32 id : {m_touchId, m_railTouch, m_notesTouch, m_tableTouch,
                      m_bottomCandidateId, m_topCandidateId, m_sideCandidateId})
        if (id >= 0) held.insert(id);
    QSet<qint32> lifted = held;
    lifted.subtract(*down);
    // A new contact under an id still held means the old one lifted.
    if (held.contains(arriving)) lifted.insert(arriving);
    if (lifted.isEmpty()) return;
    qInfo() << "Kadunce forgets contacts" << lifted << "lifted where workspace input never saw them";
    const bool gesture = lifted.contains(m_touchId) || lifted.contains(m_railTouch)
        || lifted.contains(m_notesTouch) || lifted.contains(m_tableTouch);
    if (gesture || held == lifted) {
        (void)touchCancel();
        return;
    }
    for (qint32 id : std::as_const(lifted)) {
        m_observedTouchIds.remove(id);
        m_ownedTouchIds.remove(id);
        m_drainingTouchIds.remove(id);
        m_launcherGuestTouchIds.remove(id);
        m_launcherGuestNavigationTouchIds.remove(id);
        m_guestOutsideTouchStarts.remove(id);
        m_guestOutsideMovedTouches.remove(id);
        if (m_bottomCandidateId == id) m_bottomCandidateId = -1;
        if (m_sideCandidateId == id) m_sideCandidateId = -1;
        if (m_topCandidateId == id) {
            m_topCandidateId = -1;
            m_topCandidateOwned = false;
        }
    }
}

bool WorkspaceInputRouter::reconcileNativeInteraction()
{
    if (!m_target->nativeWindowInteractionForInput()) return false;
    m_bottomCandidateId = -1;
    m_sideCandidateId = -1;
    if (m_pointerPressed || m_touchId >= 0 || m_launcherGuestNavigationPointer || notesHeld()
        || !m_launcherGuestNavigationTouchIds.isEmpty()
        || m_holdSource != HoldSource::None) {
        cancelWorkspaceInteraction();
    }
    // KWin's native pointer transaction takes priority over a stale card drain.
    // Touch contacts already consumed by us still need their own inert release.
    m_drainingPointerButtons.clear();
    return true;
}

void WorkspaceInputRouter::cancelWorkspaceInteraction()
{
    m_railHoldTimer.stop(); m_railReady = false;
    if (m_railPointer) m_drainingPointerButtons.insert(Qt::LeftButton);
    if (m_railTouch >= 0) m_drainingTouchIds.insert(m_railTouch);
    m_railPointer = false;
    m_railTouch = -1;
    m_target->finishRailFromInput(false);
    if (m_notesPointer) m_drainingPointerButtons.insert(Qt::LeftButton);
    if (m_notesTouch >= 0) m_drainingTouchIds.insert(m_notesTouch);
    cancelNotes();
    const bool rollback = m_holdSource != HoldSource::None
        && m_target->cardGrabActiveForInput();
    m_drainingTouchIds.unite(m_ownedTouchIds);
    m_drainingTouchIds.unite(m_launcherGuestNavigationTouchIds);
    if (m_pointerPressed) m_drainingPointerButtons.insert(Qt::LeftButton);
    if (m_launcherGuestNavigationPointer)
        m_drainingPointerButtons.insert(m_guestPointerButton);
    m_pointerPressed = false;
    m_pointerActiveSide = 0;
    m_launcherGuestNavigationPointer = false;
    m_ownedTouchIds.clear();
    m_launcherGuestNavigationTouchIds.clear();
    m_guestOutsideTouchStarts.clear();
    m_guestOutsideMovedTouches.clear();
    m_bottomCandidateId = -1;
    m_sideCandidateId = -1;
    // A top-edge candidate is only watched, never claimed, so it outlives the
    // cancellation its own touch can cause by activating the window under it.
    // Table's contact drains like any other; Table itself decides what an
    // interrupted stroke leaves.
    if (m_tableTouch >= 0) m_drainingTouchIds.insert(m_tableTouch);
    m_tableTouch = -1;
    cancelSpreadStroke();
    // Clear ownership before calling the target, which may reenter lifecycle hooks.
    m_holdTimer.stop();
    m_holdSource = HoldSource::None;
    const auto bezel = m_bezelSpread;
    const qint32 bezelTouch = bezel.live && bezel.asking ? m_touchId : -1;
    // A swipe in the gap beside the Active card has the strip under the
    // finger. Its contact now drains unseen, so no lift will ever finish it:
    // it is settled here, or the strip stays wherever the finger left it.
    const bool swiping = m_activeSwipe.live;
    resetTouch();
    if (bezelTouch >= 0) {
        // Spread opening under the bezel swipe goes on following its finger.
        m_drainingTouchIds.remove(bezelTouch);
        m_ownedTouchIds.insert(bezelTouch);
        m_touchId = bezelTouch;
        m_touchMode = TouchMode::BottomEdge;
        m_touchCommitted = true;
        m_bezelSpread = bezel;
    }
    if (rollback) m_target->finishCardGrab(false);
    if (swiping) {
        qInfo() << "Kadunce swipe beside the Active card cancelled under the finger;"
                << "the strip springs back";
        m_target->settleActiveSlideFromInput();
    }
    // Forwarded panel, client and Tette contacts retain their original owner.
}

void WorkspaceInputRouter::moveNotes(const QPointF &position)
{
    m_notesLast = position;
    // Moved further than a tap before the hold came, the press is spent: it
    // neither taps nor carries, and the row stays where it is.
    if (QLineF(m_notesStart, position).length() > CardHoldMotion) {
        m_notesMoved = true;
        m_notesHoldTimer.stop();
    }
    m_target->moveNotesFromInput(position);
}

void WorkspaceInputRouter::releaseNotes(const QPointF &position)
{
    const bool still = !m_notesMoved && QLineF(m_notesStart, position).length() <= CardHoldMotion;
    m_notesPointer = false;
    m_notesTouch = -1;
    m_notesMoved = false;
    m_notesHoldTimer.stop();
    m_target->releaseNotesFromInput(position, still);
}

void WorkspaceInputRouter::cancelNotes()
{
    const bool held = notesHeld();
    m_notesPointer = false;
    m_notesTouch = -1;
    m_notesMoved = false;
    m_notesHoldTimer.stop();
    if (held) m_target->cancelNotesFromInput();
}

QPointF WorkspaceInputRouter::holdStart() const
{
    return m_holdSource == HoldSource::Pointer
        ? m_pointerStart : m_touchStart;
}

QPointF WorkspaceInputRouter::holdCurrent() const
{
    return m_holdSource == HoldSource::Pointer
        ? m_pointerCurrent : m_touchCurrent;
}

void WorkspaceInputRouter::startCardHold(HoldSource source,
                                         const QPointF &position)
{
    // A second device cannot take over an existing hold/grab transaction.
    if (m_holdSource != HoldSource::None && m_holdSource != source) {
        return;
    }
    const WorkspaceInputGeometry geometry = m_target->geometryForInput();
    // A hold picks up whichever card it is on, not only the centred one.
    if (!geometry.isValid() || !m_target->cardAtForInput(position)) {
        return;
    }
    m_holdSource = source;
    m_holdTimer.start();
}

void WorkspaceInputRouter::cancelMovedHold(const QPointF &start,
                                           const QPointF &current,
                                           HoldSource source)
{
    if (m_holdSource != source || m_target->cardGrabActiveForInput()) {
        return;
    }
    const QPointF delta = current - start;
    if (std::hypot(delta.x(), delta.y()) > CardHoldMotion) {
        stopCardHold(source);
    }
}

void WorkspaceInputRouter::stopCardHold(HoldSource source)
{
    if (m_holdSource == source) {
        m_holdTimer.stop();
        m_holdSource = HoldSource::None;
    }
}

WorkspaceInputRouter::TouchMode
WorkspaceInputRouter::touchModeAt(const QPointF &position) const
{
    const WorkspaceInputGeometry geometry = m_target->geometryForInput();
    if (!geometry.isValid()) {
        return TouchMode::None;
    }
    const WorkspacePresentation presentation =
        m_target->presentationForInput();
    // Each edge is the touched display's own, across as well as down. With
    // the keys up, the bottom is theirs.
    const auto display = touchEdgeDisplayAt(position, geometry.spreadEdges(), geometry.touchscreen);
    const bool atBottom = !m_target->inputPanelContainsForInput(position)
        && atTouchBottomEdge(position, display, BottomBezelWidth);
    const bool atTop = atTouchTopEdge(position, display, SystemEdgeWidth);
    if (atBottom) {
        return m_ownsSystemEdges
            ? TouchMode::BottomEdge : TouchMode::None;
    }
    // Off the Spread display only an edge is Kadunce's, and the gap beside a
    // card shown alone with a Stack; the rest of a touchscreen there is its
    // windows'.
    if (!m_target->isTabletPoint(position)) {
        const int side = m_target->stackSideForPoint(position);
        return side < 0 ? TouchMode::StackBefore : side > 0 ? TouchMode::StackAfter : TouchMode::None;
    }
    if (presentation == WorkspacePresentation::Spread && atTop) {
        return m_ownsSystemEdges
            ? TouchMode::TopEdge : TouchMode::None;
    }
    if (presentation == WorkspacePresentation::Inactive) {
        return TouchMode::None;
    }
    if (presentation == WorkspacePresentation::Spread) {
        return TouchMode::Spread;
    }
    const int side = m_target->activeSideForPoint(position);
    if (side < 0) {
        return TouchMode::ActiveLeft;
    }
    if (side > 0) {
        return TouchMode::ActiveRight;
    }
    return TouchMode::None;
}

void WorkspaceInputRouter::updateTouchGesture()
{
    const QPointF delta = m_touchCurrent - m_touchStart;
    const bool horizontal = std::abs(delta.x()) > std::abs(delta.y()) * 1.2;
    const bool vertical = std::abs(delta.y()) > std::abs(delta.x()) * 1.2;
    const int stackDirection = classifyStackGesture(
        m_touchStart.x(), m_touchStart.y(),
        m_touchCurrent.x(), m_touchCurrent.y(),
        m_touchMode == TouchMode::Spread
            && m_target->selectedStackContains(m_touchStart));
    if (stackDirection != 0) {
        m_target->pageStackFromInput(stackDirection);
        m_touchCommitted = true;
    } else if (m_touchMode == TouchMode::Spread
               && std::abs(delta.x()) > 58.0 && horizontal) {
        delta.x() < 0.0
            ? m_target->pageRightFromInput()
            : m_target->pageLeftFromInput();
        m_touchCommitted = true;
    } else if (m_touchMode == TouchMode::StackBefore
               && delta.x() > 30.0 && horizontal) {
        m_target->stepStackBesideFromInput(m_touchStart, -1);
        m_touchCommitted = true;
    } else if (m_touchMode == TouchMode::StackAfter
               && delta.x() < -30.0 && horizontal) {
        m_target->stepStackBesideFromInput(m_touchStart, 1);
        m_touchCommitted = true;
    } else if (m_touchMode == TouchMode::BottomEdge
               && delta.y() < -40.0 && vertical) {
        m_touchCommitted = true;
        beginBezelSpread(m_touchCurrent, std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now().time_since_epoch()));
    } else if (m_touchMode == TouchMode::TopEdge
               && delta.y() > TablePull && vertical) {
        // Spread's top edge pulls Table down too.
        m_touchCommitted = true;
        m_tableTouch = m_touchId;
        m_tablePosition = m_touchCurrent;
        m_target->beginTableFromInput(m_touchStart);
        m_target->moveTableFromInput(m_touchCurrent);
    }
}

void WorkspaceInputRouter::finishSpreadGesture(const QPointF &start,
                                                 const QPointF &end)
{
    const WorkspaceInputGeometry geometry = m_target->geometryForInput();
    if (!geometry.isValid()) {
        return;
    }
    // A stroke that never moved far enough to choose a direction is a tap.
    const QPointF travel = end - start;
    if (std::hypot(travel.x(), travel.y()) <= CardHoldMotion) {
        m_target->tapSpreadFromInput(end);
        return;
    }
    const int stackDirection = classifyStackGesture(
        start.x(), start.y(), end.x(), end.y(),
        m_target->selectedStackContains(start));
    if (stackDirection != 0) {
        m_target->pageStackFromInput(stackDirection);
        return;
    }
    const SpreadAction action = classifySpreadGesture(
        start.x(), start.y(), end.x(), end.y(),
        geometry.centerCard.x(), geometry.centerRightInclusive);
    if (action == SpreadAction::Previous) {
        m_target->pageLeftFromInput();
    } else if (action == SpreadAction::Next) {
        m_target->pageRightFromInput();
    } else if (action == SpreadAction::Activate) {
        m_target->activateSelectedFromInput();
    }
}

void WorkspaceInputRouter::finishTouchGesture()
{
    if (m_touchMode == TouchMode::Spread && m_stroke.live
        && m_stroke.source == HoldSource::Touch) {
        finishSpreadStroke(m_touchCurrent);
    } else if (m_touchMode == TouchMode::Spread) {
        finishSpreadGesture(m_touchStart, m_touchCurrent);
    } else if (m_touchMode == TouchMode::ActiveLeft || m_touchMode == TouchMode::ActiveRight) {
        // Let go: the strip goes on or springs back; a touch that never
        // swiped is a tap, the card before or after.
        const int side = m_touchMode == TouchMode::ActiveLeft ? -1 : 1;
        // The swipe is over before the target hears of it: a step it takes
        // cancels workspace input, which must not find the swipe still live
        // and spring the strip back under the step.
        const bool swiped = m_activeSwipe.live;
        const double speed = activeSwipeSpeed();
        m_activeSwipe = {};
        if (swiped)
            m_target->releaseActiveSlideFromInput(side, (m_touchCurrent - m_touchStart).x(), speed);
        else
            side < 0 ? m_target->pageLeftFromInput() : m_target->pageRightFromInput();
    } else if (m_touchMode == TouchMode::StackBefore) {
        m_target->stepStackBesideFromInput(m_touchStart, -1);
    } else if (m_touchMode == TouchMode::StackAfter) {
        m_target->stepStackBesideFromInput(m_touchStart, 1);
    }
}

double WorkspaceInputRouter::strokeTime()
{
    if (!m_strokeClock.isValid()) m_strokeClock.start();
    return m_strokeClock.nsecsElapsed() / 1.0e6;
}

void WorkspaceInputRouter::beginSpreadStroke(HoldSource source, const QPointF &position)
{
    m_stroke = {};
    m_stroke.live = true;
    m_stroke.source = source;
    m_stroke.start = position;
    m_stroke.velocity.add(strokeTime(), position.x(), position.y());
    // A finger that stops a coasting row has done all it meant to.
    m_stroke.caught = m_target->catchRowFromInput();
    if (!m_stroke.caught && m_target->rowStillForInput()) {
        startCardHold(source, position);
    }
}

void WorkspaceInputRouter::updateSpreadStroke(const QPointF &position)
{
    m_stroke.velocity.add(strokeTime(), position.x(), position.y());
    if (m_stroke.ignored) return;
    const QPointF delta = position - m_stroke.start;
    if (m_stroke.axis == StrokeAxis::Undecided) {
        const bool onCentredStack = !m_stroke.caught && m_target->rowStillForInput()
            && m_target->selectedStackContains(m_stroke.start);
        StrokeAxis axis = lockStroke(delta.x(), delta.y(), onCentredStack,
                                     m_stroke.velocity.speed().x);
        if (axis == StrokeAxis::Undecided) return;
        stopCardHold(m_stroke.source);
        m_stroke.lock = delta;
        bool began = false;
        if (axis == StrokeAxis::Scrub) {
            began = m_target->beginScrubFromInput();
            if (!began) axis = StrokeAxis::Row;
        }
        if (axis == StrokeAxis::Row) began = m_target->beginRowFromInput();
        if (axis == StrokeAxis::Lift) began = m_target->beginLiftFromInput(m_stroke.start);
        m_stroke.axis = axis;
        if (!began) {
            m_stroke.ignored = true;
            return;
        }
    }
    const QPointF travel = delta - m_stroke.lock;
    switch (m_stroke.axis) {
    case StrokeAxis::Row: m_target->updateRowFromInput(travel.x()); break;
    case StrokeAxis::Scrub: m_target->updateScrubFromInput(travel.x()); break;
    case StrokeAxis::Lift: m_target->updateLiftFromInput(travel.y()); break;
    case StrokeAxis::Undecided: break;
    }
}

void WorkspaceInputRouter::finishSpreadStroke(const QPointF &position)
{
    m_stroke.velocity.add(strokeTime(), position.x(), position.y());
    const StrokeVelocity::Speed speed = m_stroke.velocity.speed();
    // Clear first: finishing can close a window, which cancels input.
    const StrokeState stroke = m_stroke;
    m_stroke = {};
    if (stroke.ignored) {
        if (stroke.caught) m_target->settleRowFromInput();
        return;
    }
    switch (stroke.axis) {
    case StrokeAxis::Row: m_target->finishRowFromInput(speed.x); break;
    case StrokeAxis::Scrub: m_target->finishScrubFromInput(); break;
    case StrokeAxis::Lift:
        m_target->finishLiftFromInput(speed.y);
        if (stroke.caught) m_target->settleRowFromInput();
        break;
    case StrokeAxis::Undecided:
        if (stroke.caught) m_target->settleRowFromInput();
        else finishSpreadGesture(stroke.start, position);
        break;
    }
}

void WorkspaceInputRouter::cancelSpreadStroke()
{
    if (!m_stroke.live) return;
    const bool moving = m_stroke.caught || (!m_stroke.ignored
        && m_stroke.axis != StrokeAxis::Undecided);
    m_stroke = {};
    if (moving) m_target->cancelStrokeFromInput();
}

void WorkspaceInputRouter::resetTouch()
{
    if (m_holdSource == HoldSource::Touch) {
        }
    stopCardHold(HoldSource::Touch);
    m_touchId = -1;
    m_touchCommitted = false;
    m_touchMode = TouchMode::None;
    m_touchStart = {};
    m_touchCurrent = {};
    m_bezelSpread = {};
    m_activeSwipe = {};
}

void WorkspaceInputRouter::beginBezelSpread(const QPointF &position, std::chrono::microseconds time)
{
    m_bezelSpread = {true, position, position, time, 0.0, true};
    m_target->beginBezelSpreadFromInput();
    m_bezelSpread.asking = false;
}

void WorkspaceInputRouter::followBezelSpread(const QPointF &position, std::chrono::microseconds time)
{
    auto &swipe = m_bezelSpread;
    const double ms = std::chrono::duration<double, std::milli>(time - swipe.lastTime).count();
    if (ms > 0.0) {
        // Smoothed, so one uneven sample neither makes nor breaks a flick.
        const double speed = (swipe.last.y() - position.y()) / ms;
        swipe.speed = swipe.speed * 0.4 + speed * 0.6;
        swipe.last = position;
        swipe.lastTime = time;
    }
    swipe.asking = true;
    m_target->followBezelSpreadFromInput(std::max(0.0, swipe.from.y() - position.y()));
    m_bezelSpread.asking = false;
}

void WorkspaceInputRouter::finishBezelSpread(bool cancelled, std::chrono::microseconds time)
{
    auto &swipe = m_bezelSpread;
    const double speed = time - swipe.lastTime > BezelStillAfter ? 0.0 : swipe.speed;
    const double rise = std::max(0.0, swipe.from.y() - swipe.last.y());
    swipe = {};
    m_target->finishBezelSpreadFromInput(rise, speed, cancelled);
}

} // namespace Kadunce
