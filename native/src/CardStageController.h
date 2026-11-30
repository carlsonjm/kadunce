/*
    SPDX-FileCopyrightText: 2026 Jared Carlson
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#pragma once

#include "SpreadModel.h"
#include "SpreadLayout.h"
#include "ActiveSettings.h"
#include "CardWorkspaceSnapshot.h"
#include "CardWorkspaceState.h"
#include "BentoProjectionSession.h"
#include "DeferredCommandGuard.h"
#include "PreparedCarrySource.h"
#include "RestoredMinimization.h"
#include "RowTravel.h"
#include "CarryRow.h"
#include "ActiveSlide.h"
#include "StackStepMotion.h"
#include "OwnSize.h"

#include <effect/effectwindow.h>

#include <QEasingCurve>
#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QPointer>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <functional>
#include <optional>

namespace KWin
{
class LogicalOutput;
class WindowPaintData;
}

namespace Kadunce
{

enum class CardPresentation {
    Spread,
    Active,
    // The display's Bento pane combination is shown. Card Stage still owns its
    // individual cards and keeps them hidden, per CARD-LIFECYCLE.md §2: Bento
    // owns its panes, not the rest of the display.
    Bento,
    // CARD-LIFECYCLE.md §2: the ordinary desktop is shown, with the window the
    // person returned to it. Card Stage still owns its cards and holds them
    // aside, out of sight and out of reach, until Spread opens or one is chosen.
    Desktop,
};

// Marks a card held aside while the desktop is shown. KWin keeps the window
// hidden, and this effect still knows it as a card. Effect data roles below
// 1000 are KWin's.
inline constexpr int CardAsideRole = 1000 + 0x4b41;

// Product-wide operations stay explicit. Card Stage owns the logical card
// transaction; its host owns output discovery, effect redirection, shortcuts,
// desktop-stage acceptance.
class CardStageHost
{
public:
    virtual ~CardStageHost() = default;

    [[nodiscard]] virtual KWin::LogicalOutput *tabletOutputForCardStage()
        const = 0;
    [[nodiscard]] virtual bool isTabletOutputForCardStage(
        const KWin::LogicalOutput *output) const = 0;
    [[nodiscard]] virtual bool isManagedWindowForCardStage(
        const KWin::EffectWindow *window) const = 0;
    // CARD-LIFECYCLE.md §7 leaves a sleeping window owned as an individual
    // card, so eligibility for one cannot require being awake. The predicate
    // above answers what this stage can present; this one answers what it can
    // hold, awake or asleep. A host that draws no distinction may answer the
    // same question.
    [[nodiscard]] virtual bool mayHoldWindowForCardStage(
        const KWin::EffectWindow *window) const {
        return isManagedWindowForCardStage(window);
    }
    // Whether another stage or layout, on any display or desktop, holds the
    // window already: a display taking in its windows leaves that one alone.
    [[nodiscard]] virtual bool heldElsewhereForCardStage(const KWin::EffectWindow *) const { return false; }
    // §11, Connected: the share of the work area's width a lone card of this
    // window's kind wants on `output` (NaturalSize.h), where the wheel gave it
    // none; none where it stands at the whole width.
    [[nodiscard]] virtual std::optional<double> naturalActiveShareForCardStage(
        const KWin::EffectWindow *, const KWin::LogicalOutput *) const { return std::nullopt; }
    // CARD-LIFECYCLE.md §2, A card that sizes itself: Cards places the window
    // but never changes its size or its maximize.
    [[nodiscard]] virtual bool sizesItselfForCardStage(const KWin::EffectWindow *) const { return false; }
    // §2, Desktop: a window let go to fill the screen that this stage could
    // not take back is taken by whatever holds the display it stands on now,
    // as a window left loose there. Whether anything took it.
    virtual bool takeLooseWindowForCardStage(KWin::EffectWindow *) { return false; }
    // Where the visible virtual keyboard's top edge sits on this display, if
    // one is up. A keyboard is a compositor fact and reaches every effect, so
    // reading it here costs no dependency on a downstream surface. A host with
    // nothing to report answers that nothing is up.
    [[nodiscard]] virtual std::optional<double> inputPanelTopForCardStage(
        KWin::LogicalOutput *) const {
        return std::nullopt;
    }
    // The area cards are laid out in on this display. A panel that gives its
    // room up while the keys are up lends it to them, not to the cards, so the
    // host answers the area as it stood before they came until the panel takes
    // the room back. A host with no keyboard answers the compositor's.
    [[nodiscard]] virtual KWin::RectF workAreaForCardStage(
        const KWin::LogicalOutput *output) const;
    // Whether the keyboard is typing into this window or a dialog of its own.
    // A host with no keyboard answers that it is not.
    [[nodiscard]] virtual bool keyboardTypesIntoForCardStage(
        const KWin::EffectWindow *) const {
        return false;
    }
    // The stage is about to give this card focus by its own gesture, not by
    // a touch inside the card.
    virtual void setPagingShortcutsForCardStage(bool active) = 0;
    virtual void cancelInputForCardStage() = 0;
    // A card whose app asked a question when it was flicked closed is
    // selected; open it so the question can be answered. A host that cannot
    // open a card leaves it selected in Spread.
    virtual void presentSelectedForCardStage() {}
    // The card gutter changed while Kadunce runs, and Bento's panes stand that
    // far apart: every layout the host shows is laid out again. A host
    // without layouts has nothing to move.
    virtual void cardGutterChangedForCardStage() {}
    // Whether this display is sized Connected (DisplaySizing.h). A host that
    // draws no distinction answers Solo.
    [[nodiscard]] virtual bool connectedForCardStage() const { return false; }
    // Whether the layout this display presents was placed by a side snap, so
    // it can leave room open where the desktop shows (CARD-LIFECYCLE.md §11).
    [[nodiscard]] virtual bool layoutLeavesRoomForCardStage() const { return false; }
    // Whether this display holds its own cards, beside the one holding Spread.
    [[nodiscard]] virtual bool holdsOwnCardsForCardStage(const KWin::LogicalOutput *) const { return false; }
    // Moves a card to another display holding its own cards with its Stack,
    // and shows it there (CARD-LIFECYCLE.md §11).
    virtual bool moveCardToDisplayForCardStage(KWin::EffectWindow *, KWin::LogicalOutput *) { return false; }
    // The display a card is given back on when every card is let go: the one
    // it belongs to, or none to keep the display its record names.
    [[nodiscard]] virtual KWin::LogicalOutput *releaseDisplayForCardStage(const KWin::EffectWindow *) const { return nullptr; }
    // A card about to be resized while Spread shows it: the host may keep its
    // last good picture first and call `resize` once it has, answering true.
    // An application's first frames at a new size can be empty, and Spread
    // would show them. A host that keeps no picture answers false, and the
    // stage resizes at once.
    [[nodiscard]] virtual bool holdPictureBeforeResizeForCardStage(
        KWin::EffectWindow *, const std::function<void()> &) {
        return false;
    }
    // Where a pane of a layout just ended stood, while it is drawn there.
    [[nodiscard]] virtual std::optional<QRectF> layoutEndPlaceForCardStage(const KWin::EffectWindow *) const {
        return std::nullopt;
    }
    virtual void connectManagedWindowForCardStage(
        KWin::EffectWindow *window) = 0;
    virtual void unredirectForCardStage(KWin::EffectWindow *window) = 0;
    // A card behind a live layout was activated and no pane took it, so it is
    // focused, raised and drawn nowhere: the panes go back above it.
    virtual void cardActivatedBehindLayoutForCardStage(KWin::EffectWindow *) {}
    virtual void retireBentoProjectionForCardStage(
        const QList<QPointer<KWin::EffectWindow>> &windows) = 0;
    [[nodiscard]] virtual bool admitCardToDesktopStage(
        KWin::EffectWindow *window, KWin::LogicalOutput *output,
        const KWin::RectF &geometry, const std::function<bool()> &commitSource,
        const std::function<void()> &releaseSource) = 0;
    [[nodiscard]] virtual bool resumeBentoProjectionForCardStage(
        const BentoProjectionSession &projection,
        const std::function<bool()> &commitSource,
        const std::function<void()> &releaseSource) = 0;
};

class CardStageController final
{
public:
    explicit CardStageController(CardStageHost *host);
    [[nodiscard]] std::optional<PreparedCarrySource> prepareNativeCarrySource(KWin::EffectWindow *window) const;
    [[nodiscard]] bool nativeCarrySourceValid(const PreparedCarrySource &source) const;
    // Synchronous receiver acceptance. Rejection preserves Active and its restore
    // record; success retires only the departed card, never restores it on source.
    bool transferNativeCarryToDesktop(const PreparedCarrySource &source,
        KWin::LogicalOutput *destination, const KWin::RectF &geometry);
    // CARD-LIFECYCLE.md §10: a card carried to its display's bottom edge
    // returns to the ordinary desktop at `geometry`. The desktop is then shown
    // with it, and any other cards are held aside, one swipe away in Spread;
    // with none left the display's session ends.
    bool releaseNativeCarryToDesktop(const PreparedCarrySource &source,
        KWin::LogicalOutput *output, const KWin::RectF &geometry);

    [[nodiscard]] bool isActive() const;
    [[nodiscard]] CardPresentation presentation() const;
    // Presentation and navigation context, never a fourth owner: which
    // individual card is Active. It survives Spread so a side snap can find the
    // card to pair with, and retires as soon as that card stops being an
    // individual card.
    [[nodiscard]] KWin::EffectWindow *activeCardIdentity() const;
    // The Active card an open Spread goes back to; none over the desktop.
    [[nodiscard]] KWin::EffectWindow *cardSpreadOpenedOver() const;
    // CARD-LIFECYCLE.md §4 "Eligible as a Bento partner", asked in one place.
    // Adoption eligibility is a different question and never stands in for it.
    [[nodiscard]] bool isEligiblePartner(const KWin::EffectWindow *window) const;
    // §3 names the partner: the Active card when something else is carried,
    // otherwise the card used just before it, or failing that the nearest
    // eligible card on the contacted side of the carried card in Spread order. Read-only — a prepared carry embeds the workspace
    // revision, so naming a partner must not move selection or the pair side.
    // With `why`, the same walk says in words how it named the partner, or
    // why it named none, for the journal. With `wholeStacks`, as Meta+B on a
    // display sized Connected lays out every card there, a Stack's front is a
    // partner too, and its Stack goes with it.
    [[nodiscard]] KWin::EffectWindow *partnerForSideSnap(
        const KWin::EffectWindow *carried, bool leftEdge, QString *why = nullptr,
        bool wholeStacks = false) const;
    // Why a title-bar drag of this window cannot be carried as the Active
    // card, in words for the journal; empty when it can.
    [[nodiscard]] QString nativeCarryRefusal(KWin::EffectWindow *window) const;
    // Whether this display can hold cards at all. State and capability decide
    // the grammar; the display's hardware identity never does.
    [[nodiscard]] bool canOwnCards(const KWin::LogicalOutput *output) const;
    [[nodiscard]] bool ownsDisplay(const KWin::LogicalOutput *output) const;
    [[nodiscard]] const SpreadModel &model() const;
    // The card Spread's row is on its way to, which the context line names:
    // the one a flick chose as it was let go, or the one nearest the finger,
    // else the card in the middle.
    [[nodiscard]] int rowHeadingId() const;
    [[nodiscard]] CardWorkspaceSnapshot workspaceSnapshot() const;
    [[nodiscard]] const QList<QPointer<KWin::EffectWindow>> &liveCards() const;
    [[nodiscard]] KWin::EffectWindow *selectedWindow() const;
    [[nodiscard]] int liveCardIndex(const KWin::EffectWindow *window) const;
    // The stack holding window, front to back from its face; empty for a card
    // alone.
    [[nodiscard]] QList<KWin::EffectWindow *> stackFrontToBack(const KWin::EffectWindow *window) const;
    // Stacks cards that stand alone behind face, as a stack carried here from
    // another desktop left it. Not an ownership transition.
    bool stackBehind(KWin::EffectWindow *face, const QList<KWin::EffectWindow *> &behind);
    // TABLE.md § Stacks: face and the cards behind it, each already this
    // stage's, become one Stack in that order, out of any Stack each stood
    // in, as Table lets one card or Stack go on another. Not an ownership
    // transition.
    bool regroup(KWin::EffectWindow *face, const QList<KWin::EffectWindow *> &behind) { return restack(face, behind); }
    // A card of a Stack stands on its own just after it, the Stack keeping
    // its place and order; the Active card stays the card shown.
    bool releaseFromStack(KWin::EffectWindow *window);
    // The row's entries left to right, each a lone card or a Stack front
    // first (SavedLayout.h).
    [[nodiscard]] QList<QList<KWin::EffectWindow *>> rowEntries() const;
    // A saved layout's cards as entries: each list of two or more becomes
    // one Stack in that order, and a list of one stands alone, out of any
    // Stack it was in. With `order`, the entries then lead the row in the
    // order given, the first one selected; other cards follow as they stood.
    bool arrangeEntries(const QList<QList<KWin::EffectWindow *>> &entries, bool order);
    // Whether the window belongs to the display's layout while Spread shows
    // it: a pane of it, or a window sleeping with it, each a card of its own
    // in the row.
    [[nodiscard]] bool inProjectedLayout(const KWin::EffectWindow *window) const;
    // §11, Connected: a pane leaves the layout from Spread and becomes a card
    // of its own; the panes left keep the layout, laid out again.
    bool takePaneOutOfLayout(KWin::EffectWindow *pane);
    [[nodiscard]] bool isBentoProjectionPane(
        const KWin::EffectWindow *window) const;
    [[nodiscard]] bool selectedIsBentoGroup() const;
    [[nodiscard]] QList<QPointer<KWin::EffectWindow>> bentoProjectionPanes() const;
    // The other awake panes of the layout a pane's card belongs to, in the
    // layout's order; empty for a card in no layout.
    [[nodiscard]] QList<KWin::EffectWindow *> layoutPartners(const KWin::EffectWindow *window) const;
    [[nodiscard]] std::optional<BentoRect> bentoProjectionRect(
        const KWin::EffectWindow *window) const;
    [[nodiscard]] bool resumeSelectedBentoProjection();
    // Whether Spread holds the display's layout, as its panes' cards.
    [[nodiscard]] bool hasBentoGroup() const;
    // CARD-LIFECYCLE.md §11, Connected: the layout resumes whichever entry
    // is selected, so a picked card can join it. A refused
    // resume leaves the selection where it was.
    [[nodiscard]] bool resumeBentoGroup();
    // §11, Connected: the Active card standing in front of the layout Spread
    // holds steps back into Spread at once, with no motion, so the layout
    // can resume around it as it does for a pick. Refused unless the Active
    // card is shown with that layout behind it.
    [[nodiscard]] bool stepActiveBackToLayout();
    // §11, Connected: a Stack fills one pane. A pane's Stack is the cards
    // waiting behind it, front to back after the pane, as a ring; the cards
    // stay this stage's, hidden while the layout shows. notePaneStack records
    // it, members that are not cards yet included, and forgetPaneStack drops
    // it. settlePaneStacks keeps every recorded Stack whole: a pane that is a
    // card again, as in Spread, stands in front of its Stack, and a Stack
    // whose pane is gone keeps its cards together.
    [[nodiscard]] QList<KWin::EffectWindow *> paneStack(const KWin::EffectWindow *pane) const;
    // Every recorded Stack behind a pane as noted, members not cards yet
    // included, for the card book to read.
    [[nodiscard]] const QHash<const KWin::EffectWindow *, QList<QPointer<KWin::EffectWindow>>> &
    paneStackRecords() const { return m_paneStacks; }
    void notePaneStack(KWin::EffectWindow *pane, const QList<KWin::EffectWindow *> &behind);
    void forgetPaneStack(const KWin::EffectWindow *pane);
    // A pane given back as a plain window, not as a card: the cards that
    // waited behind it stay together as a Stack of their own, as when the
    // pane closes, and it is no longer anything's face.
    void paneLeftWithoutCard(const KWin::EffectWindow *pane);
    // Kadunce let every window go: no Stack waits behind any of them.
    void forgetAllPaneStacks() { m_paneStacks.clear(); }
    // Drops a window from every Stack that waits behind a pane.
    void forgetFromPaneStacks(const KWin::EffectWindow *window);
    void settlePaneStacks();
    // The pane whose Stack has `card` waiting behind it, if any.
    [[nodiscard]] KWin::EffectWindow *paneHolding(const KWin::EffectWindow *card) const;
    // The selected card is presented Active at once, without growing into
    // its place first; the layout it is about to join animates instead.
    [[nodiscard]] bool presentSelectedNow();
    [[nodiscard]] int visibleSlot(const KWin::EffectWindow *window) const;
    [[nodiscard]] QList<QPointer<KWin::EffectWindow>> preparationNeighbors() const;

    [[nodiscard]] bool cardGrabActive() const;
    [[nodiscard]] QPointF cardGrabOffset() const;
    [[nodiscard]] KWin::Rect cardGrabTarget() const;
    // The keyboard, its size or text focus changed: while the keys type into
    // the Active card, its bottom edge follows their top, and the card has its
    // height back when they go.
    void refreshKeyboardRoom();
    // The keys said where they are going: their top edge comes to rest at
    // `top`, in `durationMs`.
    void keyboardHeading(double top, int durationMs);
    // Where the Active card is drawn to end while the keys type into it: a
    // gutter above them, whatever size its client has yet.
    [[nodiscard]] std::optional<double> keyboardRoomEdge(
        const KWin::EffectWindow *window) const;
    // The keys were shown or hidden. KWin puts the window it typed into back
    // where it stood when the keys opened, even with its own lift declined,
    // and keys that closed and opened again while the card was short leave
    // it that short place. The card is put where its room has it in the same
    // turn, before KWin's size reaches the client.
    void keepKeyboardRoomPlacement();
    // The area cards are laid out in may have changed: a panel took its room,
    // gave it up or took it back. The Active card is placed in it again. KWin
    // moves only a window touching the old edge, and a card stands a gutter
    // inside it. Room a panel gives up is taken only once it has stayed free
    // a moment, so a panel that reloads does not stretch the card under
    // itself; `now` takes it at once, as when the keys have gone.
    void followWorkArea(bool now = false);
    // The keys moved from `from` to `to`: the band the card's edge crossed is
    // drawn again in the same frame.
    void repaintKeyboardEdge(const KWin::RectF &from, const KWin::RectF &to) const;
    // A card is held in its own Stack, which it stays over.
    [[nodiscard]] bool heldInStack() const;
    // A Stack gathered under the finger, carried whole.
    [[nodiscard]] bool heldWholeStack() const { return m_cardGrabActive && m_carry.gathered; }
    // The held card, or a card of the Stack gathered behind it: drawn wherever
    // the finger carries them, on any display.
    [[nodiscard]] bool carriedInGrab(const KWin::EffectWindow *window) const
    {
        return m_cardGrabActive && window && (window == selectedWindow()
            || (m_carry.gathered && m_carry.gatheredCards.contains(const_cast<KWin::EffectWindow *>(window))));
    }
    // Where a card held in its own Stack would go, drawn as an outline at the
    // Stack's seam, and how far it has been lifted out, from nothing to all
    // the way; empty when no card is held in its Stack.
    [[nodiscard]] KWin::Rect heldStackSeam() const;
    // The place a Stack's card shows: where a held one would go, else its own.
    [[nodiscard]] int shownStackPosition(int cardId) const;
    // What a held card would do if let go, for the probe: "gap", "over",
    // "join", or "place" in its own Stack, or nothing before it is carried;
    // the gap's place or the entry under it, counted along the row without
    // the held card, or its place in its Stack; and how far the row has
    // stepped back.
    // The box of a held Stack card's place, and how strongly it shows:
    // while held, and fading for a moment after it is let go.
    struct StackOutline {
        KWin::Rect rect;
        double opacity = 0.0;
    };
    [[nodiscard]] StackOutline stackOutline() const;
    [[nodiscard]] QString carryAimName() const;
    [[nodiscard]] int carryAimIndex() const;
    [[nodiscard]] double carryScale() const;
    [[nodiscard]] bool animationsRunning() const;
    [[nodiscard]] bool launcherGuestActive() const;
    [[nodiscard]] double launcherGuestOffset() const;
    [[nodiscard]] double launcherGuestTransitionProgress() const;

    [[nodiscard]] KWin::Rect cardTargetForSlot(
        KWin::LogicalOutput *output, int slot) const;
    // The same, as drawn with the card `selectedId` selected.
    [[nodiscard]] KWin::Rect cardTargetForSlot(
        KWin::LogicalOutput *output, int slot, int selectedId) const;
    [[nodiscard]] KWin::Rect previewTargetForWindow(
        KWin::LogicalOutput *output, const KWin::EffectWindow *window) const;
    [[nodiscard]] int paintSlot(const KWin::EffectWindow *window) const;
    void anchorRowTransition();
    [[nodiscard]] CardStackPose stackPoseForWindow(const KWin::EffectWindow *window, double width) const;
    [[nodiscard]] KWin::Rect posedTargetForWindow(KWin::LogicalOutput *output, const KWin::EffectWindow *window) const;
    [[nodiscard]] double applyPoseTransition(const KWin::EffectWindow *window, KWin::Rect &rect, CardStackPose &pose) const;
    [[nodiscard]] KWin::Rect launcherGuestTarget(
        KWin::LogicalOutput *output) const;
    // The middle card of the row as Spread stands it, which a guest under
    // protocol 4 centres on and Search's Medium meets top and bottom.
    [[nodiscard]] KWin::Rect launcherGuestRowCard(KWin::LogicalOutput *output) const;
    // Where a tap is Search's: its own size centred on that card once it has
    // said it, else its place.
    [[nodiscard]] KWin::Rect launcherGuestInputTarget(KWin::LogicalOutput *output) const;
    [[nodiscard]] KWin::Rect launcherGuestTargetForSlot(
        KWin::LogicalOutput *output, int slot) const;
    [[nodiscard]] KWin::Rect activeTarget(KWin::LogicalOutput *output) const;
    // §11, Connected: the Active card's place narrowed to the share of its
    // width a wheel gave `window` at the top edge, kept centred.
    [[nodiscard]] KWin::Rect activeTargetFor(KWin::LogicalOutput *output,
                                             const KWin::EffectWindow *window) const;
    // `whole` narrowed to `share` of its width, never below `minimumWidth`,
    // kept centred: what activeTargetFor gives, and what a carry previews.
    [[nodiscard]] static KWin::Rect narrowedActive(const KWin::Rect &whole, double share,
                                                   double minimumWidth);
    // The share a card stands at when it is Active; the whole width forgets it.
    // Given a card of a Stack, the whole Stack takes it.
    void setActiveWidth(const KWin::EffectWindow *window, double share);
    // The Active card `window` moved to its place again, as its width now
    // gives it. False when it is not this stage's Active card.
    bool refitActive(KWin::EffectWindow *window);
    // §2, A card that sizes itself: the window's answer changed, by a choice
    // made for it or its launcher; placed anew if it is the Active card.
    void sizingChanged(KWin::EffectWindow *window);
    // §11, Solo: the place the Active card `window` holds while the half
    // beside it offers sleeping cards; none gives it its own place back.
    // Whether that changed what it holds.
    bool holdActivePlace(KWin::EffectWindow *window, std::optional<KWin::Rect> place);
    [[nodiscard]] bool selectedStackContains(const QPointF &position) const;
    [[nodiscard]] int activeSideForPoint(const QPointF &position) const;

    // Leaving Spread, the chosen card grows into Active, whichever input asked;
    // the argument no longer changes that. Entering Spread from the Active
    // card, it shrinks into the row.
    void toggle(bool growToActive = false);
    // Ends a chosen card's growth in Active at once; true when there was one.
    bool finishGrowToActive();
    void release();
    void pageHorizontal(int delta);
    void pageStack(int delta);
    // §11: the Active card's Stack steps in place, the next card Active.
    bool stepActiveStack(int delta);

    // INPUT.md § Active card: the Active card turns along the row as a strip,
    // the leaving card and the arriving one side by side. A swipe in the gap
    // carries it under the finger; let go, it goes on or springs back.
    // `side` is the gap the swipe began in: -1 the left, for the card before.
    void dragActiveSlide(int side, double travel);
    void releaseActiveSlide(int side, double travel, double speed);
    // A swipe let go of without a lift springs back; nothing is paged.
    void settleActiveSlide();
    // How far a card of the strip stands from its place, while the strip moves.
    [[nodiscard]] std::optional<double> activeSlideShift(const KWin::EffectWindow *window) const;
    // A narrowed Stack stepping in place: where each of its two cards stands.
    [[nodiscard]] std::optional<StackStepPose> activeStackStepPose(const KWin::EffectWindow *window) const;
    [[nodiscard]] bool activeSlideRunning() const;

    // The row as something a hand moves. Travel is the finger's distance since
    // its stroke locked, positive rightward or downward; a velocity is the
    // finger's, in pixels per millisecond. The row has two ends.
    [[nodiscard]] bool rowMoving() const { return m_row.moving(); }
    [[nodiscard]] bool rowStill() const { return m_row.still(); }
    // A touch landed on a row moving fast: it stops where it is. Returns
    // whether it did, so the touch is not also a tap.
    bool catchRow();
    // A stroke that caught the row and did not move it lets it settle.
    void settleRowFromStroke();
    bool beginRowDrag();
    void updateRowDrag(double travel);
    void finishRowDrag(double velocity);
    // A slow sideways stroke on the centred Stack brings its cards forward in
    // turn, keeping the fan where it is.
    bool beginScrub();
    void updateScrub(double travel);
    void finishScrub();
    // Up closes the app under the finger; down takes its card out of a Stack.
    bool beginLift(const QPointF &position);
    // Meta+Shift+Down in Spread: the centred card leaves its Stack, or on
    // Connected a pane with none leaves the layout, as one pulled down does.
    bool pullOutSelected();
    // Delete in Spread: the centred card's app is asked to close, as flicked up.
    bool closeSelected();
    // The Active card leaves the Stack it fronts and stays the card shown; the
    // Stack waits in Spread just before it.
    bool letActiveCardOutOfStack();
    void updateLift(double travel);
    void finishLift(double velocity);
    // Input was taken away mid-stroke: the row and any lifted card go home.
    void cancelStroke();
    // Advance a released row, a returning card or a thrown one by a frame.
    void advanceMotion();
    [[nodiscard]] double liftOpacity(const KWin::EffectWindow *window) const;
    // A card flicked away stays out of sight while its app closes, and while
    // it closes, so nothing is drawn at the window's own size.
    [[nodiscard]] bool thrownAway(const KWin::EffectWindow *window) const;
    [[nodiscard]] bool askedInside(const KWin::EffectWindow *window) const;
    [[nodiscard]] bool beginLauncherGuest();
    void updateLauncherGuest(double horizontalDelta);
    // Search's own size, said under protocol 4: the cards beside it stand one
    // gutter beyond its width, at their own size, and slide there once.
    void resizeLauncherGuest(double width, double height);
    [[nodiscard]] bool finishLauncherGuest(double horizontalDelta);
    void endLauncherGuest();
    // A tap beside Search ends it. On a card standing beside it, that card's
    // entry is selected to open, as a tap on it in Spread would select it.
    [[nodiscard]] bool endLauncherGuestOnCard(const QPointF &position);

    // A hold picks up the card under the finger, wherever it stands in the
    // row; let go still, it goes back as it was. Carried, the row parts where
    // it would land; leaned toward a side, the row slides under it closed up
    // and, when long, stepped back to show whole.
    void beginCardGrab(const QPointF &position);
    void updateCardGrab(const QPointF &position);
    void updateCardGrabDestination(const QPointF &position);
    void finishCardGrab(bool commit);
    [[nodiscard]] bool finishCardGrabOnOutput(const QPointF &position);
    // Whether a card in Spread is under `position`.
    [[nodiscard]] bool cardAtPoint(const QPointF &position) const;
    // The card in Spread a tap at `position` reaches, nearest the eye first.
    [[nodiscard]] KWin::EffectWindow *cardUnderPoint(const QPointF &position) const;
    // A tap in Spread. A card fanned behind the centred Stack's face comes
    // forward; any other card is selected to open; empty space selects where
    // the person was, to go back to it.
    enum class SpreadTap { None, Forward, Open };
    SpreadTap tapSpread(const QPointF &position);
    // Escape in Spread: back to where the person was, as a tap on empty space.
    bool backFromSpread();
    // Three fingers open Spread from the Active card under the fingers: the
    // card shrinks into the row and its neighbours slide in as `progress` goes
    // from 0 to 1. Let go past halfway it finishes; short of it, it goes back.
    bool beginOpenSpread();
    void followOpenSpread(double progress);
    void finishOpenSpread(bool open);
    // How far Spread stands open under the fingers, 1 when it is not opening.
    [[nodiscard]] double spreadOpenProgress() const;
    // Spread is forming under the fingers, or going back short of halfway.
    [[nodiscard]] bool spreadOpening() const { return m_openProgress.has_value(); }
    /// Spread is still shown but already on its way to Active: the chosen or
    /// new card is growing to its Active place, or the row is folding back
    /// under fingers let go short.
    [[nodiscard]] bool spreadClosing() const;
    /// Where the Active card is drawn this frame while it follows a panel
    /// taking or giving back room; none once it stands where it was asked to.
    [[nodiscard]] std::optional<QRectF> workAreaFollowRect(const KWin::EffectWindow *window) const;
    // The card last drawn following a panel: its kept picture fills its frame and fades.
    [[nodiscard]] bool followedWorkArea(const KWin::EffectWindow *window) const { return m_presentation == CardPresentation::Active && m_workAreaFollow && m_workAreaFollow->window == window; }
    /// Draws it there, and answers the place to cut it to; none when it
    /// stands where it was asked to.
    // Where to draw it: the card inside `clip`, then, moved by `drop`, the
    // shadow under its cut edge inside `under`.
    struct WorkAreaDraw { QRectF clip; QRectF under; double drop = 0.0; };
    std::optional<WorkAreaDraw> applyWorkAreaFollow(const KWin::EffectWindow *window, KWin::WindowPaintData &data) const;

    void syncSelectedElevation();
    // §2 Desktop: the desktop is shown and every card is held aside.
    void showDesktop();
    // §10: `window`, not a card, was returned to the desktop of this stage's
    // display while the stage holds cards, so the desktop is shown with it.
    void returnWindowToDesktop(KWin::EffectWindow *window);
    void handleWindowActivated(KWin::EffectWindow *window);
    bool admitTransferredWindowToTablet(KWin::EffectWindow *window,
        const std::function<bool()> &commitSource,
        const QRectF &carriedOrigin = {}, const NativeMoveSnapshot *restore = nullptr);
    // CARD-LIFECYCLE.md §3: the first deliberate edge action on the display
    // adopts every eligible window as an individual card and presents the
    // carried one as Active. No layout is solved and no pane is filled.
    bool adoptDisplayWithActive(KWin::EffectWindow *carried,
        const std::function<bool()> &commitSource);
    // §3: the Active card gives up individual ownership so the destination can
    // publish it and the carried window as the display's only two panes. The
    // carried window may still be Native, in which case this stage has nothing
    // of its own to give up. Membership only; the destination is already proven.
    bool releasePairToBento(KWin::EffectWindow *carried, KWin::EffectWindow *partner);
    // §8: a card the user calls forward while the display presents its layout
    // joins that layout. This stage gives up exactly that card's individual
    // ownership and keeps presenting Bento; the destination has already proved
    // it can show the card and is publishing around this.
    bool releaseCardToLiveBento(KWin::EffectWindow *card);
    // §5: the other direction. A pane that yielded its slot becomes a
    // nonselected individual card while the display is still presenting the
    // layout it left, so it takes membership and its pre-Bento record and
    // nothing else: no Active geometry, no selection, no change of
    // presentation. `admitTransferredWindowToTablet` cannot serve this — it
    // exists to make an arriving window the Active card.
    bool admitDisplacedPaneAsHiddenCard(KWin::EffectWindow *window,
        const std::function<bool()> &commitSource,
        const NativeMoveSnapshot *restore);
    // §7: the user minimized a pane, so it leaves Bento at once and becomes a
    // sleeping individual card. Neither door above can take it. The transfer
    // door presents it, and the displaced-pane door is for an awake card
    // hidden behind live panes and asks this stage to be presenting them; a
    // sleeping card is behind everything by being asleep, so it arrives in
    // whatever presentation the display already has. It is never woken,
    // selected, given geometry, or offered a pane again until the user wakes
    // it, which §7 makes an ordinary card waking to Active.
    bool admitSleepingPaneAsCard(KWin::EffectWindow *window,
        const std::function<bool()> &commitSource,
        const NativeMoveSnapshot *restore);
    // CARD-LIFECYCLE.md §11, Every display: a window that another display
    // holding its own cards does not show becomes a card here, waiting in
    // Spread. Like a displaced pane it takes membership and its record and
    // nothing else, whatever this display presents: no selection, no change
    // of presentation, unless this stage held nothing, when it starts with
    // the desktop shown. A minimized window arrives asleep.
    bool admitCardFromOtherDisplay(KWin::EffectWindow *window,
        const std::function<bool()> &commitSource,
        const NativeMoveSnapshot *restore);
    // Whether admitCardFromOtherDisplay would take `window` now, asked of
    // every card of a Stack before any of them moves.
    [[nodiscard]] bool takesCardFromOtherDisplay(const KWin::EffectWindow *window) const;
    // §11, Every display: this card gives up individual ownership to the
    // layout of the display it shows on, in one step, whatever this display
    // presents. A card held aside is shown again for it.
    bool releaseCardToDisplay(KWin::EffectWindow *card);
    // A card chosen to show on another display that holds its own cards goes
    // there, joining its layout. The card this display presents stays.
    bool sendCardToDisplay(KWin::EffectWindow *card, KWin::LogicalOutput *destination);
    // A card KWin moved to another display that holds its own cards goes to
    // that display's layout. Moved from Active, this display presents the card
    // used before it again.
    bool giveCardToDisplay(KWin::EffectWindow *card, KWin::LogicalOutput *destination);
    // Puts a window too big for the Active place back inside its top and left.
    void keepTooBigInPlace(KWin::EffectWindow *window, const KWin::RectF &target);
    // The card this display presents Active is about to leave it: the card
    // used before it is presented again, or the desktop is shown. A card not
    // in front leaves nothing to step aside from.
    bool stepAsideFrom(KWin::EffectWindow *card);
    // §11, Every display: this card leaves for another display's card stage,
    // in one step, Active or not. Its record goes with it, read before.
    bool releaseCardToStage(KWin::EffectWindow *card);
    // A card of this stage is presented Active at once, with no growth. With
    // `focus` false the window the person is using keeps the keys.
    bool presentCardActive(KWin::EffectWindow *card, bool focus);
    // The next entry into Active keeps the focus on this window, a card just
    // shown on another display, instead of taking it for the Active card.
    void focusAfterActive(KWin::EffectWindow *window) { m_focusAfterActive = window; }
    void clearFocusAfterActive(const KWin::EffectWindow *window) {
        if (m_focusAfterActive == window) m_focusAfterActive.clear();
    }
    // Whether this stage is presenting the display's Bento layout rather than
    // its own cards, so a caller can route an activation to the layout.
    [[nodiscard]] bool presentsBento() const {
        return m_active && m_presentation == CardPresentation::Bento;
    }
    // §10: a carried window with nothing to pair with becomes the Active card.
    bool promoteToActive(KWin::EffectWindow *window);
    // A card joins another's Stack in front of it, the Stack's other cards
    // behind in their order.
    bool stackCardOnto(KWin::EffectWindow *card, KWin::EffectWindow *onto);
    // A display was plugged in or out, and KWin moves windows between
    // displays when that happens, cards included: it evacuates a removed
    // display and puts windows back where they last stood on a layout it has
    // seen before. §14 hands a card back to the desktop only by release or
    // disable, so a card KWin moved off this display comes back to it, and the
    // card and its window never name different displays. With every set,
    // as when Spread itself has moved to another display, each card is placed
    // there afresh, the ones KWin already left on it included. Returns how many.
    int returnCardsToDisplay(bool every = false);
    // The Active card gutter changed in the settings: every card on this
    // display stands where the Active card does, so each takes the new one now.
    int applyGutter();
    // §3: a window KWin moved onto this display because the display it stood
    // on went away arrives as one card. It is admitted unselected, so the
    // caller decides which arrival, if any, is presented.
    // `place`, where one was given back for it, is its record's place rather
    // than wherever KWin moved it since.
    bool admitArrivalAsCard(KWin::EffectWindow *window, std::optional<KWin::RectF> place = {});
    // A stage owning nothing on a display presenting its layout starts behind
    // it (§2), so what arrives becomes cards there; one that took nothing
    // stops again.
    bool startBehindLayout();
    // On Connected, Spread's panes stand at whole card size until resumed.
    void standPanesInCardPlace();
    void stopBehindLayoutIfEmpty();
    // Active, showing Spread, and holding no card nor guest: nothing to choose.
    [[nodiscard]] bool emptySpread() const;
    // Opens Spread on a display holding no card, so the panels and Search that
    // come with Spread are there with nothing open.
    void openEmptySpread(const char *why);
    // Leaves such a Spread for the layout its display shows, else stops.
    bool leaveEmptySpread(bool layoutShown);
    // The display's Bento layout ended, so this stage cannot still be
    // presenting one. §12: what this stage owns returns to Spread.
    void leaveBentoPresentation();
    [[nodiscard]] bool handleWindowAdded(KWin::EffectWindow *window);
    void stageWindowArrival(KWin::EffectWindow *window);
    void handleWindowClosed(KWin::EffectWindow *window);
    // A window KWin keeps above applications, opened while a card is drawn
    // elevated, is drawn above that card too.
    void liftSurfaceAboveCards(KWin::EffectWindow *window);
    // The window left this stage's virtual desktop by other means, such as
    // KWin's window menu. It stops being a card here and goes back to the
    // place its record holds, as a release does; its new desktop takes it
    // from there. The rest of the stage is handled as for a closed card.
    // Without restore it stays where KWin has just put it.
    bool releaseCard(KWin::EffectWindow *window, bool restore = true);
    void handleActiveGeometryChanged(KWin::EffectWindow *window);
    // Asks the Active card for its place again once its least size changes.
    void refitAfterMinimumChanged(KWin::EffectWindow *window);
    void handleManualWindowChange(KWin::EffectWindow *window);
    // The Active card asked to fill the screen: it alone goes, returned to the
    // desktop as at the bottom edge, and the rest wait aside.
    void letFillingCardGo(KWin::EffectWindow *window);
    bool takeBackFilledCard(KWin::EffectWindow *window);
    // The card let go to fill the screen is the Active card again, the display
    // adopted with it if it was left holding no cards.
    void takeCardBack(const QPointer<KWin::EffectWindow> &window, const char *why);
    // §2, A card that sizes itself (OwnSize.h): each change of its size or of
    // how it fills the screen is noted, and once the application has finished
    // answering it the card is held to the work area while it fills it, else
    // to its own size in the middle of the place.
    void keepOwnSizeInPlace(KWin::EffectWindow *window);
    void lookAtOwnSize(KWin::EffectWindow *window);
    void settleOwnSize(const QPointer<KWin::EffectWindow> &window);
    [[nodiscard]] static OwnFill ownFillOf(const KWin::Window *client);
    [[nodiscard]] std::optional<KWin::RectF> ownPlaceOf(KWin::LogicalOutput *output,
                                                        const KWin::EffectWindow *window) const;
    // The window that has just opened, maximizing or tiling itself as its
    // application restores its saved state, stays the Active card.
    bool keepOpeningStateInActivePlace(KWin::EffectWindow *window);
    [[nodiscard]] std::optional<NativeMoveSnapshot> managedRestore(KWin::EffectWindow *window) const;

    bool admitBentoStack(const BentoProjectionSession &projection,
                         const std::function<bool()> &commitSource);

private:
    // The card stage's restore record: the place, and whether it was taken.
    struct ActiveRestoreSnapshot : WindowPlace {
        QPointer<KWin::EffectWindow> window;
        bool valid = false;
    };

    void rebuildLiveCards();
    // Every awake card stands in the Active card's place; each keeps its own
    // in its restore record.
    // A Stack stands at one width: that of the card nearest its front the
    // wheel narrowed, else the whole Active width; every card of it takes it.
    void standStackAsOne(const KWin::EffectWindow *member);
    // Every card of `stack` takes `width`, the whole Active width when none,
    // and stands in the Active place at it.
    void standStackAt(const QList<KWin::EffectWindow *> &stack, std::optional<double> width);
    // On `output`'s Active place, the tablet's when none is named.
    // Cards waiting behind a layout's pane stand at `place`, that pane's.
    void settleCardsInActivePlace(const QList<QPointer<KWin::EffectWindow>> &cards,
                                  KWin::LogicalOutput *output = nullptr,
                                  std::optional<KWin::RectF> place = std::nullopt);
    // A card behind the Active one that its application maximized, or that
    // otherwise reaches past the Active place, goes back to that place.
    void holdCardInActivePlace(KWin::EffectWindow *window);
    void retainManagedOwnership(KWin::EffectWindow *window);
    void captureCardTransition(bool includeGuest = false, bool includeGrab = false);
    void clearCardTransition();
    void startArrivalTimer(KWin::EffectWindow *window);
    bool growSelectedToActive();
    bool m_growingChosen = false;
    void finishNewArrival(KWin::EffectWindow *window, bool animateArrival, int previousSelection);
    bool enterActive();
    void restoreActiveSnapshot();
    void parkActiveSnapshot();
    [[nodiscard]] ActiveRestoreSnapshot onOwnDisplay(const ActiveRestoreSnapshot &snapshot) const;
    [[nodiscard]] KWin::RectF placeClearOfPanels(const ActiveRestoreSnapshot &snapshot) const;
    [[nodiscard]] KWin::Rect activePlacement(KWin::LogicalOutput *output) const;
    [[nodiscard]] KWin::RectF workArea(const KWin::LogicalOutput *output) const
    {
        return m_host->workAreaForCardStage(output);
    }
    [[nodiscard]] KWin::Rect restingPreviewTarget(
        KWin::LogicalOutput *output, const KWin::EffectWindow *window) const;
    // The two-ended row: which side a two-entry row draws its neighbour on,
    // where every entry stops, and which entries a moving row draws.
    [[nodiscard]] int rowNeighborSide() const;
    [[nodiscard]] bool rowMotionApplies() const;
    [[nodiscard]] RowStops rowStops(KWin::LogicalOutput *output) const;
    [[nodiscard]] int rowSlotInMotion(const KWin::EffectWindow *window) const;
    [[nodiscard]] KWin::Rect pairTargetInMotion(KWin::LogicalOutput *output,
                                                const KWin::EffectWindow *window,
                                                const KWin::Rect &resting) const;
    [[nodiscard]] int entryOffset(const KWin::EffectWindow *window) const;
    [[nodiscard]] KWin::EffectWindow *cardAt(KWin::LogicalOutput *output,
                                             const QPointF &position) const;
    // The row under a held card, in the tablet's logical pixels.
    struct CarryFrame {
        double centreX = 0.0;
        double centreY = 0.0;
        double pitch = 0.0;
        double width = 0.0;
        double height = 0.0;
        double screenLeft = 0.0;
        double screenWidth = 0.0;
    };
    [[nodiscard]] std::optional<CarryFrame> carryFrame(KWin::LogicalOutput *output) const;
    // A window's item in the row without the held card, or -1.
    [[nodiscard]] int carryItemOf(const KWin::EffectWindow *window) const;
    // Where item k stands along the row, gap and all.
    [[nodiscard]] double carryItemPosition(int k, double pitch) const;
    // The row coordinate drawn at screen x `x`.
    [[nodiscard]] double carryRowAt(double x, const CarryFrame &frame) const;
    // Sideways travel pages a card held in its own Stack through its places.
    void pageHeldStackCard(double fingerX);
    void gatherHeldStack();
    [[nodiscard]] KWin::Rect carryTarget(KWin::LogicalOutput *output,
                                         const KWin::EffectWindow *window) const;
    void advanceCarry(double seconds);
    // How long the card transition under way runs, in milliseconds.
    [[nodiscard]] int transitionDuration() const;
    // A motion's duration at Plasma's animation speed (MotionTime.h).
    [[nodiscard]] static int motion(int base);
    [[nodiscard]] static bool motionIsInstant();
    void aimCarry();
    // Put a held card back as it was picked up: in its Stack, with the Stack's
    // face and the row's selection as they were.
    void restoreCarryOrigin();
    bool selectReturnEntry();
    void stopOpeningSpread();
    // The row forms from the Active card's place, as three fingers let go past
    // halfway leave it: the selected card shrinks from where the Active card
    // stood, or a layout from the screen it filled, and its neighbours slide
    // in from the sides. Spread only.
    void formRowFromActive();
    void browseStack(int delta);
    void commitRowStop();
    void dropRowMotion();
    void throwLifted(double velocity);
    void pullOutLifted();
    bool pullOut(KWin::EffectWindow *window, bool group);
    void endLift();
    void checkThrownCards();
    void returnThrownCard(KWin::EffectWindow *window, bool present);
    void forgetCloseAsk(const KWin::EffectWindow *window);
    void updateKeyboardRoom(bool resting = false);
    [[nodiscard]] KWin::Window *keyboardRoomClient() const;
    [[nodiscard]] double keyboardRoomFor(const KWin::Window *client, double keyboardTop) const;
    void askKeyboardRoom(KWin::Window *client, double height);
    void putBackKeyboardRoom();
    void forgetManagedRestore(KWin::EffectWindow *window);
    void retireActiveIdentity(const KWin::EffectWindow *window);
    bool selectCardEntry(KWin::EffectWindow *window);
    void resetCardGrabState(KWin::EffectWindow *grabbed, bool stacked);
    void syncSelectedStackingOrder();
    void restoreOriginalStackingOrder();
    void liftSurfacesAboveCards(bool cardsElevated);

    CardStageHost *m_host;
    std::shared_ptr<const int> m_carrySourceIdentity = std::make_shared<const int>(0);
    quint64 m_restoreGeneration = 0;
    DeferredCommandGuard m_transferGuard;
    ActiveSettings m_settings;
    CardWorkspaceState<QPointer<KWin::EffectWindow>> m_workspace;
    struct PreviewOrigin {
        QPointer<KWin::EffectWindow> window;
        QRectF normalized;
        double rotation = 0.0;
        bool visible = true;
        double opacity = 1.0;
        int slot = 99;
    };
    QList<PreviewOrigin> m_previewOrigins;
    QElapsedTimer m_previewTransition;
    bool m_poseTransition = false;
    bool m_rowPageTransition = false;
    bool m_pickupTransition = false;
    int m_stackBrowseDirection = 0;
    QPointer<KWin::EffectWindow> m_stackBrowseOutgoing;
    double m_rowDisplacement = 0; // normalized shared horizontal travel
    // While a transition runs, a card that left the drawn row slides out to
    // where it now stands rather than vanishing.
    bool m_slideLeavers = false;
    RowMotion m_row;
    double m_rowDragOrigin = 0.0;
    QElapsedTimer m_motionClock;
    // The Active card's strip. `side` is where the arriving card comes from.
    struct ActiveSlideState {
        QPointer<KWin::EffectWindow> leaving;
        QPointer<KWin::EffectWindow> arriving;
        int side = 0;
        double pitch = 0.0;
        bool tracking = false;
        double position = 0.0;
        ActiveSlideMotion motion;
        QElapsedTimer clock;
        // A Stack narrowed in the middle steps in place as a deck rather
        // than as a strip; `side` is then 1 stepping on, -1 stepping back.
        bool deck = false;
        double cardWidth = 0.0;
    } m_activeSlide;
    [[nodiscard]] double activeSlidePosition() const;
    [[nodiscard]] double activeSlidePitch() const;
    void startActiveSlide(KWin::EffectWindow *leaving, KWin::EffectWindow *arriving, int side,
                          double from, double to, ActiveSlideMotion::Shape shape, int baseMs);
    void endActiveSlide();
    void continueActiveSlide(KWin::EffectWindow *leaving, int side);
    // The Active card's Stack, narrowed by the wheel, steps in place.
    void startStackStep(KWin::EffectWindow *leaving, int side);
    // The card a step of the Active card would bring, without taking it.
    [[nodiscard]] KWin::EffectWindow *activeStepPeek(int delta) const;
    bool m_scrubbing = false;
    int m_scrubApplied = 0;
    struct Lift {
        enum class Phase { None, Drag, Return, Throw };
        QPointer<KWin::EffectWindow> window;
        double y = 0.0;
        double velocity = 0.0; // pixels per second
        bool inStack = false;
        // A pane's card: a pull down takes it out of its layout.
        bool inGroup = false;
        Phase phase = Phase::None;
    };
    Lift m_lift;
    struct Thrown {
        QPointer<KWin::EffectWindow> window;
        QElapsedTimer since;
    };
    QList<Thrown> m_thrown;
    QTimer m_thrownTimer;
    // A flicked card's app, since it was asked to close and since it first drew
    // after that. One asking inside its own window draws its question; one
    // closing is gone before it has stayed long enough for a drawing to count.
    struct CloseAsk {
        QPointer<KWin::EffectWindow> window;
        QElapsedTimer asked;
        QElapsedTimer drew;
        QMetaObject::Connection damage;
    };
    QList<CloseAsk> m_closeAsks;
    // A card just closed in Spread; KWin's next activation is its hand-off.
    bool m_closeHandoff = false;
    QTimer m_arrivalTimer;
    QElapsedTimer m_arrivalWait;
    // When each window opened, on m_openingClock: a state it asks for within
    // OpeningStateGrace is its application restoring how it was left. At
    // sign-in several open at once, and any of them can be the Active card
    // when its own state arrives.
    QHash<const KWin::EffectWindow *, qint64> m_openedAt;
    QHash<const KWin::EffectWindow *, double> m_activeWidths;
    QPointer<KWin::EffectWindow> m_heldActiveWindow;
    std::optional<KWin::Rect> m_heldActivePlace;
    QElapsedTimer m_openingClock;
    static constexpr qint64 OpeningStateGrace = 2000;
    QPointer<KWin::EffectWindow> m_arrivalWindow;
    bool m_arrivalExpanding = false;
    QList<QPointer<KWin::EffectWindow>> m_originalCardStackingOrder;
    QList<QPointer<KWin::EffectWindow>> m_surfacesAboveCards;
    bool m_cardsElevated = false;
    QList<QPointer<KWin::EffectWindow>> m_bentoProjectionWindows;
    QHash<const KWin::EffectWindow *, QElapsedTimer> m_heldInPlace;
    // How often a window too big for the Active place was put back inside it.
    QHash<const KWin::EffectWindow *, int> m_liftedInPlace;
    // §2, A card that sizes itself: the size each has when it does not fill
    // the screen, and those waiting to be looked at.
    QHash<const KWin::EffectWindow *, OwnSizeRecord> m_ownSizes;
    QHash<const KWin::EffectWindow *, bool> m_ownSizeLooks;
    QList<QPointer<KWin::EffectWindow>> m_bentoProjectionPaneWindows;
    std::optional<BentoProjectionSession> m_bentoProjectionSession;
    QHash<const KWin::EffectWindow *, QList<QPointer<KWin::EffectWindow>>> m_paneStacks;
    // face in front of behind, in order, as one Stack of cards already here.
    bool restack(KWin::EffectWindow *face, const QList<KWin::EffectWindow *> &behind);
    // The same, for a held pane let go on another card, while it is held.
    bool detachProjectedPane(KWin::EffectWindow *pane);
    // §11, Connected: a pane's card leaves its Stack, and the Stack keeps the
    // pane: `card`, the Stack's next card, takes the pane's place in the layout
    // and the pane is a card of its own.
    bool handProjectedPaneTo(KWin::EffectWindow *pane, KWin::EffectWindow *card);
    ActiveRestoreSnapshot m_activeRestore;
    QPointer<KWin::EffectWindow> m_presentedActive;
    QPointer<KWin::EffectWindow> m_focusAfterActive;
    // The last two cards presented Active, newest first: what a side snap of
    // the Active card names as its partner (CARD-LIFECYCLE.md §3).
    QPointer<KWin::EffectWindow> m_usedActive;
    QPointer<KWin::EffectWindow> m_usedBefore;
    QList<ActiveRestoreSnapshot> m_parkedRestores;
    std::vector<std::unique_ptr<RestoredMinimization>> m_restoredMinimizations;
    bool m_applyingWindowState = false;
    QTimer m_activeSettleTimer;
    QTimer m_workAreaGrowTimer;
    // The Active card moved, at its own size, with a hidden panel peeking in
    // at one edge, its far edge tucked past the display's, rather than made
    // smaller: an application laid out again at a new height shows it in a
    // jump. A panel that stays past PeekStayMs is given its room for real.
    QPointer<KWin::EffectWindow> m_peekShifted; QRect m_peekHome;
    QTimer m_peekStay;
    // A card a layout's end grows into the Active place is grown live, as an
    // edge drag grows it: its app asked each size in turn once it has drawn
    // the last, and drawn as it draws, never from a kept picture.
    QTimer m_liveGrow;
    QElapsedTimer m_liveGrowSince;
    QPointer<KWin::EffectWindow> m_liveGrowWindow;
    QRectF m_liveGrowFrom, m_liveGrowTo, m_liveGrowAsked;
    QElapsedTimer m_liveGrowAskedAt;
    int m_liveGrowAsks = 0;
    void startLiveGrow(KWin::EffectWindow *window, const KWin::Rect &target);
    void stepLiveGrow();
public:
    [[nodiscard]] bool liveGrowing(const KWin::EffectWindow *window) const { return window && m_liveGrowWindow == window && m_liveGrow.isActive(); }
private:
    bool peekShift(KWin::EffectWindow *window, KWin::LogicalOutput *output, const KWin::Rect &current, const KWin::Rect &target);
    void endPeekShift();
    // The Active card drawn from the place it stood to the place the work
    // area gives it now, in step with the panel sliding in or out beside it:
    // the panel's own duration and curve. It is drawn into the moving place
    // from one picture the whole way; its client is asked for the new size
    // once, when making way is over or as growing starts.
    struct WorkAreaFollow {
        QPointer<KWin::EffectWindow> window;
        QRectF from;
        QRectF to;
        QSizeF asked; // the client's frame when the last size was asked for
        bool settled = false; // the last size has been asked for
        int duration = 0;
        QEasingCurve::Type curve = QEasingCurve::OutCubic;
        QElapsedTimer since;
    };
    std::optional<WorkAreaFollow> m_workAreaFollow;
    mutable QStringList m_workAreaFollowTrace;
    void drawWorkAreaFollow(KWin::EffectWindow *window, const KWin::Rect &target, bool grows);
    QTimer m_workAreaStep;
    void stepWorkAreaFollow();
    // Cards behind the Active one that a panel's room made smaller, given
    // their height back when the room is.
    QList<QPointer<KWin::EffectWindow>> m_workAreaShrunk;
    int m_activeSettleRemaining = 0;
    // The Active card's own placement while a keyboard is up, and the height it
    // stands at above the keys. The placement is where the card was when the
    // keyboard arrived, not one read from the work area, because the bottom
    // panels yield to the keyboard and the area grows while the room does not.
    struct KeyboardRoom {
        QPointer<KWin::EffectWindow> window;
        KWin::RectF base;
        double height = 0.0;
        double top = 0.0;
    };
    std::optional<KeyboardRoom> m_keyboardRoom;
    QTimer m_keyboardRoomTimer;
    QTimer m_keyboardRoomRelease;
    // Keys that vanish without saying where they are going may be back at
    // once, as the keyboard's handover blinks them: the room waits this long.
    QTimer m_keyboardRoomGrace;
    bool m_keyboardRoomReturnDue = false;
    // The keys are taken to rest once they have not moved for a moment, and
    // where they said they were going is kept until they do.
    QTimer m_keyboardRestTimer;
    QTimer m_keyboardHeadingTimer;
    std::optional<double> m_keyboardHeadingTop;
    QElapsedTimer m_keyboardHeadingSince;
    int m_keyboardHeadingDuration = 0;
    bool m_keyboardHeadingPending = false;
    // How long each application has taken to draw the size the keys asked of
    // it, and the ask still waiting to be drawn, so the next ask goes that
    // long before the keys come to rest.
    struct KeyboardRoomDraw {
        QPointer<KWin::EffectWindow> window;
        double from = 0.0;
        double to = 0.0;
        QElapsedTimer since;
    };
    std::optional<KeyboardRoomDraw> m_keyboardRoomDraw;
    QHash<QString, int> m_keyboardRoomDrawTimes;
    void noteKeyboardRoomDrawn(KWin::EffectWindow *window);
    CardPresentation m_presentation = CardPresentation::Spread;
    QPointF m_cardGrabOffset;
    QPointF m_cardGrabStart;
    KWin::Rect m_cardGrabTarget;
    double m_cardGrabRotation = 0.0;
    QElapsedTimer m_cardGrabScaleTimer;
    QString m_cardGrabDestinationOutput;
    bool m_cardGrabActive = false;
    // The row under a held card; CarryRow.h says how it moves.
    struct Carry {
        // What stands along the row without the held card: an entry, or, in
        // the Stack a card is being reordered in, one card of it.
        struct Item {
            int entry = -1;
            int cardId = 0;
        };
        std::vector<Item> items;
        // Each item's move aside for the gap, easing toward its place.
        std::vector<double> shifts;
        // The gap stays between these items: the whole row.
        int low = 0;
        int high = 0;
        // Held in its own Stack, the card stays over the Stack: `stack` is
        // its cards from front to back, and `paging` where the held one would
        // go, counted from the front.
        bool inStack = false;
        // Held still long enough, the Stack gathered under the held card and
        // goes whole: `gathered` its cards, raised under the held one, and
        // `gatherLift` how far above the finger the held card stood.
        bool gathered = false;
        QList<QPointer<KWin::EffectWindow>> gatheredCards;
        double gatherLift = 0.0;
        std::vector<int> stack;
        CarryStackPaging paging;
        double lift = 0.0;
        double position = 0.0;
        double scale = 1.0;
        // How wide the held card's place stands open, in pitches.
        double gapWidth = 1.0;
        double heldWidth = 0.0;
        CarryLean lean;
        // How far the finger leans the row, nothing in the middle.
        double depth = 0.0;
        // Pulled down, the row stands at one set zoom; it glides there from
        // `zoomFrom`, and back.
        bool zoomed = false;
        double zoomFrom = 1.0;
        QElapsedTimer zoomSince;
        // Come to rest over item `settle`, the row settles it under where the
        // held card's centre stood then, `settleX`.
        int settle = -1;
        double settleX = 0.0;
        // The card a held one rests on rises; it settles as it is left.
        double rise = 0.0;
        int riseIndex = -1;
        // Where on the card the finger holds it, as fractions of its size.
        QPointF grip;
        int heldIndex = 0;
        // The gap where the card was picked up, and where it is now.
        int home = 0;
        int gap = 0;
        QPointer<KWin::EffectWindow> selectedBefore;
        QPointer<KWin::EffectWindow> faceBefore;
        CarryAim aim;
        CarryAim candidate;
        QElapsedTimer candidateSince;
        // Sliding, the row stands closed up.
        bool sliding = false;
        bool moved = false;
        bool animating = false;
    };
    Carry m_carry;
    // Spread opening under three fingers, and let go short of halfway, its
    // way back to the Active card from `m_openReturnFrom`.
    std::optional<double> m_openProgress;
    double m_openReturnFrom = 0.0;
    QElapsedTimer m_openReturn;
    QTimer m_openReturnTimer;
    // A carried card let go lands in one move from the scale the row stood at.
    bool m_landTransition = false;
    double m_landScale = 1.0;
    QPointer<KWin::EffectWindow> m_landWindow;
    // A Stack parting for, paging under and closing after a card held in it
    // glides a little slower than other card motion.
    bool m_stackStepTransition = false;
    // The outline of a held Stack card's place fades out once it is let go.
    KWin::Rect m_stackOutlineRect;
    double m_stackOutlineFrom = 0.0;
    QElapsedTimer m_stackOutlineFade;
    // Spread was opened from the Bento layout, so going back resumes it.
    bool m_returnToGroup = false;
    // Spread was opened from the desktop, so going back returns there.
    bool m_returnToDesktop = false;
    // Cards held aside while the desktop is shown, and the windows returned
    // to it; activating one of those brings the desktop back.
    QList<QPointer<KWin::EffectWindow>> m_aside;
    // What keeps each card aside on the task list.
    QHash<const KWin::EffectWindow *, QMetaObject::Connection> m_asideListed;
    QList<QPointer<KWin::EffectWindow>> m_returnedToDesktop;
    // Cards let go because they asked to fill the screen; each comes back as
    // the Active card once it is restored (§2, Desktop).
    QList<QPointer<KWin::EffectWindow>> m_filledFromCards;
    void holdCardsAside();
    void bringCardsBack();
    double m_launcherGuestOffset = 0.0;
    double m_launcherGuestWidth = 0.0; // 0: protocol 3's footprint
    double m_launcherGuestHeight = 0.0;
    double m_launcherGuestTransitionFrom = 0.0;
    QElapsedTimer m_launcherGuestTransitionTimer;
    int m_launcherGuestPendingPage = 0;
    bool m_launcherGuestActive = false;
    bool m_launcherGuestArrival = false;
    int m_launcherGuestGroupCount = 0;
    int m_launcherGuestPrimarySide = 1;
    QPointer<KWin::EffectWindow> m_launcherGuestPrimaryWindow;
    QPointer<KWin::EffectWindow> m_launcherGuestSecondaryWindow;
    bool m_active = false;
};

} // namespace Kadunce
