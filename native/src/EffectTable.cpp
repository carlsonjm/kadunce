/*
    SPDX-FileCopyrightText: 2026 Jared Carlson
    SPDX-License-Identifier: GPL-2.0-or-later
*/

// Table and the workspaces it shows, the desktop preview and named desktops.
#include <KLocalizedString>
#include "EffectInternal.h"
#include "BringHere.h"
#include "OpenedFromWatch.h"

namespace Kadunce
{

namespace
{
// Off unless asked for (TESTING.md § Confirming the running build): what the
// pointer is over near a display's top edge, read on every motion there.
Q_LOGGING_CATEGORY(KaduncePointer, "kadunce.pointer", QtWarningMsg)
// The shape a window's border asks the pointer for; KWin 6.8 no longer exposes it, so it reads as none.
template<typename Window>
QByteArray borderCursorName(Window *window)
{
    if constexpr (requires { window->cursor().name(); }) return window->cursor().name();
    else return QByteArray();
}

const char *tableActionName(TableAction::Kind kind)
{
    switch (kind) {
    case TableAction::Kind::None: return "nothing";
    case TableAction::Kind::StayOpen: return "the tabs stay open";
    case TableAction::Kind::Close: return "cancelled";
    case TableAction::Kind::Enter: return "entered a workspace";
    case TableAction::Kind::Activate: return "opened a card";
    case TableAction::Kind::Move: return "moved a card";
    case TableAction::Kind::Create: return "made a workspace";
    case TableAction::Kind::New: return "made an empty workspace";
    case TableAction::Kind::Rename: return "renaming a workspace";
    case TableAction::Kind::OpenLayout: return "opened a Layout in a workspace of its own";
    case TableAction::Kind::Stack: return "stacked a card";
    case TableAction::Kind::TakeOut: return "took a card out of its Stack";
    }
    return "nothing";
}

// A saved Layout's line under its name on its card under +.
QString layoutWindowsLine(int windows)
{
    return i18np("1 window", "%1 windows", windows);
}

// The icon a desktop id's app shows, by name, or none.
QString appIconName(const QString &app)
{
    KService::Ptr service = app.isEmpty() ? KService::Ptr() : KService::serviceByDesktopName(app);
    if (!service && !app.isEmpty()) service = KService::serviceByStorageId(app + QStringLiteral(".desktop"));
    return service ? service->icon() : QString();
}

}

void Effect::handleDesktopChanged(KWin::VirtualDesktop *previous, KWin::VirtualDesktop *current)
{
    if (previous == current) return;
    if (current) m_unenteredDesktops.remove(current->id());
    // Table's own switches close it first; any other ends it.
    if (m_table.isOpen()) closeTable();
    // A switch made some other way ends a preview of a different desktop. A
    // commit keeps it, and the screen, until the switch has been announced.
    if (m_previewDesktop && current != m_previewDesktop) endDesktopPreview();
    // Nothing started on the desktop being left may still be in hand. Its
    // session keeps its cards and layouts exactly as they are.
    cancelInputForCardStage();
    m_currentSession = sessionFor(current);
    scopeTo(m_currentSession, m_scopedKey);
    showSentAhead(current);
    bool holding = false;
    for (KWin::LogicalOutput *output : KWin::effects->screens()) {
        if (!isCardDisplay(output)) continue;
        SessionScope scope(this, m_currentSession, stageKeyFor(output));
        setPagingShortcutsActive(m_cardStage->isActive());
        // Coming back finds the cards presented, not a Spread left open. It
        // cannot close on the way out: its cards are not on the desktop being shown.
        if (m_cardStage->isActive() && m_cardStage->presentation() == CardPresentation::Spread)
            toggleOwnedPresentation();
        if (m_cardStage->isActive()) holding = true;
    }
    // Windows that opened or arrived here while it was not shown become this
    // desktop's cards, as windows arriving on a display do.
    if (holding) scheduleCardDisplaySettle();
    // §3 for a display with no cards yet on this desktop: its windows become
    // cards, the one in use Active, as when Kadunce is switched on. The turn
    // lets KWin finish activating a window on the desktop it switched to. A
    // display presenting its layout starts no cards; what arrived there while
    // it was not shown waits behind the layout instead.
    QTimer::singleShot(0, this, [this, holding] {
        if (!holdDisplaysInCards(nullptr) && !holding) scheduleCardDisplaySettle();
    });
    scheduleDependentSync();
    observeCardOwnership();
    // The desktop just left may now be an empty, unnamed workspace.
    scheduleDissolve();
    Q_EMIT workspaceContextChanged();
}

void Effect::handleDesktopRemoved(KWin::VirtualDesktop *desktop)
{
    if (m_table.isOpen()) closeTable();
    if (desktop && m_namedDesktops.removeAll(desktop->id()) > 0) saveNamedDesktops();
    if (desktop) m_unenteredDesktops.remove(desktop->id());
    // A stack carried to it and not yet dealt goes with it.
    if (desktop) m_pendingDecks.remove(desktop->id());
    if (desktop) m_sentAhead.remove(desktop->id());
    // KWin has already moved the desktop's windows to a neighbour. Its session
    // lets them go as a release would, and the desktop they stand on now takes
    // them as its own (DesktopRemoval.h). Removing the desktop shown can come
    // before the switch away from it, or with none, so the desktop KWin shows
    // now is made current first.
    const QString id = desktop ? desktop->id() : QString();
    auto removed = m_sessions.find(id);
    KWin::VirtualDesktop *shown = KWin::effects->currentDesktop();
    const DesktopRemovalPlan plan = planDesktopRemoval(removed != m_sessions.end(), id,
        m_currentSession ? m_currentSession->desktopId : QString(), shown ? shown->id() : QString());
    if (!plan.release) return;
    if (plan.switchFirst) handleDesktopChanged(desktop, shown);
    {
        SessionScope scope(this, removed->second.get());
        if (hasActiveDesktopStage()) {
            m_desktopStage->stopPendingSettle();
            m_desktopStage->restoreAllSessions();
        }
        forEachDisplayStage([](CardStageController &stage) { stage.release(); });
    }
    if (plan.forget) m_sessions.erase(removed);
    scheduleCardDisplaySettle();
    observeCardOwnership();
    Q_EMIT workspaceContextChanged();
}

void Effect::handleWindowDesktopsChanged(KWin::EffectWindow *window)
{
    if (!window || window->isDeleted()) return;
    DesktopSession *holder = sessionHolding(window);
    if (holder
        && bringHereInstead(window, holder->desktop, applicationIdentity(window),
                            !m_openedFrom || m_openedFrom->personAskedFor(window),
                            m_openedFrom ? m_openedFrom->latestPress() : QString()))
        return;
    // A window a workspace holds that stands on a second one too: named, so
    // whatever put it there is found (it was KDE's own key on a pane).
    if (holder && !window->isOnAllDesktops() && window->desktops().size() > 1)
        qInfo() << "Kadunce" << Revision << logNameOf(window) << "held by workspace"
                << (holder->desktop ? holder->desktop->name() : QString()) << "now stands on"
                << window->desktops().size() << "workspaces; the focus is on"
                << (KWin::effects->activeWindow() ? logNameOf(KWin::effects->activeWindow()) : QStringLiteral("nothing"));
    if (holder && holder->desktop
        && (!window->isOnDesktop(holder->desktop) || window->isOnAllDesktops())) {
        SessionScope scope(this, holder);
        if (CardStageController *own = stageHolding(window)) (void)own->releaseCard(window);
        else {
            m_desktopStage->releaseWindow(window);
            // A pane sent to another desktop leaves the cards behind it here.
            for (const auto &display : holder->displays) display.second->cards->paneLeftWithoutCard(window);
        }
    }
    if (window->isOnCurrentDesktop()) {
        scheduleCardDisplaySettle();
        // An app brought here from another workspace, as KWin brings one asked
        // for from the dock or Search, arrives as a window opening here does:
        // the Active card of its display, the cards there behind it. Looked at
        // on the next turn, so a move Kadunce makes itself, a layout's or a
        // carry's, has admitted it first and this leaves it alone.
        const QPointer<KWin::EffectWindow> arrived(window);
        QTimer::singleShot(0, this, [this, arrived] {
            if (!arrived || arrived->isDeleted() || !arrived->isOnCurrentDesktop() || arrived->isOnAllDesktops()
                || arrived->isMinimized() || !isCardWindow(arrived) || sessionHolding(arrived)
                || m_layoutRun || m_bringBack || m_carriedWindow || !arrived->window()
                || !arrived->window()->readyForPainting()) return;
            SessionScope own(this, m_currentSession, stageKeyFor(arrived->screen()));
            if (m_desktopStage->managesWindow(arrived) || m_cardStage->liveCardIndex(arrived) >= 0) return;
            qInfo() << "Kadunce" << Revision << "takes" << logNameOf(arrived)
                    << "brought from another workspace onto" << (arrived->screen() ? arrived->screen()->name() : QString());
            if (!m_cardStage->isActive() && startTabletInCards(arrived)) return;
            (void)retireLayoutIntoSpreadGroup(arrived->screen());
            (void)m_cardStage->handleWindowAdded(arrived);
        });
    }
    syncDesktopPreview();
    scheduleDissolve();
    scheduleDependentSync();
    observeCardOwnership();
    Q_EMIT workspaceContextChanged();
}

bool Effect::hiddenOnOtherDesktop(const KWin::EffectWindow *window) const
{
    if (!window || window->isOnCurrentDesktop()) return false;
    const DesktopSession *holder = sessionHolding(window);
    const CardStageController *cards = holder ? holder->stageHolding(window) : nullptr;
    // A Spread left open there comes back as its Active card, so that card is
    // the one shown; a desktop presenting its layout shows only its panes.
    return holder && holder != m_currentSession && cards
        && !(cards->presentation() != CardPresentation::Bento && cards->selectedWindow() == window);
}

bool Effect::hiddenByDesktopPreview(const KWin::EffectWindow *window) const
{
    if (!m_previewDesktop || !window || window->isDeleted()) return false;
    if (window->isDock() || window->isDesktop() || window->isOnAllDesktops()
        || window == KWin::effects->inputPanel()) return false;
    if (!window->isOnDesktop(m_previewDesktop)) return true;
    // A desktop's cards show as it presents them: the card Table's finger is
    // on, or else its front card. Its panes and plain windows show as they are.
    const DesktopSession *holder = sessionHolding(window);
    const CardStageController *cards = holder ? holder->stageHolding(window) : nullptr;
    if (!cards) return false;
    if (m_previewCard && cards->liveCardIndex(m_previewCard) >= 0) return window != m_previewCard;
    return !(cards->presentation() != CardPresentation::Bento && cards->selectedWindow() == window);
}

void Effect::syncDesktopPreview()
{
    if (!m_previewDesktop) return;
    for (KWin::EffectWindow *window : KWin::effects->stackingOrder()) {
        const bool held = !window->isDeleted() && window->isOnDesktop(m_previewDesktop)
            && !window->isOnCurrentDesktop();
        if (held && !m_previewRefs.contains(window)) {
            m_previewRefs.insert(window,
                KWin::EffectWindowVisibleRef(window, KWin::EffectWindow::PAINT_DISABLED_BY_DESKTOP));
        } else if (!held) {
            m_previewRefs.remove(window);
        }
    }
}

void Effect::endDesktopPreview()
{
    if (!m_previewDesktop) return;
    m_previewDesktop.clear();
    m_previewCard.clear();
    m_previewRefs.clear();
    if (KWin::effects->activeFullScreenEffect() == this)
        KWin::effects->setActiveFullScreenEffect(nullptr);
    KWin::effects->addRepaintFull();
}

bool Effect::previewDesktop(const QString &desktopId)
{
    if (!callerMayDrive()) return false;
    KWin::VirtualDesktop *desktop = desktopId.isEmpty()
        ? nullptr : KWin::VirtualDesktopManager::self()->desktopForId(desktopId);
    if (!desktop || desktop == KWin::effects->currentDesktop()) {
        endDesktopPreview();
        return desktopId.isEmpty() || desktop;
    }
    // Another effect holding the screen, such as Overview, keeps it.
    if (KWin::effects->hasActiveFullScreenEffect()
        && KWin::effects->activeFullScreenEffect() != this) return false;
    showDesktopPreview(desktop, nullptr);
    return true;
}

void Effect::showDesktopPreview(KWin::VirtualDesktop *desktop, KWin::EffectWindow *card)
{
    if (!desktop) {
        endDesktopPreview();
        return;
    }
    if (m_previewDesktop == desktop && m_previewCard == card) return;
    if (KWin::effects->hasActiveFullScreenEffect()
        && KWin::effects->activeFullScreenEffect() != this) return;
    // Holding the screen is what makes KWin's switching effects stand aside
    // when the preview is committed (slide.cpp's desktopChanged).
    KWin::effects->setActiveFullScreenEffect(this);
    m_previewDesktop = desktop;
    m_previewCard = card;
    syncDesktopPreview();
    KWin::effects->addRepaintFull();
}

bool Effect::commitDesktopPreview()
{
    if (!callerMayDrive()) return false;
    if (!m_previewDesktop) return false;
    KWin::effects->setCurrentDesktop(m_previewDesktop);
    endDesktopPreview();
    return true;
}

double Effect::tablePull() const
{
    if (!m_table.scrubbing()) return 1.0;
    const double tabsBottom = m_tableLayout.tabsTop + m_tableLayout.row;
    return std::clamp(m_table.finger().y() / std::max(1.0, tabsBottom), 0.0, 1.0);
}

KWin::LogicalOutput *Effect::tableOutput() const
{
    return m_tableOutput ? m_tableOutput.data() : tabletOutput();
}

QRectF Effect::tableDisplay() const
{
    KWin::LogicalOutput *output = tableOutput();
    return output ? QRectF(output->geometry()) : QRectF();
}

qint64 Effect::tableNow() const
{
    return m_tableTime.isValid() ? m_tableTime.elapsed() : 0;
}

QList<Effect::TableWorkspace> Effect::tableWorkspaces()
{
    const auto stack = KWin::effects->stackingOrder();
    // What hangs in a workspace's row: an application's own window, not a
    // dialog, not one on every desktop, and not one kept out of the taskbar,
    // the pager or the task switcher, even when it is a card.
    const auto application = [](KWin::EffectWindow *window) {
        if (!window || window->isDeleted() || !window->window()) return false;
        const KWin::Window *client = window->window();
        return tableListsWindow({
            .normal = window->isNormalWindow(),
            .onAllDesktops = window->isOnAllDesktops(),
            .dependent = dependentLead(window) != nullptr,
            .skipSwitcher = client->skipSwitcher(),
            .skipTaskbar = client->skipTaskbar(),
            .skipPager = client->skipPager(),
        });
    };
    const auto cardOf = [this](KWin::EffectWindow *window) {
        TableCard card;
        card.windows.append(window);
        card.application = applicationDisplayName(window);
        card.title = titleUnderName(card.application, window->caption());
        card.icon = window->icon();
        return card;
    };
    QList<TableWorkspace> workspaces;
    for (KWin::VirtualDesktop *desktop : KWin::effects->desktops()) {
        TableWorkspace workspace;
        workspace.desktop = desktop;
        workspace.name = desktop->name();
        workspace.named = m_namedDesktops.contains(desktop->id());
        workspace.current = desktop == KWin::effects->currentDesktop();
        QSet<KWin::EffectWindow *> taken;
        const auto found = m_sessions.find(desktop->id());
        if (found != m_sessions.end()) {
            const DesktopSession *session = found->second.get();
            // Each display's cards, the primary display's first: its front
            // card first, then the rest in Spread's order.
            std::vector<const CardStageController *> stages;
            for (const auto &display : session->displays)
                if (display.first == m_cardOutputName || display.first.isEmpty())
                    stages.insert(stages.begin(), display.second->cards.get());
                else stages.push_back(display.second->cards.get());
            // A layout's panes are cards of their own, each with the Stack it
            // holds behind it, so the cards of a pane's Stack are not listed
            // again; listed after the cards, as before.
            QList<TableCard> paneCards;
            for (const auto &view : session->layouts->ownershipView()) {
                for (const quintptr pane : view.panes) {
                    auto *window = reinterpret_cast<KWin::EffectWindow *>(pane);
                    if (!window || window->isDeleted() || taken.contains(window) || !application(window)) continue;
                    TableCard card = cardOf(window);
                    taken.insert(window);
                    for (const CardStageController *cards : stages)
                        for (KWin::EffectWindow *member : cards->paneStack(window))
                            if (member && !member->isDeleted() && !taken.contains(member) && application(member)) {
                                card.windows.append(member);
                                taken.insert(member);
                            }
                    card.stacked = int(card.windows.size()) - 1;
                    paneCards.append(card);
                }
            }
            for (const CardStageController *cards : stages) {
                KWin::EffectWindow *front = cards->isActive() ? cards->selectedWindow() : nullptr;
                QList<KWin::EffectWindow *> ordered;
                if (front) ordered.append(front);
                for (const auto &window : cards->liveCards())
                    if (window && window != front) ordered.append(window);
                for (KWin::EffectWindow *window : std::as_const(ordered)) {
                    if (!window || window->isDeleted() || taken.contains(window)) continue;
                    // A stack is one card, its face in front, of the members
                    // Table lists.
                    QList<KWin::EffectWindow *> deck = cards->stackFrontToBack(window);
                    if (deck.isEmpty()) deck.append(window);
                    for (KWin::EffectWindow *member : std::as_const(deck)) taken.insert(member);
                    deck.removeIf([&application](KWin::EffectWindow *member) { return !application(member); });
                    if (deck.isEmpty()) continue;
                    TableCard card = cardOf(deck.first());
                    for (KWin::EffectWindow *member : std::as_const(deck))
                        if (member != card.windows.first()) card.windows.append(member);
                    card.stacked = int(card.windows.size()) - 1;
                    workspace.cards.append(card);
                }
            }
            workspace.cards.append(paneCards);
        }
        // A stack carried here whose windows are not cards yet is one card.
        const auto pending = m_pendingDecks.value(desktop->id());
        for (auto it = stack.crbegin(); it != stack.crend(); ++it) {
            KWin::EffectWindow *window = *it;
            if (!application(window) || taken.contains(window) || !window->isOnDesktop(desktop)) continue;
            QList<KWin::EffectWindow *> deck;
            for (const auto &carried : pending) {
                if (!carried.contains(window)) continue;
                for (const auto &member : carried)
                    if (member && application(member) && !taken.contains(member) && member->isOnDesktop(desktop))
                        deck.append(member);
            }
            TableCard card = cardOf(deck.isEmpty() ? window : deck.first());
            for (KWin::EffectWindow *member : std::as_const(deck))
                if (member != card.windows.first()) card.windows.append(member);
            card.stacked = int(card.windows.size()) - 1;
            for (const auto &member : std::as_const(card.windows)) taken.insert(member);
            workspace.cards.append(card);
        }
        // A card Table stacked onto one here from another workspace stands
        // with that Stack, in the order it will take, until the workspace is
        // shown and they become one.
        for (const auto &deck : pending) {
            int into = -1;
            for (int c = 0; c < workspace.cards.size(); ++c) {
                const bool held = std::any_of(deck.cbegin(), deck.cend(), [&](const auto &window) {
                    return window && workspace.cards[c].windows.contains(window); });
                if (!held) continue;
                if (into < 0) {
                    into = c;
                    continue;
                }
                for (const auto &window : std::as_const(workspace.cards[c].windows))
                    if (!workspace.cards[into].windows.contains(window)) workspace.cards[into].windows.append(window);
                workspace.cards.removeAt(c--);
            }
            if (into < 0) continue;
            TableCard &card = workspace.cards[into];
            const auto place = [&deck](const QPointer<KWin::EffectWindow> &window) {
                const auto found = std::find(deck.cbegin(), deck.cend(), window);
                return found == deck.cend() ? int(deck.size()) : int(found - deck.cbegin());
            };
            std::stable_sort(card.windows.begin(), card.windows.end(),
                [&place](const auto &a, const auto &b) { return place(a) < place(b); });
            if (KWin::EffectWindow *face = card.windows.first()) {
                const TableCard shown = cardOf(face);
                card.application = shown.application;
                card.title = shown.title;
                card.icon = shown.icon;
            }
            card.stacked = int(card.windows.size()) - 1;
        }
        // Each card's windows asleep, as Spread dims them.
        for (TableCard &card : workspace.cards) {
            card.asleep.clear();
            for (const auto &window : std::as_const(card.windows)) card.asleep.append(window && window->isMinimized());
        }
        // A workspace nothing has named shows the name of the application it
        // holds first, as one made by carrying a card to + does.
        // A name the person gave stays, New among them.
        const bool placeholder = !workspace.named && unnamedDesktop(workspace.name);
        if (placeholder && !workspace.cards.isEmpty())
            workspace.name = workspace.cards.first().application;
        // An empty one + made is New on its tab, as on the context line.
        else if (placeholder && workspace.name != newWorkspaceName()) workspace.name.clear();
        workspaces.append(workspace);
    }
    return workspaces;
}

void Effect::readTableWorkspaces()
{
    m_tableWorkspaces = tableWorkspaces();
    // The name each unnamed workspace shows becomes its own, saved once.
    bool renamed = false;
    for (const TableWorkspace &workspace : std::as_const(m_tableWorkspaces)) {
        if (!workspace.desktop || workspace.name.isEmpty() || workspace.named
            || workspace.name == workspace.desktop->name()
            || !unnamedDesktop(workspace.desktop->name())) continue;
        nameAfterApplication(workspace.desktop, workspace.name);
        renamed = true;
    }
    if (renamed) KWin::VirtualDesktopManager::self()->save();
}

void Effect::relayoutTable()
{
    QList<TableTabContent> tabs;
    QList<QList<TableCardContent>> cards;
    for (const auto &workspace : std::as_const(m_tableWorkspaces)) {
        const bool editing = m_tableRenaming == tabs.size();
        tabs.append({editing ? m_tableRenameText : workspace.name, workspace.current,
            int(std::min<qsizetype>(workspace.cards.size(), 4)), int(tabs.size()) + 1, editing});
        QList<TableCardContent> own;
        for (const auto &card : workspace.cards) {
            TableCardContent content{card.application, card.title, card.stacked};
            // A Stack's cards, front first, hang under it once it is rested on.
            if (card.windows.size() > 1)
                for (const auto &window : card.windows) {
                    const QString application = window ? applicationDisplayName(window) : QString();
                    content.members.append({application, window ? titleUnderName(application, window->caption()) : QString()});
                }
            own.append(content);
        }
        cards.append(own);
    }
    // KDE holds at most 25 desktops; at that, + goes.
    auto *manager = KWin::VirtualDesktopManager::self();
    const bool plus = manager->count() < manager->maximum();
    // A name cleared while it is typed offers to remove the workspace; KDE
    // keeps at least one.
    const bool removable = m_tableRenaming >= 0 && m_tableRenameText.trimmed().isEmpty() && manager->count() > 1;
    // With saved Layouts, + hangs a new empty workspace and each Layout as cards; with none it makes one at once.
    QList<TableCardContent> plusCards;
    const QList<TableSavedLayout> layouts = m_tableLayouts ? m_tableLayouts->layouts() : QList<TableSavedLayout>();
    if (plus && !layouts.isEmpty()) {
        plusCards.append({i18n("Empty workspace"), i18n("Nothing open"), 0});
        for (const TableSavedLayout &layout : layouts) plusCards.append({layout.name, layoutWindowsLine(layout.windows), 0});
    }
    m_tableLayout = layoutTable(tableDisplay().size(), tabs, cards, m_table.carrying() ? i18n("New") : QString(),
        tableEmptyHint(),
        TableMetrics{&TablePresenter::measure}, plus, removable ? i18n("Remove workspace") : QString(), plusCards,
        m_table.shownWorkspace(), m_table.shownCard());
    QList<double> tabCentres;
    for (const QRectF &tab : std::as_const(m_tableLayout.tabs)) tabCentres.append(tab.center().x());
    QList<QList<double>> cardCentres;
    for (const auto &row : std::as_const(m_tableLayout.cards)) {
        QList<double> centres;
        for (const QRectF &card : row) centres.append(card.center().x());
        cardCentres.append(centres);
    }
    QList<QList<QList<double>>> memberCentres;
    for (const auto &row : std::as_const(m_tableLayout.members)) {
        QList<QList<double>> stacks;
        for (const auto &stack : row) {
            QList<double> centres;
            for (const QRectF &card : stack) centres.append(card.center().x());
            stacks.append(centres);
        }
        memberCentres.append(stacks);
    }
    m_table.setLayout(tabCentres,
        plus ? m_tableLayout.plus.center().x() : std::numeric_limits<double>::quiet_NaN(), cardCentres, memberCentres);
    QList<double> plusCentres;
    for (const QRectF &card : std::as_const(m_tableLayout.plusCards)) plusCentres.append(card.center().x());
    m_table.setPlusCards(plusCentres);
    // Past the line just under the tabs the cards hang, past the one just
    // under the cards a card lifts, and above the tabs a lift cancels.
    const double height = tableDisplay().height();
    if (height > 0)
        m_table.setThresholds(m_tableLayout.depth / height, m_tableLayout.tabsTop / height, m_tableLayout.lift / height,
            m_tableLayout.membersLift / height);
}

void Effect::refreshTable()
{
    if (!m_table.isOpen()) return;
    if (m_tableLayout.slidesTo(m_table.shownWorkspace(), m_table.shownCard())) relayoutTable();
    KWin::LogicalOutput *output = tableOutput();
    if (!output) {
        closeTable();
        return;
    }
    const QRectF display = tableDisplay();
    const int shown = m_table.shownWorkspace();
    const bool shownValid = shown >= 0 && shown < m_tableWorkspaces.size();
    KWin::EffectWindow *shownCard = nullptr;
    if (shownValid && m_table.shownCard() >= 0 && m_table.shownCard() < m_tableWorkspaces[shown].cards.size()) {
        const TableCard &card = m_tableWorkspaces[shown].cards[m_table.shownCard()];
        // A Stack's hanging card is shown in its Stack's place.
        if (!card.windows.isEmpty()) shownCard = card.windows.value(std::max(0, m_table.shownMember()));
    }
    // Over Spread, the tabs leave Spread showing: a pull previews once it
    // reaches a workspace's cards, and a menu bar once a tap chooses
    // another workspace's tab.
    const bool keepSpread = m_tableOverSpread && m_table.level() == TableLevel::Tabs
        && (m_table.scrubbing() || shown == m_table.current());
    showDesktopPreview(shownValid && !keepSpread ? m_tableWorkspaces[shown].desktop.data() : nullptr,
        shownCard);

    QVariantMap model;
    model[QStringLiteral("row")] = m_tableLayout.row;
    model[QStringLiteral("cancelling")] = m_table.cancelling();
    model[QStringLiteral("carrying")] = m_table.carrying();
    // Float draws no line: the cards come up to meet a
    // finger nearing them, and the chosen one leans toward the lift line as
    // it is pulled there.
    const QPointF finger = m_table.finger();
    const double tabsBottom = m_tableLayout.tabsTop + m_tableLayout.row;
    double approach = 1.0;
    double lean = 0.0;
    if (m_table.scrubbing() && !m_table.carrying()) {
        if (m_table.level() == TableLevel::Tabs) {
            approach = std::clamp((finger.y() - tabsBottom) / std::max(1.0, m_tableLayout.depth - tabsBottom), 0.0, 1.0);
        } else if (m_table.level() == TableLevel::Members && m_table.member() >= 0) {
            const double middle = m_tableLayout.membersTop + m_tableLayout.cardHeight / 2.0;
            lean = std::clamp((finger.y() - middle) / std::max(1.0, m_tableLayout.membersLift - middle), 0.0, 1.0);
        } else if (m_table.card() >= 0) {
            const double middle = m_tableLayout.trayTop + m_tableLayout.cardHeight / 2.0;
            lean = std::clamp((finger.y() - middle) / std::max(1.0, m_tableLayout.lift - middle), 0.0, 1.0);
        }
    }
    model[QStringLiteral("approach")] = approach;
    model[QStringLiteral("lean")] = lean;
    // The finger quiets the screen as it pulls: during a
    // stroke the band's darkness follows how far it has come, full by the
    // tabs; a flick, the corner and the key bring it in on its own.
    model[QStringLiteral("scrubbing")] = m_table.scrubbing();
    model[QStringLiteral("pull")] = tablePull();
    // Letting go at the edge changes nothing, and says so beneath the tabs.
    // While a name is typed, the rule it serves is said beneath the tabs.
    model[QStringLiteral("hint")] = m_table.cancelling() ? i18n("Let go to cancel")
        : m_table.keyCarrying() ? i18n("Let go of Shift to set it down; Escape puts it back")
        : m_tableRenaming >= 0 ? i18n("A named workspace stays, even empty") : QString();
    model[QStringLiteral("hintY")] = tabsBottom + 12.0;
    switch (m_tableLayout.parts) {
    case TableTabParts::All: model[QStringLiteral("parts")] = QStringLiteral("all"); break;
    case TableTabParts::NoColours: model[QStringLiteral("parts")] = QStringLiteral("noColours"); break;
    case TableTabParts::NamesOnly: model[QStringLiteral("parts")] = QStringLiteral("namesOnly"); break;
    case TableTabParts::Numbers: model[QStringLiteral("parts")] = QStringLiteral("numbers"); break;
    }
    QVariantList tabs;
    for (int i = 0; i < m_tableWorkspaces.size() && i < m_tableLayout.tabs.size(); ++i) {
        const TableWorkspace &workspace = m_tableWorkspaces[i];
        const QRectF rect = m_tableLayout.tabs[i];
        QString state = QStringLiteral("idle");
        if (m_table.carrying() && m_table.over() == TableGesture::Over::Workspace && m_table.overWorkspace() == i)
            state = QStringLiteral("target");
        else if (m_table.level() == TableLevel::Cards && m_table.locked() == i) state = QStringLiteral("locked");
        else if (m_table.hovered() == i) state = QStringLiteral("hover");
        QVariantList icons;
        for (int c = 0; c < workspace.cards.size() && c < 4; ++c) icons.append(QVariant::fromValue(workspace.cards[c].icon));
        tabs.append(QVariantMap{
            {QStringLiteral("x"), rect.x()}, {QStringLiteral("y"), rect.y()},
            {QStringLiteral("width"), rect.width()}, {QStringLiteral("height"), rect.height()},
            {QStringLiteral("name"), workspace.name}, {QStringLiteral("nameWidth"), m_tableLayout.nameWidths.value(i)},
            {QStringLiteral("number"), i + 1},
            {QStringLiteral("current"), workspace.current},
            {QStringLiteral("state"), state}, {QStringLiteral("icons"), icons},
            {QStringLiteral("editing"), m_tableRenaming == i},
        });
    }
    model[QStringLiteral("tabs")] = tabs;
    const QRectF remove = m_tableLayout.remove;
    model[QStringLiteral("remove")] = QVariantMap{
        {QStringLiteral("visible"), !remove.isEmpty()},
        {QStringLiteral("x"), remove.x()}, {QStringLiteral("y"), remove.y()},
        {QStringLiteral("width"), remove.width()}, {QStringLiteral("height"), remove.height()},
        {QStringLiteral("label"), i18n("Remove workspace")},
    };
    const QRectF plus = m_tableLayout.plus;
    model[QStringLiteral("plus")] = QVariantMap{
        {QStringLiteral("visible"), !plus.isEmpty()},
        {QStringLiteral("x"), plus.x()}, {QStringLiteral("y"), plus.y()},
        {QStringLiteral("width"), plus.width()}, {QStringLiteral("height"), plus.height()},
        {QStringLiteral("label"), m_table.carrying() ? i18n("New") : QString()},
        {QStringLiteral("hover"), m_table.onPlus()},
        {QStringLiteral("target"), m_table.carrying() && m_table.over() == TableGesture::Over::Plus},
    };
    const int tray = m_table.trayWorkspace();
    QVariantList cards;
    if (tray >= 0 && tray < m_tableWorkspaces.size() && tray < m_tableLayout.cards.size()) {
        const auto &rects = m_tableLayout.cards[tray];
        for (int i = 0; i < rects.size() && i < m_tableWorkspaces[tray].cards.size(); ++i) {
            const TableCard &card = m_tableWorkspaces[tray].cards[i];
            cards.append(QVariantMap{
                {QStringLiteral("x"), rects[i].x()}, {QStringLiteral("y"), rects[i].y()},
                {QStringLiteral("width"), rects[i].width()}, {QStringLiteral("height"), rects[i].height()},
                {QStringLiteral("application"), card.application}, {QStringLiteral("title"), card.title},
                {QStringLiteral("textWidth"), m_tableLayout.textWidths[tray].value(i)},
                {QStringLiteral("icon"), QVariant::fromValue(card.icon)},
                {QStringLiteral("stacked"), std::min(card.stacked, TableSizes::SliversShown)},
                {QStringLiteral("chosen"), m_table.level() != TableLevel::Tabs && m_table.card() == i},
                // A card of a Stack carried out leaves its Stack in place.
                {QStringLiteral("carried"), m_table.carrying() && m_table.carryFrom() == tray && m_table.carryCard() == i
                                                && m_table.carryMember() < 0},
                {QStringLiteral("asleep"), card.asleep.value(0)},
                {QStringLiteral("hung"), m_table.membersOf() == i},
                {QStringLiteral("aimed"), m_table.aim() == i},
                {QStringLiteral("armed"), m_table.aim() == i && m_table.aimArmed()},
            });
        }
        // A Stack rested on: its cards hang under it, front first.
        const int stack = m_table.membersOf();
        if (stack >= 0 && stack < m_tableWorkspaces[tray].cards.size() && tray < m_tableLayout.members.size()
            && stack < m_tableLayout.members[tray].size()) {
            const TableCard &card = m_tableWorkspaces[tray].cards[stack];
            const auto &rects = m_tableLayout.members[tray][stack];
            QVariantList members;
            for (int j = 0; j < rects.size() && j < card.windows.size(); ++j) {
                KWin::EffectWindow *window = card.windows[j];
                if (!window) continue;
                const QString application = applicationDisplayName(window);
                members.append(QVariantMap{
                    {QStringLiteral("x"), rects[j].x()}, {QStringLiteral("y"), rects[j].y()},
                    {QStringLiteral("width"), rects[j].width()}, {QStringLiteral("height"), rects[j].height()},
                    {QStringLiteral("application"), application},
                    {QStringLiteral("title"), titleUnderName(application, window->caption())},
                    {QStringLiteral("textWidth"), m_tableLayout.memberTextWidths[tray][stack].value(j)},
                    {QStringLiteral("icon"), QVariant::fromValue(window->icon())},
                    {QStringLiteral("place"), j + 1}, {QStringLiteral("count"), int(card.windows.size())},
                    {QStringLiteral("front"), j == 0},
                    {QStringLiteral("asleep"), card.asleep.value(j)},
                    {QStringLiteral("chosen"), m_table.member() == j},
                    {QStringLiteral("carried"), m_table.carrying() && m_table.carryFrom() == tray
                                                    && m_table.carryCard() == stack && m_table.carryMember() == j},
                });
            }
            model[QStringLiteral("members")] = members;
        }
        if (m_tableWorkspaces[tray].cards.isEmpty()) {
            const QRectF empty = m_tableLayout.empty.value(tray);
            model[QStringLiteral("empty")] = QVariantMap{
                {QStringLiteral("visible"), true}, {QStringLiteral("x"), empty.x()}, {QStringLiteral("y"), empty.y()},
                {QStringLiteral("width"), empty.width()}, {QStringLiteral("height"), empty.height()},
                {QStringLiteral("text"), m_tableWorkspaces[tray].named ? i18n("Empty. Named, so it stays.") : tableEmptyHint()},
            };
        }
    }
    // Under +, the empty workspace and each saved Layout as a card, the
    // Layout's picture of its desk rising inside it as it is chosen.
    if (m_table.plusTray() && m_tableLayouts) {
        const QList<TableSavedLayout> &layouts = m_tableLayouts->layouts();
        const auto &rects = m_tableLayout.plusCards;
        for (int i = 0; i < rects.size() && i < m_tableLayout.plusContents.size(); ++i) {
            const TableCardContent &content = m_tableLayout.plusContents[i];
            const TableSavedLayout *layout = i > 0 && i - 1 < layouts.size() ? &layouts[i - 1] : nullptr;
            QVariantMap picture;
            if (layout && layout->aspect > 0.0) {
                const auto box = [](const QRectF &rect) {
                    return QVariantMap{{QStringLiteral("x"), rect.x()}, {QStringLiteral("y"), rect.y()},
                                       {QStringLiteral("w"), rect.width()}, {QStringLiteral("h"), rect.height()}};
                };
                QVariantList displays;
                for (const QRectF &display : layout->displays) displays.append(box(display));
                QVariantList windows;
                for (int w = 0; w < layout->pictured.size(); ++w) {
                    QVariantMap window = box(layout->pictured[w]);
                    window[QStringLiteral("icon")] = appIconName(layout->picturedApps.value(w));
                    windows.append(window);
                }
                picture = QVariantMap{{QStringLiteral("aspect"), layout->aspect},
                                      {QStringLiteral("displays"), displays}, {QStringLiteral("windows"), windows}};
            }
            cards.append(QVariantMap{
                {QStringLiteral("x"), rects[i].x()}, {QStringLiteral("y"), rects[i].y()},
                {QStringLiteral("width"), rects[i].width()}, {QStringLiteral("height"), rects[i].height()},
                {QStringLiteral("application"), content.application}, {QStringLiteral("title"), content.title},
                {QStringLiteral("textWidth"), m_tableLayout.plusTextWidths.value(i)},
                {QStringLiteral("icon"), layout ? appIconName(layout->frontApp) : QString()},
                {QStringLiteral("glyph"), layout ? QString() : QStringLiteral("plus")},
                {QStringLiteral("picture"), picture},
                {QStringLiteral("stacked"), 0},
                {QStringLiteral("chosen"), m_table.plusCard() == i},
                {QStringLiteral("carried"), false},
            });
        }
    }
    model[QStringLiteral("cards")] = cards;
    // Spread's hold to stack, as long as it takes there.
    model[QStringLiteral("aimMs")] = int(carryJoinDwell());
    // The card in hand is the card itself, hanging from the finger by its top
    // edge and never higher than just under the tabs, so the tab it is carried
    // to stays in view.
    const int from = m_table.carryFrom();
    const int held = m_table.carryCard();
    if (m_table.carrying() && from >= 0 && from < m_tableWorkspaces.size() && from < m_tableLayout.cards.size()
        && held >= 0 && held < m_tableWorkspaces[from].cards.size() && held < m_tableLayout.cards[from].size()) {
        const TableCard &stack = m_tableWorkspaces[from].cards[held];
        // A card of a Stack carried out is that card alone.
        const int member = m_table.carryMember();
        const bool out = member >= 0 && member < stack.windows.size() && stack.windows[member]
            && from < m_tableLayout.members.size() && held < m_tableLayout.members[from].size()
            && member < m_tableLayout.members[from][held].size();
        TableCard card = stack;
        if (out) {
            KWin::EffectWindow *window = stack.windows[member];
            card.windows = {window};
            card.application = applicationDisplayName(window);
            card.title = titleUnderName(card.application, window->caption());
            card.icon = window->icon();
            card.stacked = 0;
        }
        const QRectF rect = out ? m_tableLayout.members[from][held][member] : m_tableLayout.cards[from][held];
        // The keys hang it under the tab or + it is over.
        QPointF hand = finger;
        if (m_table.keyCarrying()) {
            const int over = m_table.overWorkspace();
            const QRectF place = m_table.over() == TableGesture::Over::Plus ? m_tableLayout.plus
                : m_tableLayout.tabs.value(over);
            hand = QPointF(place.center().x(), tabsBottom + 20.0);
        }
        m_tableCarried = QVariantMap{
            {QStringLiteral("x"), hand.x() - rect.width() / 2.0},
            {QStringLiteral("y"), std::max(hand.y() - 12.0, tabsBottom + 8.0)},
            {QStringLiteral("keys"), m_table.keyCarrying()},
            {QStringLiteral("width"), rect.width()}, {QStringLiteral("height"), rect.height()},
            {QStringLiteral("textWidth"), out ? m_tableLayout.memberTextWidths[from][held].value(member)
                                              : m_tableLayout.textWidths[from].value(held)},
            {QStringLiteral("application"), card.application}, {QStringLiteral("title"), card.title},
            {QStringLiteral("icon"), QVariant::fromValue(card.icon)},
            {QStringLiteral("stacked"), std::min(card.stacked, TableSizes::SliversShown)},
        };
        model[QStringLiteral("carried")] = m_tableCarried;
    }
    model[QStringLiteral("drop")] = m_tableDrop;
    if (!m_tablePresenter) m_tablePresenter = std::make_unique<TablePresenter>();
    m_tablePresenterOutput = output;
    m_tablePresenter->show(display.toRect(), output->scale(), model);
    m_tableLine = tableLine();
    syncSpokenLine();
}

QString Effect::tableEmptyHint() const { // by what reached Table last: a finger holds, a pointer right-clicks
    return m_tablePressTouch ? i18n("Empty, hold its tab to name it") : i18n("Empty, right click to name it"); }

void Effect::openTable(bool sticky, KWin::LogicalOutput *output)
{
    if (m_table.isOpen()) return;
    m_tableOutput = output ? output : tabletOutput();
    if (!m_tableOutput) return;
    m_tablePressTouch = false; // a finger's pull says so after this
    // Nothing begun elsewhere may still be in hand.
    if (m_carryRuntime) m_carryRuntime->cancel();
    readTableWorkspaces();
    int current = -1;
    for (int i = 0; i < m_tableWorkspaces.size(); ++i)
        if (m_tableWorkspaces[i].current) current = i;
    if (current < 0) return;
    m_tableTime.start();
    m_tableOverSpread = m_cardStage->isActive()
        && m_cardStage->presentation() == CardPresentation::Spread;
    m_table.open(current, tableNow(), sticky);
    m_tableKeyboard = KWin::effects->grabKeyboard(this);
    quietCardGap(KWin::effects->cursorPos());
    relayoutTable();
    refreshTable();
    // A Table button elsewhere, the dock's among them, shows Table open.
    Q_EMIT workspaceContextChanged();
}

void Effect::closeTable()
{
    m_table.close();
    finishTable();
}

void Effect::finishTable()
{
    m_tableHold.stop();
    m_tableRest.stop();
    m_tableAim.stop();
    endTableRename(false);
    if (m_tableKeyboard) KWin::effects->ungrabKeyboard();
    m_tableKeyboard = false;
    m_tableOutput.clear();
    m_tableOverSpread = false;
    endDesktopPreview();
    m_tableCarried.clear();
    m_tableDrop.clear();
    if (m_tablePresenter) m_tablePresenter->close();
    quietCardGap(KWin::effects->cursorPos());
    scheduleDissolve();
    Q_EMIT workspaceContextChanged();
}

int Effect::tableCardAt(const QPointF &local) const
{
    const int tray = m_table.trayWorkspace();
    if (tray < 0 || tray >= m_tableLayout.cards.size()) return -1;
    const auto &cards = m_tableLayout.cards[tray];
    for (int i = 0; i < cards.size(); ++i)
        if (cards[i].contains(local)) return i;
    return -1;
}

TableHit Effect::tableHitAt(const QPointF &local) const
{
    TableHit hit;
    for (int i = 0; i < m_tableLayout.tabs.size(); ++i)
        if (m_tableLayout.tabs[i].contains(local)) hit.tab = i;
    hit.plus = !m_tableLayout.plus.isEmpty() && m_tableLayout.plus.contains(local);
    hit.card = tableCardAt(local);
    if (m_table.plusTray())
        for (int i = 0; i < m_tableLayout.plusCards.size(); ++i)
            if (m_tableLayout.plusCards[i].contains(local)) hit.plusCard = i;
    const int tray = m_table.trayWorkspace();
    if (const int stack = m_table.membersOf(); stack >= 0 && tray >= 0 && tray < m_tableLayout.members.size()
        && stack < m_tableLayout.members[tray].size())
        for (int i = 0; i < m_tableLayout.members[tray][stack].size(); ++i)
            if (m_tableLayout.members[tray][stack][i].contains(local)) hit.member = i;
    const bool onEmpty = tray >= 0 && m_tableLayout.empty.value(tray).contains(local);
    hit.insideRows = hit.tab >= 0 || hit.plus || hit.card >= 0 || hit.plusCard >= 0 || hit.member >= 0 || onEmpty
        || (local.y() >= m_tableLayout.tabsTop && local.y() <= m_tableLayout.tabsTop + m_tableLayout.row);
    return hit;
}

bool Effect::aboveActiveCardForInput(const QPointF &position) const
{
    if (!m_cardStage->isActive() || m_cardStage->presentation() != CardPresentation::Active) return false;
    const KWin::EffectWindow *front = m_cardStage->selectedWindow();
    return front && !front->isDeleted() && isTabletPoint(position)
        && position.y() < front->frameGeometry().top();
}

void Effect::beginTableFromInput(const QPointF &position)
{
    // Table comes down where the finger pulls it, on that touchscreen's display.
    openTable(false, KWin::effects->screenAt(position.toPoint()));
    m_tablePressTouch = true; m_tableStrokeFrom = position;
}

void Effect::pressTableFromInput(const QPointF &position, bool touch)
{
    // While a name is typed, a press only says where the next lift is.
    if (m_tableRenaming >= 0) {
        m_tableRenamePress = true;
        return;
    }
    const QPointF local = position - tableDisplay().topLeft();
    const TableHit hit = tableHitAt(local);
    m_tablePressTouch = touch;
    m_table.press(local, hit.member >= 0 ? -1 : tableCardAt(local), hit.tab, tableNow(), hit.plusCard, hit.member);
    if (m_table.sticky() && hit.tab >= 0) m_tableHold.start(m_table.config().holdMs);
    else m_tableHold.stop();
    restTable();
    refreshTable();
}

void Effect::contextTableFromInput(const QPointF &position)
{
    if (!m_table.isOpen()) return;
    if (m_tableRenaming >= 0) {
        endTableRename(true);
        return;
    }
    const TableAction action = m_table.contextOn(tableHitAt(position - tableDisplay().topLeft()).tab);
    if (action.kind == TableAction::Kind::Rename) beginTableRename(action.workspace, false);
}

void Effect::moveTableFromInput(const QPointF &position)
{
    if (!m_table.isOpen() || m_tableRenaming >= 0) return;
    const QRectF display = tableDisplay();
    const QPointF local = position - display.topLeft();
    const bool carrying = m_table.carrying();
    m_table.move(local, display.height() > 0 ? local.y() / display.height() : 0.0);
    if (!carrying && m_table.carrying()) {
        const int from = m_table.carryFrom();
        const int card = m_table.carryCard();
        if (from < 0 || from >= m_tableWorkspaces.size() || card < 0 || card >= m_tableWorkspaces[from].cards.size()) {
            m_table.refuseCarry();
        }
    }
    if (carrying != m_table.carrying()) relayoutTable();
    aimTable();
    restTable();
    refreshTable();
}

void Effect::releaseTableFromInput(const QPointF &position)
{
    if (!m_table.isOpen()) return;
    m_tableHold.stop();
    m_tableRest.stop();
    m_tableAim.stop();
    const QPointF local = position - tableDisplay().topLeft();
    if (m_tableRenaming >= 0) {
        // The finger that held the tab lets go and the name waits to be
        // typed. A later tap on Remove removes the workspace, on the tab
        // leaves the typing alone, and anywhere else keeps what was typed.
        if (!m_tableRenamePress) {
            (void)m_table.release(local, tableNow());
            return;
        }
        m_tableRenamePress = false;
        if (!m_tableLayout.remove.isEmpty() && m_tableLayout.remove.contains(local)) removeTableWorkspace(m_tableRenaming);
        else if (!m_tableLayout.tabs.value(m_tableRenaming).contains(local)) endTableRename(true);
        return;
    }
    const bool carrying = m_table.carrying();
    const bool stroke = m_table.scrubbing();
    const bool onCards = m_table.level() == TableLevel::Cards;
    const qint64 held = tableNow();
    const TableAction action = m_table.release(local, held, tableHitAt(local));
    // Each stroke says how it went, so one that surprised the hand can be
    // read back against the lines it crossed.
    if (stroke) {
        qInfo() << "Kadunce Table stroke" << held << "ms," << (position.y() - m_tableStrokeFrom.y())
                << "px down, let go" << (carrying ? "carrying a card" : onCards ? "on the cards" : "on the tabs")
                << "with the cards line at" << m_tableLayout.depth << "and the lift line at" << m_tableLayout.lift
                << ":" << tableActionName(action.kind);
    }
    if (carrying && m_table.isOpen()) relayoutTable();
    applyTableAction(action);
}

void Effect::cancelTableFromInput()
{
    closeTable();
}

void Effect::hoverTableFromInput(const QPointF &position)
{
    if (!m_table.isOpen() || !m_table.sticky()) return;
    const TableHit hit = tableHitAt(position - tableDisplay().topLeft());
    if (hit.tab < 0 && hit.card < 0 && !hit.plus && hit.plusCard < 0 && hit.member < 0) return;
    const int shown = m_table.shownWorkspace();
    const int card = m_table.shownCard();
    const TableLevel level = m_table.level();
    const bool onPlus = m_table.onPlus();
    const int plusCard = m_table.plusCard();
    const int member = m_table.member();
    const int stack = m_table.membersOf();
    m_table.hover(hit.tab, hit.tab >= 0 || hit.member >= 0 ? -1 : hit.card, hit.plus, hit.plusCard, hit.member);
    restTable();
    if (shown != m_table.shownWorkspace() || card != m_table.shownCard() || level != m_table.level()
        || onPlus != m_table.onPlus() || plusCard != m_table.plusCard() || member != m_table.member()
        || stack != m_table.membersOf())
        refreshTable();
}

void Effect::wheelTableFromInput(int steps)
{
    if (!m_table.isOpen() || m_table.down()) return;
    m_table.step(steps);
    restTable();
    refreshTable();
}

void Effect::pointerMovedForInput(const QPointF &position)
{
    m_pointerResting = false;
    quietCardGap(position);
    tracePointerAtTop(position);
    // Each arrival at a display's top-left corner says whether Table opened,
    // so a push that did not open it can be read back.
    KWin::LogicalOutput *corner = nullptr;
    for (KWin::LogicalOutput *output : KWin::effects->screens()) {
        const KWin::Rect geometry = output->geometry();
        if (std::abs(position.x() - geometry.x()) < 3.0 && std::abs(position.y() - geometry.y()) < 3.0) corner = output;
    }
    if (corner == m_pointerCorner) return;
    m_pointerCorner = corner;
    if (!corner) return;
    qInfo() << "Kadunce pointer reached the top-left corner of" << corner->name() << "at" << position
            << (m_table.isOpen() ? "with Table open" : "");
    QTimer::singleShot(600, this, [this] {
        qInfo() << "Kadunce Table" << (m_table.isOpen() ? "is open" : "did not open")
                << "0.6 s after the pointer reached a corner; it is at" << KWin::effects->cursorPos();
    });
}

void Effect::tracePointerAtTop(const QPointF &position)
{
    // Nothing is read for a log no one asked for.
    if (!KaduncePointer().isInfoEnabled()) return;
    // Near a display's top edge, each change in what the pointer is over, or
    // in the image it shows, is logged, so a pointer changing shape there can
    // be read back. A client sets its own pointer after
    // the motion that asked for it, so a change shows on the next motion.
    bool nearTop = false;
    for (KWin::LogicalOutput *output : KWin::effects->screens()) {
        const KWin::Rect geometry = output->geometry();
        if (position.x() >= geometry.x() && position.x() < geometry.x() + geometry.width()
            && position.y() >= geometry.y() && position.y() < geometry.y() + 40.0) nearTop = true;
    }
    if (!nearTop) {
        m_topPointer.clear();
        return;
    }
    KWin::Window *under = KWin::input()->findToplevel(position);
    const KWin::PlatformCursorImage cursor = KWin::effects->cursorImage();
    const QImage image = cursor.image();
    const size_t picture = image.isNull() ? 0 : qHashBits(image.constBits(), size_t(image.sizeInBytes()));
    const QByteArray border = under ? borderCursorName(under) : QByteArray();
    const QString seen = QStringLiteral("%1 %2 %3").arg(quintptr(under)).arg(QString::fromLatin1(border)).arg(picture);
    // An animated pointer changes its image by itself, so the log is held
    // to one line in 150 ms.
    if (seen == m_topPointer || (m_topPointerLogged.isValid() && m_topPointerLogged.elapsed() < 150)) return;
    m_topPointer = seen;
    m_topPointerLogged.start();
    const bool inside = under && under->frameGeometry().contains(position);
    qCInfo(KaduncePointer).nospace() << "Kadunce pointer near the top at " << position << " is over "
                      << (under ? logNameOf(under) : QStringLiteral("nothing"))
                      << (under ? (inside ? " inside its frame " : " outside its frame, in its input margin ") : " ")
                      << (under ? under->frameGeometry() : KWin::RectF())
                      << "; its border asks for " << (border.isEmpty() ? QByteArrayLiteral("no shape") : border)
                      << "; the pointer shows image " << picture << " with hot spot " << cursor.hotSpot()
                      << " at " << image.size();
}

void Effect::followTableGesture(qreal progress, KWin::LogicalOutput *output)
{
    if (m_tableGestureDone || progress <= 0.5) return;
    m_tableGestureDone = true;
    if (m_table.isOpen()) {
        if (!m_table.down()) closeTable();
        return;
    }
    openTable(true, output);
}

void Effect::toggleTable()
{
    if (!callerMayDrive()) return;
    if (m_table.isOpen()) {
        if (!m_table.down()) closeTable();
        return;
    }
    openTable(true, KWin::effects->screenAt(KWin::effects->cursorPos().toPoint()));
}

bool Effect::borderActivated(KWin::ElectricBorder border)
{
    if (border != KWin::ElectricTopLeft) return false;
    qInfo() << "Kadunce Table's corner fired at" << KWin::effects->cursorPos();
    if (!m_table.isOpen())
        openTable(true, KWin::effects->screenAt(KWin::effects->cursorPos().toPoint()));
    return true;
}

void Effect::grabbedKeyboardEvent(QKeyEvent *event)
{
    if (!m_table.isOpen()) return;
    if (m_tableRenaming >= 0) {
        // Enter keeps the name typed, Escape leaves the old one, and every
        // other key is the name's.
        const bool press = event->type() == QEvent::KeyPress;
        if (press && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)) endTableRename(true);
        else if (press && event->key() == Qt::Key_Escape) endTableRename(false);
        else if (m_tablePresenter) m_tablePresenter->forwardKey(event);
        return;
    }
    using Key = TableGesture::Key;
    // Shift let go sets down the card its arrows carry.
    if (event->type() == QEvent::KeyRelease && event->key() == Qt::Key_Shift && m_table.keyCarrying()) {
        applyTableKey(Key::Drop);
        return;
    }
    if (event->type() != QEvent::KeyPress) return;
    const bool shift = event->modifiers() & Qt::ShiftModifier;
    const bool meta = event->modifiers() & Qt::MetaModifier;
    std::optional<Key> key;
    switch (event->key()) {
    case Qt::Key_Left: key = shift ? Key::CarryLeft : Key::Left; break;
    case Qt::Key_Right: key = shift ? Key::CarryRight : Key::Right; break;
    case Qt::Key_Up: key = Key::Up; break;
    case Qt::Key_Down: key = Key::Down; break;
    case Qt::Key_S: if (meta && shift) key = Key::TakeOut; break; // out of its Stack
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_Space: key = Key::Enter; break;
    case Qt::Key_Escape: key = Key::Escape; break;
    case Qt::Key_F2: key = Key::Rename; break;
    default: break;
    }
    // Keys wait while a finger or a button is on Table.
    if (!key || m_table.down()) return;
    applyTableKey(*key);
}

void Effect::applyTableKey(TableGesture::Key key)
{
    const bool carrying = m_table.carrying();
    const TableAction action = m_table.key(key);
    if (!carrying && m_table.carrying()) {
        const int from = m_table.carryFrom();
        const int card = m_table.carryCard();
        if (from < 0 || from >= m_tableWorkspaces.size() || card < 0 || card >= m_tableWorkspaces[from].cards.size())
            m_table.refuseCarry();
    }
    if (carrying != m_table.carrying() && m_table.isOpen()) relayoutTable();
    restTable();
    applyTableAction(action);
}

void Effect::connectTableTimers()
{
    // A menu bar's tab held still becomes a rename.
    m_tableHold.setSingleShot(true);
    m_tableHold.setTimerType(Qt::PreciseTimer);
    connect(&m_tableHold, &QTimer::timeout, this, [this] {
        const TableAction action = m_table.hold(tableNow());
        if (action.kind == TableAction::Kind::Rename) beginTableRename(action.workspace, m_tablePressTouch);
        else if (const qint64 left = m_table.holdLeft(tableNow()); left > 0) m_tableHold.start(int(left));
    });
    // A Stack rested on hangs its cards; a card held over another arms to stack.
    m_tableRest.setSingleShot(true);
    m_tableRest.setInterval(150);
    connect(&m_tableRest, &QTimer::timeout, this, [this] {
        if (m_table.hangMembers()) refreshTable();
    });
    m_tableAim.setSingleShot(true);
    m_tableAim.setTimerType(Qt::PreciseTimer);
    connect(&m_tableAim, &QTimer::timeout, this, [this] {
        m_table.armAim();
        refreshTable();
    });
}

void Effect::restTable()
{
    if (!m_table.wantsRest()) {
        m_tableRest.stop();
        m_tableRestFor = -1;
        return;
    }
    const int resting = m_table.locked() * 1000 + m_table.card();
    if (m_tableRest.isActive() && resting == m_tableRestFor) return;
    m_tableRestFor = resting;
    m_tableRest.start(motion(150));
}

void Effect::aimTable()
{
    // INPUT.md § Table: a card held over another card, as near its middle as
    // Spread asks, rests there to stack; it keeps that card a little further
    // off than it took it, as Spread's does.
    int aim = -1;
    const int row = m_table.trayWorkspace();
    if (m_table.carrying() && !m_table.keyCarrying() && m_table.level() == TableLevel::Cards
        && row >= 0 && row < m_tableLayout.cards.size()) {
        const QPointF finger = m_table.finger();
        const auto &rects = m_tableLayout.cards[row];
        for (int i = 0; i < rects.size(); ++i) {
            // Its own place, or the Stack a card of it came out of, is not one to join.
            if (row == m_table.carryFrom() && i == m_table.carryCard()) continue;
            const double reach = rects[i].width() * CarryJoinReach * (i == m_table.aim() ? CarryJoinKeep : 1.0);
            if (std::abs(finger.x() - rects[i].center().x()) < reach && finger.y() > rects[i].top() - TableSizes::LineGap
                && finger.y() < rects[i].bottom() + TableSizes::LineGap)
                aim = i;
        }
    }
    if (!m_table.aimAt(aim)) return;
    m_tableAim.stop();
    if (aim >= 0) {
        m_tableAim.start(int(carryJoinDwell()));
    }
}

void Effect::moveTableCard(int workspace, int card, KWin::VirtualDesktop *destination, int member)
{
    if (!destination || workspace < 0 || workspace >= m_tableWorkspaces.size()
        || card < 0 || card >= m_tableWorkspaces[workspace].cards.size()) return;
    TableCard moved = m_tableWorkspaces[workspace].cards[card];
    // INPUT.md § Table: a card of a Stack carried out of its members' row
    // goes alone; the rest of its Stack stays where it was.
    if (member >= 0 && member < moved.windows.size() && moved.windows.size() > 1) {
        moved.windows = {moved.windows[member]};
        moved.stacked = 0;
    }
    // A stack goes whole and is stacked again there, as it left. Its windows
    // leave this desktop's cards as any window does;
    // they are that desktop's cards once it is shown.
    for (auto &decks : m_pendingDecks) {
        for (auto &deck : decks)
            if (moved.windows.size() == 1) deck.removeAll(moved.windows.first());
        decks.removeIf([&moved](const auto &deck) {
            return deck.size() < 2 || std::any_of(deck.cbegin(), deck.cend(), [&moved](const auto &window) {
                       return moved.windows.size() > 1 && moved.windows.contains(window); });
        });
    }
    if (moved.stacked > 0) m_pendingDecks[destination->id()].append(moved.windows);
    for (const auto &window : moved.windows)
        if (window && !window->isDeleted()) KWin::effects->windowToDesktops(window, {destination});
    // Shown there by that workspace's rule, as a card sent by the keys is: a layout takes it in.
    if (KWin::EffectWindow *face = moved.windows.value(0); face && destination != KWin::effects->currentDesktop())
        (m_sentAhead[destination->id()].removeAll(face), m_sentAhead[destination->id()].append(face));
    landTableCard(destination, moved.windows.value(0));
}

void Effect::sendCardToWorkspace(int step)
{
    // INPUT.md: Meta, Control and Shift with an arrow send the card in use to the
    // workspace beside with its Stack, which is stacked again there as a
    // Stack Table carries is; a pane goes alone, leaving its layout. The
    // person stays, as with KDE's own keys for a window.
    KWin::EffectWindow *focused = KWin::effects->activeWindow();
    const bool pane = focused && m_desktopStage->managesWindow(focused);
    KWin::EffectWindow *card = pane ? focused
        : m_cardStage->isActive() && m_cardStage->presentation() == CardPresentation::Spread
            ? m_cardStage->selectedWindow()
            : m_cardStage->isActive() ? m_cardStage->activeCardIdentity() : focused;
    // Only what stands on the workspace shown goes: the keys still on a card
    // sent away send nothing, and KDE's own keys do not carry it either.
    if (!card || card->isDeleted() || !card->isOnCurrentDesktop() || !(pane || sessionHolding(card))) {
        qInfo() << "Kadunce" << Revision << "sends nothing: the keys are on" << (card ? logNameOf(card) : QString())
                << "which stands on no workspace shown here";
        return;
    }
    const auto desktops = KWin::effects->desktops();
    const int there = desktops.indexOf(KWin::effects->currentDesktop()) + step;
    if (there < 0 || there >= desktops.size() || there - step < 0) {
        qInfo() << "Kadunce" << Revision << "keeps" << logNameOf(card) << "here; no workspace lies that way";
        return;
    }
    KWin::VirtualDesktop *destination = desktops[there];
    QList<QPointer<KWin::EffectWindow>> deck;
    if (!pane)
        for (KWin::EffectWindow *window : m_cardStage->stackFrontToBack(card)) deck.append(window);
    if (deck.isEmpty()) deck = {card};
    for (auto &decks : m_pendingDecks)
        decks.removeIf([&deck](const auto &pending) {
            return std::any_of(pending.cbegin(), pending.cend(), [&deck](const auto &window) { return deck.contains(window); });
        });
    if (deck.size() > 1) m_pendingDecks[destination->id()].append(deck);
    // Moment 2: the card in front stays drawn here a moment, sliding out by
    // the side its workspace lies on while what it leaves closes over it.
    sendAway(card, step, nullptr);
    for (const auto &window : std::as_const(deck))
        if (window && !window->isDeleted()) KWin::effects->windowToDesktops(window, {destination});
    // The workspace it goes to takes it as a card now, at the size it will be
    // shown there, so it never stands there at its own frame while that
    // workspace slides in (showSentAhead).
    KWin::LogicalOutput *output = card->screen();
    DesktopSession *into = sessionFor(destination);
    if (output && into && isCardDisplay(output)) {
        SessionScope there(this, into, stageKeyFor(output));
        if (m_cardStage->isActive() && !m_cardStage->presentsBento() && m_cardStage->liveCardIndex(card) < 0
            && m_cardStage->admitArrivalAsCard(card) && card->window())
            card->window()->moveResize(KWin::RectF(m_cardStage->activeTarget(output)));
        m_sentAhead[destination->id()].removeAll(card);
        m_sentAhead[destination->id()].append(card);
    }
    // The keys go on here, to what now stands in front, or to the desktop
    // when nothing does: never to the card sent, which KDE's own keys would
    // then carry off with the person.
    const auto stack = KWin::effects->stackingOrder();
    KWin::EffectWindow *next = nullptr;
    for (auto it = stack.crbegin(); it != stack.crend() && !next; ++it)
        if (KWin::EffectWindow *w = *it; w && w != card && !deck.contains(w) && !w->isDeleted() && !w->isMinimized()
            && w->isOnCurrentDesktop() && w->screen() == card->screen() && !w->data(CardAsideRole).toBool()
            && (w->isNormalWindow() || w->isDesktop()))
            next = w;
    if (next) KWin::effects->activateWindow(next);
    qInfo() << "Kadunce" << Revision << "sent" << logNameOf(card) << "with" << deck.size() - 1
            << "cards behind it to workspace" << there + 1;
}

void Effect::landTableCard(KWin::VirtualDesktop *destination, KWin::EffectWindow *face)
{
    readTableWorkspaces();
    int destinationIndex = -1;
    int cardIndex = -1;
    for (int i = 0; i < m_tableWorkspaces.size(); ++i) {
        if (m_tableWorkspaces[i].desktop != destination) continue;
        destinationIndex = i;
        for (int c = 0; c < m_tableWorkspaces[i].cards.size(); ++c)
            if (face && m_tableWorkspaces[i].cards[c].windows.contains(face)) cardIndex = c;
    }
    relayoutTable();
    if (destinationIndex >= 0) m_table.showAfterMove(destinationIndex, cardIndex);
    // The card lands from where it was let go into its place in the row it
    // joined, which Table now shows.
    if (!m_tableCarried.isEmpty() && destinationIndex >= 0 && destinationIndex < m_tableLayout.cards.size()
        && cardIndex >= 0 && cardIndex < m_tableLayout.cards[destinationIndex].size()) {
        const QRectF slot = m_tableLayout.cards[destinationIndex][cardIndex];
        QVariantMap drop = m_tableCarried;
        drop[QStringLiteral("seq")] = ++m_tableDrops;
        drop[QStringLiteral("toX")] = slot.x();
        drop[QStringLiteral("toY")] = slot.y();
        drop[QStringLiteral("card")] = cardIndex;
        m_tableDrop = drop;
    }
    m_tableCarried.clear();
    refreshTable();
}

bool Effect::stackTableCard(const TableAction &action)
{
    const auto valid = [this](int workspace, int card) {
        return workspace >= 0 && workspace < m_tableWorkspaces.size()
            && card >= 0 && card < m_tableWorkspaces[workspace].cards.size();
    };
    if (!valid(action.workspace, action.card) || !valid(action.destination, action.target)
        || (action.workspace == action.destination && action.card == action.target)) return false;
    const TableCard &from = m_tableWorkspaces[action.workspace].cards[action.card];
    const TableCard &onto = m_tableWorkspaces[action.destination].cards[action.target];
    KWin::VirtualDesktop *source = m_tableWorkspaces[action.workspace].desktop;
    KWin::VirtualDesktop *destination = m_tableWorkspaces[action.destination].desktop;
    if (!source || !destination) return false;
    // RESTACK: the card carried goes in front, every card of both Stacks kept, as in Spread.
    QList<QPointer<KWin::EffectWindow>> carried = from.windows;
    if (action.member >= 0 && action.member < carried.size() && carried.size() > 1)
        carried = {carried[action.member]};
    QList<QPointer<KWin::EffectWindow>> deck = carried;
    for (const auto &window : onto.windows)
        if (!deck.contains(window)) deck.append(window);
    deck.removeIf([](const auto &window) { return !window || window->isDeleted(); });
    if (deck.size() < 2 || carried.isEmpty() || !carried.first()) return false;
    KWin::EffectWindow *face = carried.first();
    // Neither Stack waits to be stacked again anywhere else.
    for (auto &decks : m_pendingDecks)
        decks.removeIf([&deck](const auto &pending) {
            return std::any_of(pending.cbegin(), pending.cend(), [&deck](const auto &window) { return deck.contains(window); });
        });
    KWin::VirtualDesktop *current = KWin::effects->currentDesktop();
    if (destination != current) {
        // A desktop not shown holds its cards for when it is: the Stack is made as that desktop is next entered.
        m_pendingDecks[destination->id()].append(deck);
        if (source != destination)
            for (const auto &window : std::as_const(carried))
                if (window && !window->isDeleted()) KWin::effects->windowToDesktops(window, {destination});
        landTableCard(destination, face);
        return true;
    }
    if (source != destination) {
        // From another desktop the carried cards arrive as any window does, and stack once each is a card here.
        m_pendingDecks[destination->id()].append(deck);
        for (const auto &window : std::as_const(carried))
            if (window && !window->isDeleted()) KWin::effects->windowToDesktops(window, {destination});
        restackCarriedDecks();
        QTimer::singleShot(motion(300), this, [this] { restackCarriedDecks(); });
        landTableCard(destination, face);
        return true;
    }
    // Both on the desktop shown: one card out of a Stack leaves it first; a card on another display goes
    // there with its Stack; then they stack on the display of the card stacked onto.
    KWin::EffectWindow *anchor = onto.windows.value(0);
    if (!anchor || anchor->isDeleted()) return false;
    if (carried.size() == 1 && from.windows.size() > 1) {
        // Out of a pane's Stack, the pane keeps the rest.
        if (CardStageController *stage = stageHolding(face); stage && stage->paneHolding(face)) {
            KWin::EffectWindow *pane = stage->paneHolding(face);
            QList<KWin::EffectWindow *> rest = stage->paneStack(pane);
            rest.removeAll(face);
            stage->forgetPaneStack(pane);
            if (!rest.isEmpty()) stage->notePaneStack(pane, rest);
        } else if (CardStageController *stage = stageHolding(face)) {
            DesktopSession *session = sessionHolding(face);
            const auto key = session ? session->keyHolding(face) : std::nullopt;
            if (key) {
                SessionScope scope(this, session, *key);
                (void)stage->releaseFromStack(face);
            }
        }
    }
    DesktopSession *session = sessionHolding(anchor);
    const auto ontoKey = session ? session->keyHolding(anchor) : std::nullopt;
    if (!ontoKey) return false;
    if (stageKeyOf(face) != *ontoKey && anchor->screen())
        (void)moveCardToDisplay(face, anchor->screen(), false);
    QList<KWin::EffectWindow *> faceBack;
    for (const auto &window : std::as_const(carried))
        if (window && window != face) faceBack.append(window);
    SessionScope scope(this, session, *ontoKey);
    const bool stacked = stackOnPlaces(face, anchor, faceBack, carried.size() == 1 && from.windows.size() > 1);
    landTableCard(destination, face);
    return stacked;
}

bool Effect::takeTableCardOut(int workspace, int card, int member)
{
    if (workspace < 0 || workspace >= m_tableWorkspaces.size() || card < 0
        || card >= m_tableWorkspaces[workspace].cards.size()) return false;
    const TableCard &held = m_tableWorkspaces[workspace].cards[card];
    if (member < 0 || member >= held.windows.size() || held.windows.size() < 2) return false;
    KWin::EffectWindow *window = held.windows[member];
    if (!window || window->isDeleted()) return false;
    KWin::VirtualDesktop *desktop = m_tableWorkspaces[workspace].desktop;
    // A Stack still waiting to be made there loses that card from its deck.
    bool pending = false;
    for (auto &decks : m_pendingDecks) {
        for (auto &deck : decks)
            if (deck.removeAll(window) > 0) pending = true;
        decks.removeIf([](const auto &deck) { return deck.size() < 2; });
    }
    bool released = pending;
    DesktopSession *session = sessionHolding(window);
    const auto key = session ? session->keyHolding(window) : std::nullopt;
    if (key) {
        SessionScope scope(this, session, *key);
        released = m_cardStage->releaseFromStack(window) || released;
    }
    if (!released) qInfo() << "Kadunce could not take a card out of its Stack in Table";
    landTableCard(desktop, window);
    return released;
}

void Effect::applyTableAction(const TableAction &action)
{
    const auto desktopAt = [this](int index) -> KWin::VirtualDesktop * {
        return index >= 0 && index < m_tableWorkspaces.size() ? m_tableWorkspaces[index].desktop.data() : nullptr;
    };
    switch (action.kind) {
    case TableAction::Kind::None:
    case TableAction::Kind::StayOpen:
        refreshTable();
        return;
    case TableAction::Kind::Close:
        finishTable();
        return;
    case TableAction::Kind::Enter: {
        KWin::VirtualDesktop *desktop = desktopAt(action.workspace);
        if (desktop && desktop != KWin::effects->currentDesktop()) {
            showDesktopPreview(desktop, nullptr);
            commitDesktopPreview();
        }
        finishTable();
        return;
    }
    case TableAction::Kind::Activate: {
        KWin::VirtualDesktop *desktop = desktopAt(action.workspace);
        QPointer<KWin::EffectWindow> window;
        if (desktop && action.card >= 0 && action.card < m_tableWorkspaces[action.workspace].cards.size()
            && !m_tableWorkspaces[action.workspace].cards[action.card].windows.isEmpty())
            window = m_tableWorkspaces[action.workspace].cards[action.card].windows.value(
                action.member >= 0 ? action.member : 0);
        if (desktop && desktop != KWin::effects->currentDesktop()) {
            showDesktopPreview(desktop, nullptr);
            commitDesktopPreview();
        }
        finishTable();
        // Active in its own workspace (§6: selecting a card makes it Active).
        if (window && !window->isDeleted()) KWin::effects->activateWindow(window);
        return;
    }
    case TableAction::Kind::Move:
        moveTableCard(action.workspace, action.card, desktopAt(action.destination), action.member);
        return;
    case TableAction::Kind::Stack:
        if (!stackTableCard(action)) {
            m_tableCarried.clear();
            if (action.workspace >= 0) m_table.showAfterMove(action.workspace, action.card);
            refreshTable();
        }
        return;
    case TableAction::Kind::TakeOut:
        if (!takeTableCardOut(action.workspace, action.card, action.member)) {
            m_tableCarried.clear();
            refreshTable();
        }
        return;
    case TableAction::Kind::Create: {
        if (action.workspace < 0 || action.workspace >= m_tableWorkspaces.size()
            || action.card < 0 || action.card >= m_tableWorkspaces[action.workspace].cards.size()) {
            refreshTable();
            return;
        }
        // Named after the application of the card that made it.
        auto *manager = KWin::VirtualDesktopManager::self();
        const TableCard &making = m_tableWorkspaces[action.workspace].cards[action.card];
        const QString application = action.member >= 0 && action.member < making.windows.size()
                && making.windows[action.member]
            ? applicationDisplayName(making.windows[action.member])
            : making.application;
        KWin::VirtualDesktop *created = manager->createVirtualDesktop(manager->count(), application);
        if (!created) {
            m_table.showAfterMove(action.workspace, action.card);
            refreshTable();
            return;
        }
        // Table's own workspace dissolves as any left one does, and its
        // application's name is not one the person gave.
        nameAfterApplication(created, application);
        if (m_namedDesktops.removeAll(created->id()) > 0) saveNamedDesktops();
        m_unenteredDesktops.remove(created->id());
        moveTableCard(action.workspace, action.card, created, action.member);
        return;
    }
    case TableAction::Kind::New: {
        // Called New, in Table and on the context line alike, until its
        // first application names it. Table stays open on its tab: a card
        // carried there fills it, and the tab tapped enters it.
        auto *manager = KWin::VirtualDesktopManager::self();
        KWin::VirtualDesktop *created = manager->createVirtualDesktop(manager->count(), newWorkspaceName());
        if (!created) {
            refreshTable();
            return;
        }
        // Nobody named it, whatever an earlier desktop's record says, and
        // left empty without being entered it dissolves as Table closes.
        if (m_namedDesktops.removeAll(created->id()) > 0) saveNamedDesktops();
        m_unenteredDesktops.remove(created->id());
        readTableWorkspaces();
        int index = -1;
        for (int i = 0; i < m_tableWorkspaces.size(); ++i)
            if (m_tableWorkspaces[i].desktop == created) index = i;
        relayoutTable();
        if (index >= 0) m_table.showNewTab(index);
        refreshTable();
        return;
    }
    case TableAction::Kind::Rename:
        beginTableRename(action.workspace, false);
        return;
    case TableAction::Kind::OpenLayout:
        openTableLayout(action.card);
        return;
    }
}

void Effect::openTableLayout(int index)
{
    // TABLE.md: a Layout chosen under + opens in a workspace of its own,
    // named after it. Nothing is closed: Core asks Cards to bring what is
    // open to the current workspace and launches the rest.
    const QList<TableSavedLayout> layouts = m_tableLayouts ? m_tableLayouts->layouts() : QList<TableSavedLayout>();
    auto *manager = KWin::VirtualDesktopManager::self();
    if (index < 0 || index >= layouts.size() || manager->count() >= manager->maximum()) {
        finishTable();
        return;
    }
    const TableSavedLayout layout = layouts[index];
    const QPointer<KWin::VirtualDesktop> left = KWin::effects->currentDesktop();
    const QPointer<KWin::VirtualDesktop> created = manager->createVirtualDesktop(manager->count(), layout.name);
    if (!created) {
        qInfo() << "Kadunce" << Revision << "could not make a workspace for the Layout" << layout.name;
        finishTable();
        return;
    }
    // It carries the Layout's name, which the person gave, so it stays.
    if (!m_namedDesktops.contains(created->id())) m_namedDesktops.append(created->id());
    saveNamedDesktops();
    m_unenteredDesktops.remove(created->id());
    showDesktopPreview(created, nullptr);
    commitDesktopPreview();
    finishTable();
    // Core opens the Layout on the workspace in use, so it must be this one.
    if (KWin::effects->currentDesktop() != created.data()) KWin::effects->setCurrentDesktop(created.data());
    qInfo() << "Kadunce" << Revision << "made the workspace" << layout.name << "and asks Split Rock to open the Layout"
            << layout.id << "there";
    m_tableLayouts->open(layout.id, [this, layout, left, created](bool opened, const QString &error) {
        qInfo() << "Kadunce" << Revision << "Split Rock" << (opened ? "opened" : "did not open") << "the Layout"
                << layout.name << (error.isEmpty() ? QString() : QStringLiteral(": ") + error);
        if (opened || !created) return;
        // Refused, as while another Layout or a bring-back is under way: the
        // empty workspace goes again and the person is where they were.
        const QList<KWin::EffectWindow *> windows = KWin::effects->stackingOrder();
        const bool empty = std::none_of(windows.cbegin(), windows.cend(), [&created](KWin::EffectWindow *window) {
            return window && !window->isDeleted() && !window->isOnAllDesktops() && window->isNormalWindow()
                && window->isOnDesktop(created.data());
        });
        if (!empty) return;
        if (left && KWin::effects->currentDesktop() == created.data()) KWin::effects->setCurrentDesktop(left);
        m_namedDesktops.removeAll(created->id());
        saveNamedDesktops();
        KWin::VirtualDesktopManager::self()->removeVirtualDesktop(created.data());
        sayOnContextLine(QStringLiteral("hint"), i18n("That Layout could not open just now, so nothing changed."));
    });
}

void Effect::beginTableRename(int workspace, bool touch)
{
    if (workspace < 0 || workspace >= m_tableWorkspaces.size() || !m_tableWorkspaces[workspace].desktop) return;
    m_tableRenaming = workspace;
    m_tableRenamePress = false;
    m_tableRenameByTouch = touch;
    m_tableRenameText = m_tableWorkspaces[workspace].name;
    relayoutTable();
    refreshTable();
    if (!m_tablePresenter) return;
    // KWin gives the keys' text to the focused application's field first;
    // while a name is typed that application has none.
    auto *seat = KWin::waylandServer()->seat();
    m_tableTextFocus = seat->focusedTextInputSurface();
    seat->setFocusedTextInputSurface(nullptr);
    if (m_spokenLine) m_spokenLine->hide();
    m_tablePresenter->beginEditing(m_tableRenameText, [this](const QString &typed) {
        if (m_tableRenaming < 0) return;
        m_tableRenameText = typed;
        relayoutTable();
        refreshTable();
    });
    // A finger held the tab, so the keys come up, as the person asked for
    // them; a mouse or the keyboard has keys already, as has anyone who has
    // typed on a real keyboard still attached.
    if (touch && !m_typedKeyboards.any()) raiseKeyboard();
    quietCardGap(KWin::effects->cursorPos());
}

void Effect::endTableRename(bool commit)
{
    if (m_tableRenaming < 0) return;
    const int workspace = m_tableRenaming;
    const QString typed = (m_tablePresenter ? m_tablePresenter->editedText() : m_tableRenameText).trimmed();
    m_tableRenaming = -1;
    m_tableRenamePress = false;
    m_tableRenameByTouch = false;
    m_tableRenameText.clear();
    if (m_tablePresenter) m_tablePresenter->endEditing();
    quietCardGap(KWin::effects->cursorPos());
    auto *seat = KWin::waylandServer()->seat();
    if (!seat->focusedTextInputSurface() && m_tableTextFocus && m_tableTextFocus == seat->focusedKeyboardSurface())
        seat->setFocusedTextInputSurface(m_tableTextFocus);
    m_tableTextFocus.clear();
    KWin::VirtualDesktop *desktop = workspace < m_tableWorkspaces.size() ? m_tableWorkspaces[workspace].desktop.data() : nullptr;
    if (commit && desktop) {
        // A name the person gives keeps the workspace, even one kept as it
        // was; cleared, it goes back to its application's name and keeps
        // it no longer.
        // New is what + calls a workspace before anything names it, so
        // leaving the name as New names nothing.
        const bool placeholder = typed == newWorkspaceName() && !m_namedDesktops.contains(desktop->id());
        if (placeholder) {
            desktop->setName(typed);
        } else if (!typed.isEmpty()) {
            desktop->setName(typed);
            if (!m_namedDesktops.contains(desktop->id())) m_namedDesktops.append(desktop->id());
        } else {
            desktop->setName(QString());
            m_namedDesktops.removeAll(desktop->id());
        }
        KWin::VirtualDesktopManager::self()->save();
        saveNamedDesktops();
    }
    if (!m_table.isOpen()) return;
    readTableWorkspaces();
    relayoutTable();
    refreshTable();
}

void Effect::removeTableWorkspace(int workspace)
{
    auto *manager = KWin::VirtualDesktopManager::self();
    KWin::VirtualDesktop *desktop = workspace >= 0 && workspace < m_tableWorkspaces.size()
        ? m_tableWorkspaces[workspace].desktop.data() : nullptr;
    if (!desktop || manager->count() <= 1) {
        endTableRename(false);
        return;
    }
    endTableRename(false);
    m_namedDesktops.removeAll(desktop->id());
    saveNamedDesktops();
    // KDE moves its windows to the workspace that takes its place, or the one
    // before it when it was the last, and closes Table as a desktop goes;
    // Table comes back as the menu bar it was, on the same display.
    const QPointer<KWin::LogicalOutput> output = m_tableOutput;
    endDesktopPreview();
    manager->removeVirtualDesktop(desktop);
    if (!m_table.isOpen() && output) openTable(true, output);
}

QString Effect::tableState() const
{
    QJsonArray workspaces;
    for (const auto &workspace : m_tableWorkspaces) {
        QJsonArray cards;
        QJsonArray titles;
        QJsonArray stacked;
        for (const auto &card : workspace.cards) {
            cards.append(card.application);
            titles.append(card.title);
            stacked.append(card.stacked);
        }
        workspaces.append(QJsonObject{
            {QStringLiteral("id"), workspace.desktop ? workspace.desktop->id() : QString()},
            {QStringLiteral("name"), workspace.name},
            {QStringLiteral("named"), workspace.named},
            {QStringLiteral("current"), workspace.current},
            {QStringLiteral("cards"), cards},
            {QStringLiteral("titles"), titles},
            {QStringLiteral("stacked"), stacked},
        });
    }
    const auto centre = [](const QRectF &rect) {
        return QJsonArray{rect.center().x(), rect.center().y()};
    };
    QJsonArray tabs;
    for (const QRectF &rect : m_tableLayout.tabs) tabs.append(centre(rect));
    QJsonArray tray;
    const int trayWorkspace = m_table.trayWorkspace();
    if (trayWorkspace >= 0 && trayWorkspace < m_tableLayout.cards.size())
        for (const QRectF &rect : m_tableLayout.cards[trayWorkspace]) tray.append(centre(rect));
    QJsonArray allCards;
    for (const auto &row : m_tableLayout.cards) {
        QJsonArray centres;
        for (const QRectF &rect : row) centres.append(centre(rect));
        allCards.append(centres);
    }
    const QJsonObject layout{
        {QStringLiteral("tabs"), tabs},
        {QStringLiteral("plus"), centre(m_tableLayout.plus)},
        {QStringLiteral("remove"), m_tableLayout.remove.isEmpty() ? QJsonValue() : QJsonValue(centre(m_tableLayout.remove))},
        {QStringLiteral("tray"), tray},
        {QStringLiteral("cards"), allCards},
        {QStringLiteral("depth"), m_tableLayout.depth},
        {QStringLiteral("trayTop"), m_tableLayout.trayTop},
        {QStringLiteral("lift"), m_tableLayout.lift},
    };
    return QString::fromUtf8(QJsonDocument(QJsonObject{
        {QStringLiteral("layout"), layout},
        {QStringLiteral("open"), m_table.isOpen()},
        // Where the layout's display starts, for a pointer on another display.
        {QStringLiteral("origin"), QJsonArray{tableDisplay().x(), tableDisplay().y()}},
        {QStringLiteral("keys"), m_tableKeyboard},
        {QStringLiteral("sticky"), m_table.sticky()},
        {QStringLiteral("level"), m_table.level() == TableLevel::Members ? QStringLiteral("members")
                : m_table.level() == TableLevel::Cards                  ? QStringLiteral("cards")
                                                                        : QStringLiteral("tabs")},
        {QStringLiteral("membersOf"), m_table.membersOf()},
        {QStringLiteral("member"), m_table.member()},
        {QStringLiteral("hovered"), m_table.hovered()},
        {QStringLiteral("locked"), m_table.locked()},
        {QStringLiteral("card"), m_table.card()},
        {QStringLiteral("carrying"), m_table.carrying()},
        {QStringLiteral("cancelling"), m_table.cancelling()},
        {QStringLiteral("preview"), m_previewDesktop ? m_previewDesktop->id() : QString()},
        {QStringLiteral("previewCard"), m_previewCard ? m_previewCard->caption() : QString()},
        {QStringLiteral("named"), QJsonArray::fromStringList(m_namedDesktops)},
        {QStringLiteral("renaming"), m_tableRenaming},
        {QStringLiteral("typing"), m_tablePresenter && m_tablePresenter->hasTextFocus()},
        {QStringLiteral("textFocusedApplication"), KWin::waylandServer()->seat()->focusedTextInputSurface() != nullptr},
        {QStringLiteral("renameText"), m_tableRenaming >= 0 && m_tablePresenter ? m_tablePresenter->editedText() : QString()},
        {QStringLiteral("workspaces"), workspaces},
    }).toJson(QJsonDocument::Compact));
}

void Effect::loadNamedDesktops()
{
    KConfigGroup group = KSharedConfig::openConfig(QStringLiteral("kaduncerc"))->group(QStringLiteral("Table"));
    m_namedDesktops = group.readEntry(QStringLiteral("NamedDesktops"), QStringList{});
    // A workspace pinned before names kept them stays kept, as named.
    if (group.hasKey("PinnedDesktops")) {
        for (const QString &id : group.readEntry(QStringLiteral("PinnedDesktops"), QStringList{}))
            if (!m_namedDesktops.contains(id)) m_namedDesktops.append(id);
        group.deleteEntry(QStringLiteral("PinnedDesktops"));
        saveNamedDesktops();
    }
    // A desktop that is gone keeps no name record, or one made later under
    // the same identity would start out named.
    QStringList present;
    for (KWin::VirtualDesktop *desktop : KWin::VirtualDesktopManager::self()->desktops())
        if (desktop) present.append(desktop->id());
    if (!present.isEmpty()) {
        const qsizetype before = m_namedDesktops.size();
        m_namedDesktops.removeIf([&present](const QString &id) { return !present.contains(id); });
        if (m_namedDesktops.size() != before) saveNamedDesktops();
    }
    // A fresh install's first workspace is Home, not whatever application
    // happened to be open there first, and Home is a name of its own.
    auto *manager = KWin::VirtualDesktopManager::self();
    KWin::VirtualDesktop *first = manager ? manager->desktops().value(0) : nullptr;
    if (first && unnamedDesktop(first->name())) {
        first->setName(i18n("Home"));
        manager->save();
        if (!m_namedDesktops.contains(first->id())) m_namedDesktops.append(first->id());
        saveNamedDesktops();
        qInfo() << "Kadunce" << Revision << "named the first workspace Home";
    }
}

void Effect::setUsesDrawnZones(bool uses)
{
    if (uses == m_usesDrawnZones) return;
    m_usesDrawnZones = uses;
    KConfigGroup group = KSharedConfig::openConfig(QStringLiteral("kaduncerc"))->group(QStringLiteral("Bento"));
    group.writeEntry(QStringLiteral("UseDrawnZones"), uses);
    group.sync();
    forEachSession([this] { m_desktopStage->zoneModeChanged(); });
}

void Effect::setShowsKeyboardOutline(bool shows)
{
    if (shows == m_showsKeyboardOutline) return;
    m_showsKeyboardOutline = shows;
    KConfigGroup group = KSharedConfig::openConfig(QStringLiteral("kaduncerc"))->group(QStringLiteral("Windows"));
    group.writeEntry(QStringLiteral("KeyboardOutline"), shows);
    group.sync();
    KWin::effects->addRepaintFull();
}

// The soft rim: 1.5 px of the scheme's text at 26%.
static constexpr double KeyboardOutlineSoftWidth = 1.5;
static constexpr double KeyboardOutlineSoftStrength = 0.26;

QColor Effect::keyboardOutlineInk() const
{
    const SurfaceTone &tone = SurfaceTone::current();
    // Soft: the scheme's own text, faint, so the rim reads a little brighter
    // than a window's edge in Dark and a little darker in Light.
    if (!m_keyboardOutlineAccent) {
        QColor ink = tone.text;
        ink.setAlphaF(KeyboardOutlineSoftStrength);
        return ink;
    }
    // Accent: the accent, or the scheme's text where the accent would vanish
    // into its ground.
    const auto luma = [](const QColor &c) { return 0.299 * c.redF() + 0.587 * c.greenF() + 0.114 * c.blueF(); };
    return std::abs(luma(tone.accent) - luma(tone.ground)) < 0.2 ? tone.text : tone.accent;
}

double Effect::keyboardOutlineWidth() const
{
    return m_keyboardOutlineAccent ? 2.0 : KeyboardOutlineSoftWidth;
}

void Effect::setKeyboardOutlineStyle(const QString &style)
{
    const bool accent = style == QLatin1String("Accent");
    if (!accent && style != QLatin1String("Soft")) return;
    if (accent == m_keyboardOutlineAccent) return;
    m_keyboardOutlineAccent = accent;
    KConfigGroup group = KSharedConfig::openConfig(QStringLiteral("kaduncerc"))->group(QStringLiteral("Windows"));
    group.writeEntry(QStringLiteral("KeyboardOutlineStyle"), keyboardOutlineStyle());
    group.sync();
    KWin::effects->addRepaintFull();
}

// Meta+Shift+B says which arrangement the monitors now take, as Plasma's own
// switches do.
void Effect::switchZoneMode()
{
    setUsesDrawnZones(!m_usesDrawnZones);
    // Switched by hand, the zones need no reminder.
    m_zonesHinted = true;
    sayOnContextLine(QStringLiteral("zones"),
        m_usesDrawnZones ? QStringLiteral("Monitors: my zones") : QStringLiteral("Monitors: auto fill"));
}

void Effect::sayOnContextLine(const QString &kind, const QString &text)
{
    // A surface showing the context says it on its line instead of a popup
    // over the work.
    if (!m_contextLineClaims.isEmpty()) {
        m_lineNotice = LineNotice{kind, text, {}};
        m_lineNotice->shown.start();
        m_contextNoticeEnd.start();
        Q_EMIT workspaceContextChanged();
        return;
    }
    auto message = QDBusMessage::createMethodCall(QStringLiteral("org.kde.plasmashell"),
        QStringLiteral("/org/kde/osdService"), QStringLiteral("org.kde.osdService"), QStringLiteral("showText"));
    message << (kind == QLatin1String("zones") ? QStringLiteral("view-grid") : QStringLiteral("dialog-information"))
            << text;
    QDBusConnection::sessionBus().asyncCall(message);
}

void Effect::hintZonesOnce()
{
    if (m_zonesHinted || !m_usesDrawnZones || !m_desktopStage) return;
    for (KWin::LogicalOutput *output : KWin::effects->screens()) {
        if (!output || !m_desktopStage->laysOutInZones(output->name())) continue;
        m_zonesHinted = true;
        qInfo() << "Kadunce" << Revision << "says the monitors take drawn zones, laying out" << output->name();
        sayOnContextLine(QStringLiteral("hint"), QStringLiteral("Monitors: my zones. Meta+Shift+B for auto fill"));
        return;
    }
}

void Effect::saveNamedDesktops()
{
    KConfigGroup group = KSharedConfig::openConfig(QStringLiteral("kaduncerc"))->group(QStringLiteral("Table"));
    group.writeEntry(QStringLiteral("NamedDesktops"), m_namedDesktops);
    group.sync();
}

void Effect::scheduleDissolve()
{
    if (m_dissolveQueued) return;
    m_dissolveQueued = true;
    // A closing or departing window is still counted inside the call that
    // announces it; the turn after sees where everything stands.
    QTimer::singleShot(0, this, &Effect::dissolveEmptyWorkspaces);
}

bool Effect::currentWorkspaceDissolves() const
{
    auto *manager = KWin::VirtualDesktopManager::self();
    KWin::VirtualDesktop *desktop = KWin::effects->currentDesktop();
    if (!manager || !desktop || manager->count() <= 1 || m_namedDesktops.contains(desktop->id())) return false;
    const auto stack = KWin::effects->stackingOrder();
    return std::none_of(stack.cbegin(), stack.cend(), [desktop](KWin::EffectWindow *window) {
        return !window->isDeleted() && window->isNormalWindow() && !window->isOnAllDesktops()
            && !dependentLead(window) && window->isOnDesktop(desktop);
    });
}

void Effect::dissolveEmptyWorkspaces()
{
    m_dissolveQueued = false;
    // Windows closing as the session saves or ends are not the person
    // emptying a workspace; it is still there when they sign back in. Plasma
    // steps back to normal between saving and quitting, so the hold lasts
    // until the session has stayed normal (SessionEndHold.h).
    m_sessionHold.noteState(KWin::effects->sessionState() == KWin::SessionState::Normal, steadyMs());
    const bool ending = m_sessionHold.holds(steadyMs());
    if (m_table.isOpen() || ending) return;
    const QSet<QString> awaited = workspacesAwaitedByBringBack();
    auto *manager = KWin::VirtualDesktopManager::self();
    const auto desktops = KWin::effects->desktops();
    const auto stack = KWin::effects->stackingOrder();
    for (KWin::VirtualDesktop *desktop : desktops) {
        if (manager->count() <= 1) return;
        // The workspace the person is in stays until they leave it, and one
        // made elsewhere stays until it has been entered and left.
        if (desktop == KWin::effects->currentDesktop() || m_namedDesktops.contains(desktop->id())
            || m_unenteredDesktops.contains(desktop->id())
            || !mayDissolveWorkspace(desktop->id(), false, ending, awaited)) continue;
        const bool kept = std::any_of(stack.cbegin(), stack.cend(), [desktop](KWin::EffectWindow *window) {
            return !window->isDeleted() && window->isNormalWindow() && !window->isOnAllDesktops()
                && !dependentLead(window) && window->isOnDesktop(desktop);
        });
        if (!kept) manager->removeVirtualDesktop(desktop);
    }
}

} // namespace Kadunce
