/* SPDX-License-Identifier: GPL-2.0-or-later */

// INPUT.md § Active card: a window an application opens under a finger still
// pulling, as a tab pulled out of its strip, follows that finger as a window
// carried by its title bar does, and settles where the finger lets go.
#include "EffectInternal.h"
#include <options.h>
#include <window.h>

namespace Kadunce
{

namespace
{
// A tap that opens a window travels less than this; a pull travels more.
constexpr double PullDistance = 40.0;
// A window ready this long after its finger last moved was not pulled out.
constexpr qint64 PullFreshMs = 1500;
// Where the finger holds the window: across a quarter of its width, at most
// this far, and this far down, in its own tab row.
constexpr double GrabAcrossMax = 200.0;
constexpr double GrabDown = 20.0;
// The contact a carry under the pointer stands for, which no finger has.
constexpr qint32 PointerContact = -2;
// A window asked to be carried may open this long before the ask, or after.
constexpr qint64 AskBeforeMs = 300;
constexpr qint64 AskAfterMs = 1500;

QString touchUnderName(const QPointF &point)
{
    const KWin::Window *window = KWin::input() ? KWin::input()->findToplevel(point) : nullptr;
    return window && window->effectWindow() ? logNameOf(window->effectWindow()) : QStringLiteral("nothing");
}

QString touchUnderApplication(const QPointF &point)
{
    const KWin::Window *window = KWin::input() ? KWin::input()->findToplevel(point) : nullptr;
    return window && window->effectWindow() ? applicationIdentity(window->effectWindow()) : QString();
}

} // namespace

void Effect::watchTouchCarry()
{
    if (!m_touchWitness) return;
    m_touchWitness->describeUnder = [](const QPointF &at) { return touchUnderName(at); };
    m_touchWitness->applicationAt = [](const QPointF &at) { return touchUnderApplication(at); };
    m_touchWitness->onLift = [this](qint32 id) { touchCarryLifted(id); };
}

bool Effect::carryOpenedUnderFinger(KWin::EffectWindow *window, const std::function<void()> &admit, qint64 openedAt)
{
    if (!window || !window->window() || !window->isNormalWindow()
        || window->isModal() || window->transientFor()) return false;
    // Settings may have a pulled-out tab open as any new window does.
    if (cardTuning().pulledOutTab == CardTuning::PulledOut::None) return false;
    // A tab its application tore off and asked Cards to carry.
    if (carryAskedFor(window, admit)) return true;
    const QString application = applicationIdentity(window);
    // A window its application opens while the left button holds that
    // application's window in use, as a tab dragged out of its strip by the
    // mouse, follows the pointer as a window carried by its title bar does.
    KWin::EffectWindow *inUse = KWin::effects->activeWindow();
    if (KWin::input() && (KWin::input()->qtButtonStates() & Qt::LeftButton) && inUse && inUse != window
        && !inUse->isDeleted() && applicationIdentity(inUse) == application
        && (!m_touchWitness || m_touchWitness->contacts().isEmpty()))
        return carryUnder(window, inUse, PointerContact, KWin::effects->cursorPos(), admit);
    if (!m_touchWitness) return false;
    const auto pulled = [&](const TouchWitness::Contact &contact, qint64 quiet) {
        return contact.application == application && contact.travelled > PullDistance
            && quiet >= 0 && quiet <= PullFreshMs;
    };
    const auto &contacts = m_touchWitness->contacts();
    if (contacts.isEmpty()) {
        // The finger lifted before the window was ready: let go at an edge it
        // goes there, as a dock drop does; anywhere else it is a pane beside
        // the window it was pulled from.
        const TouchWitness::Contact &lifted = m_touchWitness->lifted();
        const qint64 since = m_touchWitness->sinceLift();
        // Only a window that opened while the finger was still down: one
        // opened after a drag ended was not pulled out by it.
        if (!pulled(lifted, TouchWitness::now() - lifted.lastMoved) || since > PullFreshMs
            || openedAt > TouchWitness::now() - since) return false;
        qInfo().noquote() << "Kadunce" << Revision << "contact lifted" << since << "ms before"
                          << logNameOf(window) << "was ready; places it at the lift point" << lifted.last;
        const QPointer<KWin::EffectWindow> source = lifted.window ? lifted.window->effectWindow() : nullptr;
        admitWithoutCarry(window, admit);
        const PlacementAim aim = placementAimAt(lifted.last);
        const bool edge = aim.kind == PlacementAimKind::Left || aim.kind == PlacementAimKind::Right
            || aim.kind == PlacementAimKind::Top || aim.kind == PlacementAimKind::Display;
        if (edge) (void)placeWindow(window, aim, lifted.last);
        else (void)settlePulledOut(window, source, lifted.last);
        return true;
    }
    if (contacts.size() != 1) return false;
    const TouchWitness::Contact &contact = contacts.cbegin().value();
    if (!pulled(contact, TouchWitness::now() - contact.lastMoved)) return false;
    const QPointF point = KWin::input()->touch() ? KWin::input()->touch()->position() : contact.last;
    return carryUnder(window, contact.window ? contact.window->effectWindow() : nullptr, contact.id, point, admit);
}

bool Effect::carryOpenedWindow(const QString &token, uint pid, const QString &appId, double grabX, double grabY)
{
    // Open to any caller, as a claim is: it carries only a window the named
    // process opens within moments, and only while the left button is down.
    qInfo().noquote() << "Kadunce" << Revision << "carry asked for" << token << "by pid" << pid << appId;
    KWin::EffectWindow *inUse = KWin::effects->activeWindow();
    m_carryAsk = {token, appId, pid, QPointF(grabX, grabY), steadyMs(),
                  inUse && inUse->window() && inUse->window()->pid() == pid ? inUse : nullptr};
    // The window may have opened a moment before the ask came.
    for (const Opening &opening : std::as_const(m_opening)) {
        KWin::EffectWindow *window = opening.window;
        if (!window || window->isDeleted() || opening.since.elapsed() > AskBeforeMs || !window->window()
            || window->window()->pid() != pid) continue;
        if (carryAskedFor(window, nullptr)) return true;
    }
    const QString asked = token;
    QTimer::singleShot(AskAfterMs, this, [this, asked] {
        if (m_carryAsk.token != asked) return;
        qInfo().noquote() << "Kadunce" << Revision << "no window came for" << asked;
        m_carryAsk = {};
    });
    return true;
}

bool Effect::carryActiveWindow(const QString &token, uint pid, const QString &appId, double grabX, double grabY)
{
    // A window with one tab is dragged by it whole: carried as its title bar
    // would be, with the placement map. Open to any caller, as the claim is:
    // only that process's window, and only while the left button is down.
    KWin::EffectWindow *window = KWin::effects->activeWindow();
    if (!window || !window->window() || window->window()->pid() != pid) {
        window = nullptr;
        const QPointF at = KWin::effects->cursorPos();
        const auto stacking = KWin::effects->stackingOrder();
        for (auto it = stacking.crbegin(); it != stacking.crend(); ++it)
            if ((*it)->window() && (*it)->window()->pid() == pid && (*it)->isOnCurrentDesktop()
                && !(*it)->isMinimized() && (*it)->frameGeometry().contains(at)) { window = *it; break; }
    }
    const char *refused = !window ? "no window of that process is under the pointer"
        : !KWin::input() || !(KWin::input()->qtButtonStates() & Qt::LeftButton) ? "the button was already up"
        : nullptr;
    if (refused) {
        qInfo().noquote() << "Kadunce" << Revision << "carry of the active window asked for" << token << "by pid"
                          << pid << appId << "; none, as" << refused;
        return false;
    }
    // A move KWin already runs for it, begun from its tab row, is the carry.
    const bool already = window->isUserMove();
    const bool moving = already
        || window->window()->performMousePressCommand(KWin::Options::MouseMove, KWin::effects->cursorPos());
    // A move Kadunce began under the held button is proven by it, as a title
    // bar's press proves one, so it carries with its edges and the map.
    if (moving && !already && m_carryRuntime) (void)m_carryRuntime->observer.identifyMovedUnderPointer(window->window());
    qInfo().noquote() << "Kadunce" << Revision << (moving ? "carries" : "could not carry") << logNameOf(window)
                      << "whole for" << token << "grabbed at" << QPointF(grabX, grabY);
    return moving;
}

bool Effect::carryAskedFor(KWin::EffectWindow *window, const std::function<void()> &admit)
{
    if (m_carryAsk.token.isEmpty() || !window || !window->window() || window->window()->pid() != m_carryAsk.pid
        || steadyMs() - m_carryAsk.at > AskAfterMs) return false;
    const QString token = std::exchange(m_carryAsk.token, QString());
    if (cardTuning().pulledOutTab == CardTuning::PulledOut::None) {
        qInfo().noquote() << "Kadunce" << Revision << "opens" << logNameOf(window) << "for" << token
                          << "as any window; Settings carries no pulled-out tab";
        return false;
    }
    if (!KWin::input() || !(KWin::input()->qtButtonStates() & Qt::LeftButton)) {
        qInfo().noquote() << "Kadunce" << Revision << "opens" << logNameOf(window) << "for" << token
                          << "as any window; the button was already up";
        return false;
    }
    qInfo().noquote() << "Kadunce" << Revision << "carries" << logNameOf(window) << "for" << token;
    // One already taken in, as a card or a pane, is carried as its title bar
    // would be; one still opening is admitted where it is let go.
    return carryUnder(window, m_carryAsk.source, PointerContact, KWin::effects->cursorPos(),
                      admit ? admit : std::function<void()>([] {}), m_carryAsk.grab);
}

bool Effect::carryUnder(KWin::EffectWindow *window, KWin::EffectWindow *source, qint32 contact,
                        QPointF point, const std::function<void()> &admit, std::optional<QPointF> given)
{
    KWin::Window *client = window->window();
    // A window wider than half its display arrives at half the display's
    // width, at its own proportions, so it does not cover everything.
    QSizeF size = client->frameGeometry().size();
    if (KWin::LogicalOutput *display = window->screen()) {
        const double half = display->geometry().width() / 2.0;
        if (size.width() > half && size.width() > 0)
            size = QSizeF(half, size.height() * half / size.width());
    }
    const QPointF grab = given ? *given : QPointF(std::min(size.width() / 4.0, GrabAcrossMax), GrabDown);
    client->moveResize(KWin::RectF(point - grab, size));
    m_touchCarry.window = window;
    m_touchCarry.source = source;
    m_touchCarry.contact = contact;
    m_touchCarry.admit = admit;
    const QString under = contact == PointerContact ? QStringLiteral("the pointer")
                                                    : QStringLiteral("contact %1").arg(contact);
    if (!client->performMousePressCommand(KWin::Options::MouseMove, point) && !window->isUserMove()) {
        qInfo().noquote() << "Kadunce" << Revision << "could not carry" << logNameOf(window)
                          << "under" << under << "; admits it as opened";
        m_touchCarry.window.clear();
        m_touchCarry.admit = nullptr;
        return false;
    }
    // KWin moves it; Kadunce's carry takes it as it takes a title bar's drag.
    // Under the pointer it is let go when KWin's move ends, or, once Cards
    // took that move over as its carry, when the carry ends.
    if (contact == PointerContact) {
        auto finish = std::make_shared<QMetaObject::Connection>();
        *finish = connect(window, &KWin::EffectWindow::windowFinishUserMovedResized, this,
            [this, finish](KWin::EffectWindow *moved) {
                disconnect(*finish);
                if (m_carryRuntime && moved->window() && m_carryRuntime->handoff.ownsNativeFinish(moved->window()))
                    return;
                touchCarryLifted(PointerContact);
            });
    }
    // The one contact or button down proves the move, as a title bar's press
    // does, so the carry shows its edges and the placement map.
    const bool proven = m_carryRuntime
        && (contact == PointerContact ? m_carryRuntime->observer.identifyMovedUnderPointer(client)
                                      : m_carryRuntime->observer.identifyOpenedUnderContact(client, contact));
    qInfo().noquote() << "Kadunce" << Revision << "carries" << logNameOf(window) << "under" << under
                      << (proven ? "with its edges" : "without its edges")
                      << "at" << point << "size" << size;
    return true;
}

void Effect::pointerCarryEnded(KWin::EffectWindow *window)
{
    if (window && m_touchCarry.contact == PointerContact && m_touchCarry.window == window)
        touchCarryLifted(PointerContact);
}

void Effect::admitWithoutCarry(KWin::EffectWindow *window, const std::function<void()> &admit)
{
    m_touchCarry.passed = window;
    admit();
    m_touchCarry.passed.clear();
}

void Effect::touchCarryLifted(qint32 id)
{
    if (!m_touchCarry.window || id != m_touchCarry.contact) return;
    // The carry's own finish places it at an edge, on a card or on another
    // display; let go where nothing takes it, it is a pane beside the window
    // it was pulled from.
    const QPointer<KWin::EffectWindow> window = m_touchCarry.window;
    const QPointer<KWin::EffectWindow> source = std::exchange(m_touchCarry.source, nullptr);
    const QPointF lift = id == PointerContact ? KWin::effects->cursorPos()
        : m_touchWitness ? m_touchWitness->lifted().last : QPointF();
    m_touchCarry.window.clear();
    m_touchCarry.contact = -1;
    auto admit = std::exchange(m_touchCarry.admit, nullptr);
    QTimer::singleShot(400, this, [this, window, source, lift, admit] {
        if (!window || window->isDeleted() || window->isUserMove() || !admit) return;
        SessionScope scope(this, m_scopedSession, stageKeyOf(window));
        if (m_desktopStage->managesWindow(window) || m_cardStage->liveCardIndex(window) >= 0) {
            qInfo().noquote() << "Kadunce" << Revision << "carried" << logNameOf(window) << "settled where it was let go";
            return;
        }
        qInfo().noquote() << "Kadunce" << Revision << "carried" << logNameOf(window)
                          << "was let go where nothing took it";
        admitWithoutCarry(window, admit);
        (void)settlePulledOut(window, source, lift);
    });
}

bool Effect::settlePulledOut(KWin::EffectWindow *window, KWin::EffectWindow *source, QPointF lift)
{
    if (cardTuning().pulledOutTab != CardTuning::PulledOut::Stack) return pairCarriedWithSource(window, source, lift);
    // Settings may have it join its source as a Stack, in front of it.
    if (!window || window->isDeleted() || !source || source->isDeleted() || source == window
        || source->isMinimized() || !source->isOnCurrentDesktop()) return false;
    SessionScope scope(this, m_scopedSession, stageKeyOf(source));
    bool stacked = false;
    if (m_desktopStage->managesWindow(source) && m_desktopStage->managesWindow(window))
        stacked = stackPaneOnto(window, source);
    else if (m_cardStage->liveCardIndex(source) >= 0 && m_cardStage->liveCardIndex(window) >= 0)
        stacked = m_cardStage->stackCardOnto(window, source);
    if (stacked) {
        observeCardOwnership();
        KWin::effects->activateWindow(window);
    }
    qInfo().noquote() << "Kadunce" << Revision << (stacked ? "stacks" : "could not stack") << "carried"
                      << logNameOf(window) << "in front of its source" << logNameOf(source);
    return stacked;
}

bool Effect::pairCarriedWithSource(KWin::EffectWindow *window, KWin::EffectWindow *source, QPointF lift)
{
    // A tab is pulled out to see more at once, so it stands
    // beside its source, on the side it was let go: with the Active card as a
    // pair, or in the source's layout as a pick from Spread joins it.
    KWin::LogicalOutput *display = window ? window->screen() : nullptr;
    // §3, §5: only with an awake card or pane on the display let go on, in
    // this workspace; else it stays as it was admitted, the Active card.
    if (!window || window->isDeleted() || !source || source->isDeleted() || source == window || !display
        || source->screen() != display || !QRectF(display->geometry()).contains(lift)
        || source->isMinimized() || !source->isOnCurrentDesktop()) return false;
    SessionScope scope(this, m_scopedSession, stageKeyFor(display));
    const bool right = lift.x() >= QRectF(display->geometry()).center().x();
    bool paired = false;
    if (m_desktopStage->managesWindow(source)) {
        // Opened on a display showing the source's layout, the layout took it
        // as it opened (§8); else it joins as a pick does.
        paired = m_desktopStage->managesWindow(window)
            || (playPickedCardIntoLayout(window) && m_desktopStage->managesWindow(window));
    } else if (m_cardStage->liveCardIndex(source) >= 0 && m_cardStage->liveCardIndex(window) >= 0) {
        paired = pairCardsIntoBento(display, window, source,
            BentoSidePlacement{right, true, connectedOutputForDesktopStage(display), false});
        if (paired) KWin::effects->activateWindow(window);
    }
    qInfo().noquote() << "Kadunce" << Revision << (paired ? "pairs" : "could not pair") << "carried"
                      << logNameOf(window) << "with its source" << logNameOf(source) << "on the"
                      << (right ? "right" : "left");
    return paired;
}

} // namespace Kadunce
