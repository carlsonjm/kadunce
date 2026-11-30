/* SPDX-License-Identifier: GPL-2.0-or-later */

// INPUT.md § Active card: a window an application opens under a finger still
// pulling, as a tab pulled out of its strip, follows that finger as a window
// carried by its title bar does, and settles where the finger lets go.
#include "EffectInternal.h"
#include "PictureProbe.h"
#include <options.h>
#include <wayland/seat.h>
#include <wayland/surface.h>
#include <wayland_server.h>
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
// A pulled-out tab is carried as a card this share of its display's width,
// between these widths, at its window's own proportions.
constexpr double CardShare = 0.2;
constexpr double CardNarrowest = 280.0;
constexpr double CardWidest = 420.0;
// The card grows out of the tab it was: from about a tab's size, its bar
// first, to the whole card in this long.
constexpr double PopFromShare = 0.5;
constexpr double PopFromHeight = 26.0;
constexpr int PopMs = 180;
// Until its page is drawn, the card is not drawn (the browser's piece of the
// tab stands under the pointer); at the longest this long.
constexpr int PopWaitMs = 500;
// Whether its page is drawn is read from the window's own picture, drawn this
// small: an application's first pictures of a new window are empty, whatever
// it says. A row of the picture with more than one colour in it is drawn; a
// page is in the picture when this share of its rows are, and a window with
// fewer (its bar alone, over an empty page) grows this long after the first.
constexpr int ProbeAcross = 64;
constexpr int ProbeDownMost = 96;
constexpr double ProbePageShare = 0.3;
constexpr int ProbeBarAloneRows = 3;
constexpr int ProbeBarAloneMs = 150;
// Where the application cannot draw its tab's piece, outside its own window,
// the card's bar stands under the pointer instead, this round at its corners.
constexpr float BarRadius = 8.0F;

// The card a window of this size is carried as on a display, and how much
// smaller than the window it is.
struct CardFit { QSizeF size; double scale = 1.0; };
CardFit cardFit(QSizeF window, const KWin::LogicalOutput *display)
{
    // A narrow window's card is held to three quarters as tall as the
    // widest card is wide, so no card stands taller than it is wide.
    const double width = std::clamp(display->geometry().width() * CardShare, CardNarrowest, CardWidest);
    const double scale = std::min({1.0, width / window.width(), width * 0.75 / window.height()});
    return {window * scale, scale};
}
// A window wider than half its display arrives at half the display's width,
// at its own proportions, so it does not cover everything.
QSizeF arrivalSize(QSizeF size, const KWin::LogicalOutput *display)
{
    const double half = display ? display->geometry().width() / 2.0 : 0.0;
    return display && size.width() > half && size.width() > 0 ? QSizeF(half, size.height() * half / size.width()) : size;
}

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
    (void)endDragOf(pid, "its application asks for a window to be carried instead");
    KWin::EffectWindow *inUse = KWin::effects->activeWindow();
    m_carryAsk = {token, appId, pid, QPointF(grabX, grabY), steadyMs(),
                  inUse && inUse->window() && inUse->window()->pid() == pid ? inUse : nullptr};
    // The window may have opened a moment before the ask came.
    for (const Opening &opening : std::as_const(m_opening)) {
        KWin::EffectWindow *window = opening.window;
        // Never the window the tab is pulled from, nor one long taken in.
        if (!window || window->isDeleted() || opening.since.elapsed() > AskBeforeMs || !window->window()
            || window->window()->pid() != pid || window == inUse || m_desktopStage->managesWindow(window)
            || m_cardStage->liveCardIndex(window) >= 0) continue;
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
    (void)endDragOf(pid, "its application asks for its window to be carried instead");
    // A move KWin already runs for it, begun from its tab row, is the carry.
    const bool moving = window->isUserMove()
        || window->window()->performMousePressCommand(KWin::Options::MouseMove, KWin::effects->cursorPos());
    // The held button proves a move begun here, so its edges show at once.
    const bool proven = moving && m_carryRuntime && m_carryRuntime->adoptUnderHeldButton(window->window());
    qInfo().noquote() << "Kadunce" << Revision << (moving ? "carries" : "could not carry") << logNameOf(window)
                      << "whole for" << token << "grabbed at" << QPointF(grabX, grabY)
                      << (proven ? "with its edges" : "without its edges");
    return moving;
}

bool Effect::carryAskedFor(KWin::EffectWindow *window, const std::function<void()> &admit)
{
    // Only a window proper: a tooltip or a preview its application pops up
    // over the tab in hand is not the window asked for, and leaves the ask be.
    if (m_carryAsk.token.isEmpty() || !window || !window->window() || window->window()->pid() != m_carryAsk.pid
        || steadyMs() - m_carryAsk.at > AskAfterMs || !window->isNormalWindow() || window->isModal()
        || window->transientFor()) return false;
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
    const bool carried = carryUnder(window, m_carryAsk.source, PointerContact, KWin::effects->cursorPos(),
                                    admit ? admit : std::function<void()>([] {}), m_carryAsk.grab);
    // Drawn as a card, it grows when its application says its page is drawn.
    if (carried && m_carryCardSize && m_carriedWindow == window) m_carryCardToken = token;
    return carried;
}

bool Effect::endDragOf(uint pid, const char *why)
{
    // A drag the asking application began with the held button would keep
    // every later press and motion once a carry takes that button's release.
    // Only its own drag is ended; another application's is left alone.
    auto *seat = KWin::waylandServer() ? KWin::waylandServer()->seat() : nullptr;
    if (!seat || !seat->isDragPointer()) return false;
    auto *surface = seat->dragSurface();
    const KWin::Window *origin = surface ? KWin::waylandServer()->findWindow(surface->mainSurface()) : nullptr;
    if (origin && origin->pid() != pid_t(pid)) {
        qInfo().noquote() << "Kadunce" << Revision << "leaves a drag of another application alone";
        return false;
    }
    qInfo().noquote() << "Kadunce" << Revision << "ends the drag of pid" << pid << "as" << why;
    seat->cancelDrag();
    return true;
}

bool Effect::carryUnder(KWin::EffectWindow *window, KWin::EffectWindow *source, qint32 contact,
                        QPointF point, const std::function<void()> &admit, std::optional<QPointF> given)
{
    KWin::Window *client = window->window();
    const bool pointer = contact == PointerContact;
    // No carry under a pointer while a drag still holds the seat: the drag
    // would take the motion and the release the carry needs.
    if (pointer && KWin::waylandServer() && KWin::waylandServer()->seat()
        && KWin::waylandServer()->seat()->isDragPointer()
        && !endDragOf(client->pid(), "its window is carried instead")) {
        qInfo().noquote() << "Kadunce" << Revision << "could not carry" << logNameOf(window)
                          << "under the pointer while another drag holds it; admits it as opened";
        return false;
    }
    KWin::LogicalOutput *display = window->screen();
    const QSizeF size = arrivalSize(client->frameGeometry().size(), display);
    QPointF grab = given ? *given : QPointF(std::min(size.width() / 4.0, GrabAcrossMax), GrabDown);
    // Under the pointer it is drawn as a small card, held by its own bar:
    // its window stands with that card's corner on its own, so the picture
    // drawn smaller keeps the pointer where it holds it.
    std::optional<QSizeF> card;
    if (pointer && display && size.width() > 0) {
        const CardFit fit = cardFit(size, display);
        card = fit.size;
        grab *= fit.scale;
    }
    client->moveResize(KWin::RectF(point - grab, size));
    m_touchCarry.window = window;
    m_touchCarry.source = source;
    m_touchCarry.contact = contact;
    m_touchCarry.admit = admit;
    m_touchCarry.adopted = false;
    const QString under = pointer ? QStringLiteral("the pointer") : QStringLiteral("contact %1").arg(contact);
    if (!client->performMousePressCommand(KWin::Options::MouseMove, point) && !window->isUserMove()) {
        qInfo().noquote() << "Kadunce" << Revision << "could not carry" << logNameOf(window)
                          << "under" << under << "; admits it as opened";
        m_touchCarry.window.clear();
        m_touchCarry.admit = nullptr;
        return false;
    }
    // The one contact or button down proves the move Kadunce began, as a
    // title bar's press proves a drag, so the carry shows its edges and
    // where it would land. Under the pointer the carry is taken at once and
    // ends when the carry does; left to KWin, it ends when KWin's move does.
    bool proven = false;
    if (pointer) {
        proven = m_carryRuntime && m_carryRuntime->adoptUnderHeldButton(client) && m_carriedWindow == window;
        m_touchCarry.adopted = proven;
        if (proven) {
            m_carryCardSize = card;
            m_carryCardGrab = grab;
            // It stays the bar it starts as until its application says the
            // page in it is drawn (carryCardReady), or a moment at most.
            m_carryCardPop.invalidate(); m_carryCardBar.invalidate(); m_carryCardSeen = false;
            m_carryCardHeld.start();
            const QPointer<KWin::EffectWindow> held(window);
            QTimer::singleShot(PopWaitMs, this, [this, held] {
                if (held && held == m_carriedWindow && m_carryCardHeld.isValid() && !m_carryCardPop.isValid()) {
                    qInfo().noquote() << "Kadunce" << Revision << "grows the card of" << logNameOf(held)
                                      << "with no word its page is drawn";
                    m_carryCardPop.start();
                    KWin::effects->addRepaintFull();
                }
            });
            m_carryDrawn = carriedPose();
            KWin::effects->addRepaintFull();
        } else if (!window->isUserMove()) {
            // Taking the carry ended KWin's move and did not hold: no carry.
            qInfo().noquote() << "Kadunce" << Revision << "could not hold" << logNameOf(window)
                              << "under the pointer; admits it as opened";
            m_touchCarry.window.clear();
            m_touchCarry.admit = nullptr;
            return false;
        } else {
            connect(window, &KWin::EffectWindow::windowFinishUserMovedResized, this,
                [this](KWin::EffectWindow *moved) {
                    if (m_touchCarry.window == moved && !m_touchCarry.adopted) touchCarryLifted(PointerContact);
                }, Qt::SingleShotConnection);
        }
    } else {
        proven = m_carryRuntime && m_carryRuntime->observer.identifyOpenedUnderContact(client, contact);
    }
    qInfo().noquote() << "Kadunce" << Revision << "carries" << logNameOf(window) << "under" << under
                      << (proven ? "with its edges" : "without its edges")
                      << "at" << point << "size" << size
                      << (proven && card ? QStringLiteral("drawn as a card %1x%2").arg(qRound(card->width())).arg(qRound(card->height())) : QString());
    return true;
}

bool Effect::carryCardReady(const QString &token)
{
    // Its application says the page in the carried card is drawn. The card
    // grows by what its window's picture shows (probeCarryCard), which this
    // word runs ahead of; it is recorded beside that.
    if (token.isEmpty() || token != m_carryCardToken || !m_carryCardSize || !m_carryCardHeld.isValid()) return false;
    qInfo().noquote() << "Kadunce" << Revision << "hears the page is drawn for" << token << m_carryCardHeld.elapsed()
                      << "ms after its card was taken," << (m_carryCardPop.isValid() ? "the card growing already" : "the card not yet grown");
    return true;
}

void Effect::probeCarryCard()
{
    KWin::EffectWindow *window = m_carriedWindow.data();
    // It is read again with every frame until the card grows, and the bar
    // that stands for it meanwhile follows the pointer.
    if (carryCardWaiting() || !m_carryAsk.token.isEmpty()) KWin::effects->addRepaintFull();
    if (!window || window->isDeleted() || !carryCardWaiting() || !KWin::effects->isOpenGLCompositing()) return;
    KWin::EffectWindow *before = std::exchange(m_capturingHeld, window);
    const PictureProbe probe = PictureProbe::read(window, ProbeAcross, ProbeDownMost,
        [&](const KWin::RenderTarget &target, const KWin::RenderViewport &viewport) {
            KWin::WindowPaintData data;
            data.setOpacity(1.0);
            (void)painted([&] { return KWin::effects->drawWindow(target, viewport, window,
                PAINT_WINDOW_TRANSFORMED | PAINT_WINDOW_TRANSLUCENT, KWin::Region::infinite(), data); });
        });
    m_capturingHeld = before;
    if (probe.rows <= 0) return;
    const int drawn = probe.drawn;
    if (drawn > 0 && !m_carryCardSeen) {
        m_carryCardSeen = true;
        qInfo().noquote() << "Kadunce" << Revision << "sees the first picture of" << logNameOf(window) << "with"
                          << drawn << "of" << probe.rows << "rows drawn," << m_carryCardHeld.elapsed() << "ms after its card was taken";
    }
    // An empty first picture has a line or so in it; a bar has more.
    if (drawn >= ProbeBarAloneRows && !m_carryCardBar.isValid()) m_carryCardBar.start();
    const bool page = drawn >= int(std::ceil(probe.rows * ProbePageShare));
    if (!page && !(m_carryCardBar.isValid() && m_carryCardBar.elapsed() >= ProbeBarAloneMs)) return;
    qInfo().noquote() << "Kadunce" << Revision << "grows the card of" << logNameOf(window)
                      << (page ? "as its page is in its picture," : "with its bar alone in its picture,")
                      << drawn << "of" << probe.rows << "rows drawn," << m_carryCardHeld.elapsed() << "ms after it was taken";
    m_carryCardPop.start();
}

std::optional<QRectF> Effect::carryBarOn(KWin::LogicalOutput *screen) const
{
    // From the ask until the card grows, the tab's piece is its application's
    // to draw, and only inside its own window. With the pointer outside that
    // window, the card's bar stands under it, where and as wide as the card
    // will begin: never nothing in hand.
    const bool waiting = carryCardWaiting();
    const bool asked = !waiting && !m_carryAsk.token.isEmpty() && steadyMs() - m_carryAsk.at <= AskAfterMs
        && KWin::input() && (KWin::input()->qtButtonStates() & Qt::LeftButton);
    if (!screen || (!asked && !waiting)) return std::nullopt;
    const QPointF at = KWin::effects->cursorPos();
    KWin::EffectWindow *source = waiting ? m_touchCarry.source.data() : m_carryAsk.source.data();
    if (!QRectF(screen->geometry()).contains(at) || !source || source->isDeleted()
        || QRectF(source->frameGeometry()).contains(at)) return std::nullopt;
    if (waiting) return carryDrawnRect();
    const QSizeF size = arrivalSize(source->frameGeometry().size(), screen);
    if (size.isEmpty()) return std::nullopt;
    const CardFit fit = cardFit(size, screen);
    const QPointF grab = m_carryAsk.grab * fit.scale;
    return QRectF(at - QPointF(grab.x() * PopFromShare, grab.y()),
                  QSizeF(fit.size.width() * PopFromShare, std::min(fit.size.height(), PopFromHeight)));
}

float Effect::carryBarRadius() const { return BarRadius; }

bool Effect::carryCardWaiting() const
{
    // Taken, but its page not yet drawn: its tab's piece is under the pointer.
    return m_carryCardSize && m_carryCardHeld.isValid() && !m_carryCardPop.isValid();
}

bool Effect::carryCardPopping() const
{
    // Held as a bar while it waits for its page, then growing.
    return m_carryCardSize && m_carryCardHeld.isValid()
        && (!m_carryCardPop.isValid() || m_carryCardPop.elapsed() < motion(PopMs));
}

QRectF Effect::carryDrawnRect() const
{
    if (!m_carryRuntime) return {};
    const QPointF at = m_carryRuntime->handoff.carry().position();
    if (!m_carryCardSize) return QRectF(at, m_carryPickup.size());
    const QSizeF card = *m_carryCardSize;
    if (!carryCardPopping() || card.isEmpty()) return QRectF(at, card);
    // Wide and short at first, it shows the top of its window, its bar; the
    // page comes down beneath as it grows. The pointer keeps its place across.
    const double t = !m_carryCardPop.isValid() ? 0.0
        : std::clamp(double(m_carryCardPop.elapsed()) / std::max(1, motion(PopMs)), 0.0, 1.0);
    const double eased = 1.0 - std::pow(1.0 - t, 3.0);
    const double width = card.width() * (PopFromShare + (1.0 - PopFromShare) * eased);
    const double height = std::min(card.height(), PopFromHeight) + (card.height() - std::min(card.height(), PopFromHeight)) * eased;
    return QRectF(at + QPointF(m_carryCardGrab.x() * (1.0 - width / card.width()), 0.0), QSizeF(width, height));
}

void Effect::pointerCarryEnded(KWin::EffectWindow *window)
{
    if (!window || m_touchCarry.contact != PointerContact || m_touchCarry.window != window
        || !m_touchCarry.adopted) return;
    m_touchCarry.adopted = false;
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
